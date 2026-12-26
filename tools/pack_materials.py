"""Makes the terrain's material textures from scans on polyhaven.com, which are in the public domain (CC0).

    python tools/pack_materials.py --astcenc astcenc-avx2.exe --texconv texconv.exe --work some/folder

Only needed to change the materials, because the results are in the repository: ASTC for the headset in
app/src/main/assets and BC7 for Windows in windows/assets. Needs numpy and Pillow, and the compressors from
github.com/ARM-software/astc-encoder and github.com/microsoft/DirectXTex.

Each file is a texture array with one layer for each material. "color" holds the colour and a height for
blending. "surface" holds the normal's x and y, the roughness, and how open to the sky each point is.
The format is six 32-bit numbers (the letters TXAR, VkFormat, width, height, layers, mip levels) and then the
compressed blocks of every layer of the largest mip level, those of the next, and so on.
"""
import argparse, json, os, struct, subprocess, urllib.request
from concurrent.futures import ThreadPoolExecutor
import numpy as np
from PIL import Image

SIZE, MIPS = 1024, 9  # down to 4 x 4
# The order matches terrain.frag. The average colour is linear, and scans keep this much of their own saturation.
MATERIALS = [
    ("rocky_terrain_02", dict(average=0.075, saturation=0.8)),    # grass
    ("aerial_ground_rock", dict(average=0.13, saturation=0.85)),  # soil
    ("rock_face_03", dict(average=0.17, saturation=0.35)),        # cliffs
    ("gray_rocks", dict(average=0.17, saturation=0.7)),           # scree
    ("snow_02", dict(average=0.72, saturation=0.3)),              # snow
    ("dense_sand", dict(average=0.36, saturation=1.0)),           # dunes
]
VK_BC7_UNORM, VK_BC7_SRGB, VK_ASTC_6X6_UNORM, VK_ASTC_6X6_SRGB = 145, 146, 165, 166


def fetch(url):
    return urllib.request.urlopen(urllib.request.Request(url, headers={"User-Agent": "pack-materials"}), timeout=60).read()


def scan(work, name, kind):
    path = os.path.join(work, f"{name}_{kind}." + ("jpg" if kind == "Diffuse" else "png"))
    if not os.path.exists(path):
        file = json.loads(fetch(f"https://api.polyhaven.com/files/{name}"))[kind]["2k"][path[-3:]]["url"]
        with open(path, "wb") as out:
            out.write(fetch(file))
    image = Image.open(path)
    if image.mode.startswith("I"):
        pixels = np.asarray(image, dtype=np.float32) / 65535
    else:
        pixels = np.asarray(image.convert("RGB"), dtype=np.float32) / 255
        if kind not in ("Diffuse", "nor_gl"):
            pixels = pixels[..., 0]
    while pixels.shape[0] > SIZE:
        pixels = halve(linear(pixels) if kind == "Diffuse" and pixels.shape[0] == 2048 else pixels)
    return pixels


def linear(c): return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4)
def srgb(c): return np.where(c <= 0.0031308, c * 12.92, 1.055 * np.clip(c, 0, None) ** (1 / 2.4) - 0.055)
def halve(p): return (p[0::2, 0::2] + p[1::2, 0::2] + p[0::2, 1::2] + p[1::2, 1::2]) / 4


def material(work, name, average, saturation):
    """The mip levels of the colour and the surface, as 8-bit RGBA."""
    color = scan(work, name, "Diffuse")
    luminance = (color @ np.float32([0.2126, 0.7152, 0.0722]))[..., None]
    color = luminance + (color - luminance) * saturation
    color = np.clip(color * average / luminance.mean(), 0, 1)
    height = scan(work, name, "Displacement")
    low, high = np.percentile(height, [1, 99])
    height = np.clip((height - low) / (high - low), 0, 1)[..., None]
    normal = scan(work, name, "nor_gl") * 2 - 1
    normal /= np.linalg.norm(normal, axis=-1, keepdims=True)
    rough, open_ = scan(work, name, "Rough")[..., None], scan(work, name, "AO")[..., None]
    levels = []
    for _ in range(MIPS):
        length = np.clip(np.linalg.norm(normal, axis=-1, keepdims=True), 1e-3, 1)
        # Bumps that are too small for this level make it look rougher instead.
        wider = np.clip(np.sqrt(np.sqrt(rough ** 4 + np.clip((1 - length) / length, 0, 1))), 0, 1)
        unit = normal / length
        levels.append([(np.clip(np.concatenate(parts, -1), 0, 1) * 255 + 0.5).astype(np.uint8)
                       for parts in ((srgb(color), height), (unit[..., :2] * 0.5 + 0.5, wider, open_))])
        color, height, normal, rough, open_ = map(halve, (color, height, normal, rough, open_))
    return levels


def main():
    parser = argparse.ArgumentParser()
    for option in ("--astcenc", "--texconv", "--work"):
        parser.add_argument(option, required=True)
    args = parser.parse_args()
    os.makedirs(args.work, exist_ok=True)
    materials = [material(args.work, name, **look) for name, look in MATERIALS]

    def compress(job):
        kind, level, layer = job
        base = os.path.join(args.work, f"level_{kind}_{level}_{layer}")
        Image.fromarray(materials[layer][level][kind], "RGBA").save(base + ".png")
        mode = "-cs" if kind == 0 else "-cl"
        subprocess.run([args.astcenc, mode, base + ".png", base + ".astc", "6x6", "-thorough", "-silent", "-j", "2"], check=True)
        subprocess.run([args.texconv, "-nologo", "-y", "-m", "1", "-f", "BC7_UNORM", "-sepalpha", "-dx10",
                        "-o", args.work, base + ".png"], check=True, stdout=subprocess.DEVNULL)
        with open(base + ".astc", "rb") as a, open(base + ".dds", "rb") as b:
            return job, a.read()[16:], b.read()[148:]

    jobs = [(kind, level, layer) for kind in range(2) for level in range(MIPS) for layer in range(len(MATERIALS))]
    with ThreadPoolExecutor(4) as pool:
        results = {job: (astc, bc7) for job, astc, bc7 in pool.map(compress, jobs)}
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    for target, folder, formats in ((0, "app/src/main/assets", (VK_ASTC_6X6_SRGB, VK_ASTC_6X6_UNORM)), (1, "windows/assets", (VK_BC7_SRGB, VK_BC7_UNORM))):
        for kind, name in enumerate(("color", "surface")):
            path = os.path.join(root, folder, f"material-{name}.txar")
            with open(path, "wb") as out:
                out.write(struct.pack("<4s5I", b"TXAR", formats[kind], SIZE, SIZE, len(MATERIALS), MIPS))
                for level in range(MIPS):
                    for layer in range(len(MATERIALS)):
                        out.write(results[kind, level, layer][target])
            print(os.path.normpath(path), os.path.getsize(path))


if __name__ == "__main__":
    main()
