#version 450
#extension GL_EXT_multiview : require

// Terrain space: x across, y away from the viewer, z up. One matrix per eye.
layout(push_constant) uniform Push { mat4 modelViewProjection[2]; };
layout(set = 0, binding = 0) uniform sampler2D heightmap;

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 0) out vec2 outUv;
layout(location = 1) out float outHeight;
layout(location = 2) out float outVisibility;

// The last few live depth images. Matches DepthHeader in TerrainRenderer.cpp.
const int kImages = 6;
struct DepthView {
    mat4 toCamera, fromCamera;  // between terrain space and the depth camera's
    vec4 tangents;              // of its field of view: left, right, up, down
};
layout(std430, set = 0, binding = 2) readonly buffer DepthHeader {
    DepthView views[2 * kImages];  // left then right for each image
    float weights[kImages];        // 0 for images that aren't there
    int slots[kImages];            // where each image is in the buffer below
    vec2 terrainSize;
    int resolution;
} header;
layout(std430, set = 0, binding = 3) readonly buffer Depths { float depths[]; };

// How far one depth image shows a real object in front of a point, from 0 to 1, and how much
// of that is known.
vec2 hiddenIn(int image, vec3 position) {
    DepthView view = header.views[2 * image + gl_ViewIndex];
    int resolution = header.resolution;
    vec3 p = (view.toCamera * vec4(position, 1.0)).xyz;
    if (p.z > -0.05) return vec2(0.0);
    vec2 corner = view.tangents.xz, span = view.tangents.yw - corner;  // top left, and from there to the bottom right
    vec2 texel = (p.xy / -p.z - corner) / span * resolution - 0.5;
    if (any(lessThan(texel, vec2(-0.5))) || any(greaterThan(texel, vec2(resolution - 0.5)))) return vec2(0.0);

    // Compare with each of the nearest samples and blend the results. Blending the distances
    // instead would invent points between an object and what is behind it.
    ivec2 centre = ivec2(round(texel));
    vec2 result = vec2(0.0);
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            ivec2 c = centre + ivec2(x, y);
            if (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, ivec2(resolution)))) continue;
            float d = depths[((2 * header.slots[image] + gl_ViewIndex) * resolution + c.y) * resolution + c.x];
            if (d <= 0.0) continue;
            vec2 weights = max(1.5 - abs(vec2(c) - texel), 0.0);
            float weight = weights.x * weights.y, hidden = 0.0;
            if (!isinf(d)) {
                float error = max(d, 1.0);  // measured distances get less exact further away
                // The surface that the terrain stands on doesn't count, or its bumps would show through.
                vec2 slope = corner + (vec2(c) + 0.5) / resolution * span;
                vec3 point = (view.fromCamera * vec4(slope * d, -d, 1.0)).xyz;
                const float margin = 0.1, bumps = 0.05;
                bool surface = point.z < bumps * error && all(greaterThan(point.xy, vec2(-margin))) && all(lessThan(point.xy, header.terrainSize + margin));
                if (!surface) hidden = smoothstep(0.02 * error, 0.06 * error, -p.z - d);
            }
            result += vec2(hidden, 1.0) * weight;
        }
    return result;
}

// 0 behind a real object, 1 in the open. Single images are noisy, so let several of them vote.
float visibility(vec3 position) {
    vec2 total = vec2(0.0);
    for (int i = 0; i < kImages; ++i)
        if (header.weights[i] > 0.0) total += header.weights[i] * hiddenIn(i, position);
    return total.y > 0.0 ? 1.0 - smoothstep(0.25, 0.75, total.x / total.y) : 1.0;
}

void main() {
    outUv = inUv;
    outHeight = textureLod(heightmap, inUv, 0.0).r;
    outVisibility = visibility(vec3(inPosition, outHeight));
    gl_Position = modelViewProjection[gl_ViewIndex] * vec4(inPosition, outHeight, 1.0);
}
