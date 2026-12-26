#version 450
// Covers the terrain with photoscanned materials, chosen by height, slope and what the erosion did.
// TerrainLighting works out the shadows.

// One layer for each material. The order matches tools/pack_materials.py.
const int kGrass = 0, kSoil = 1, kRock = 2, kScree = 3, kSnow = 4, kSand = 5, kMaterials = 6;
layout(set = 0, binding = 1) uniform sampler2DArray materialColor;    // alpha is a height for blending
layout(set = 0, binding = 4) uniform sampler2DArray materialSurface;  // normal in xy, roughness, openness to the sky

layout(set = 0, binding = 2) uniform Shading {
    vec4 eyes[2];
    vec3 toSun;
    float heightScale;  // makes heights comparable, whatever the size of the terrain
    vec2 wind;          // where it blows to
    float sandy;        // 1 for dunes, 0 for other terrains
};
// Normal in xy, then how much of the sun and the sky each point can see.
layout(set = 0, binding = 3) uniform sampler2D lightMap;
// Ground worn away, ground that settled, water that passed, and stones from cliffs above. See Erosion::describe.
// For dunes, only how much of the ground shows between them.
layout(set = 0, binding = 5) uniform sampler2D groundMap;
// Thickness of the ice, how far it is above the snow line, how far glaciers scoured the ground, and the rock on the ice or left behind. See GlacialErosion::describe.
layout(set = 0, binding = 6) uniform sampler2D iceMap;

// Lava, its heat, volcanic ash, and stones that impacts threw out. See Landmarks::describe.
layout(set = 0, binding = 7) uniform sampler2D landmarkMap;

layout(location = 0) in vec2 inUv;
layout(location = 1) in vec3 inPosition;  // metres
layout(location = 2) in vec3 inToEye;
layout(location = 3) in float inVisibility;
layout(location = 0) out vec4 outColor;

// Metres covered by each scan. These are landscapes seen from the air, so they are far smaller than in reality.
const float kTile[kMaterials] = float[](0.45, 0.40, 0.22, 0.10, 0.35, 0.30);
const float kBumps[kMaterials] = float[](1.0, 1.0, 1.3, 1.0, 0.6, 0.2);

vec3 positionDx, positionDy, terrainNormal;
// Weighted sums over the materials.
vec3 color = vec3(0.0), normal = vec3(0.0);
float roughness = 0.0, openness = 0.0, total = 0.0;
vec3 glow = vec3(0.0);

// Adds a scan projected along one axis. The tangents are the directions of its right and up edges.
void project(int layer, float weight, vec3 right, vec3 up) {
    // Image rows run downwards.
    mat3x2 toUv = transpose(mat2x3(right, -up)) / kTile[layer];
    vec2 uv = toUv * inPosition, dx = toUv * positionDx, dy = toUv * positionDy;
    vec4 c = textureGrad(materialColor, vec3(uv, layer), dx, dy);
    vec4 s = textureGrad(materialSurface, vec3(uv, layer), dx, dy);
    // The higher parts of each material cover the lower parts of the other.
    weight *= exp2(c.a * 7.0);
    vec2 bump = (s.xy * 2.0 - 1.0) * kBumps[layer];
    color += c.rgb * weight;
    normal += normalize(terrainNormal + right * bump.x + up * bump.y) * weight;
    roughness += s.z * weight;
    openness += s.w * weight;
    total += weight;
}

void cover(int layer, float weight) {
    if (weight > 0.01) project(layer, weight, vec3(1, 0, 0), vec3(0, 1, 0));
}

// Steep ground would stretch a scan that is projected from above, so use the sides as well.
void coverAllSides(int layer, float weight) {
    if (weight <= 0.01) return;
    vec3 sides = pow(abs(terrainNormal), vec3(4.0));
    sides /= sides.x + sides.y + sides.z;
    if (sides.x > 0.05) project(layer, weight * sides.x, vec3(0, 1, 0), vec3(0, 0, 1));
    if (sides.y > 0.05) project(layer, weight * sides.y, vec3(1, 0, 0), vec3(0, 0, 1));
    if (sides.z > 0.05) project(layer, weight * sides.z, vec3(1, 0, 0), vec3(0, 1, 0));
}

// How much light a rough surface reflects like a mirror would (GGX, with Schlick's approximations).
float specular(vec3 n, vec3 toEye, float lit) {
    vec3 between = normalize(toEye + toSun);
    float a = roughness * roughness, a2 = a * a, k = a * 0.5;
    float nh = max(dot(n, between), 0.0), nv = max(dot(n, toEye), 0.05);
    float d = nh * nh * (a2 - 1.0) + 1.0;
    float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(toEye, between), 0.0), 5.0);
    return fresnel * a2 / (4.0 * d * d * (nv * (1.0 - k) + k) * (lit * (1.0 - k) + k));
}

// Bright colours fade towards white instead of being cut off. Approximates the ACES film curve.
vec3 toneMap(vec3 c) { return clamp(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0); }

// Dunes, with stony ground between them.
void coverDesert(float patches, float detail) {
    float bare = smoothstep(0.45, 0.95, texture(groundMap, inUv).x + detail * 0.12 + patches * 0.1);
    bare *= bare;  // the stones stick out of the sand, which makes them cover more than their part
    cover(kSoil, bare * 0.6);
    cover(kScree, bare * 0.4 * smoothstep(-0.1, 0.3, detail));
    color *= vec3(1.75, 1.35, 1.0);
    vec3 above = color;
    float stones = total;
    cover(kSand, 1.0 - bare);
    // Mostly even, because its grains are far too small to see.
    float sand = total - stones;
    color = above + mix(color - above, vec3(0.36) * sand, 0.6) * vec3(1.05, 0.72, 0.44);
    sand /= total;
    color *= (1.0 + patches * 0.12) / total;
    // Ripples across the wind. Sand that slides down the steep side has none.
    float along = dot(inPosition.xy, wind), across = dot(inPosition.xy, vec2(-wind.y, wind.x));
    float bend = sin(across * 31.0 + 2.0 * sin(along * 17.0)) * 0.0040 + sin(across * 83.0 - 1.5 * sin(along * 41.0) + 1.0) * 0.0013;
    float phase = (along + bend) * 2.0 * 3.14159 / 0.009;
    float strength = sand * (1.0 - smoothstep(0.07, 0.13, 1.0 - terrainNormal.z)) * (1.0 - smoothstep(1.2, 3.0, fwidth(phase)));
    normal = normalize(normal);
    normal = normalize(normal + vec3(wind, 0.0) * cos(phase) * 0.16 * strength);
    roughness = clamp(roughness / total, 0.5, 1.0);
    openness /= total;
}

void coverLand(float patches, float detail) {
    vec4 ground = texture(groundMap, inUv);
    float worn = ground.x, settled = ground.y, water = ground.z, stones = ground.w;

    float steepness = acos(min(terrainNormal.z, 1.0));
    float slope = steepness + patches * 0.12 + detail * 0.15;
    float height = inPosition.z * heightScale + patches * 0.02 + detail * 0.04;
    float highland = smoothstep(0.08, 0.24, height) * 0.25;
    // Running water strips the ground down to the rock, and what it leaves behind covers the rock again.
    float rock = smoothstep(0.50, 0.68, slope + highland + worn * 0.15 - settled * 0.25);
    // Snow collects in hollows and slides off steep slopes.
    float snow = smoothstep(0.20, 0.25, height + settled * 0.03 - worn * 0.015) * (1.0 - smoothstep(0.55, 0.75, slope));
    // Stones pile up below cliffs, where it isn't too steep for them to stay.
    float scree = smoothstep(0.14, 0.34, stones + detail * 0.25) * smoothstep(0.10, 0.22, steepness) * (1.0 - smoothstep(0.60, 0.75, steepness));
    // Grass needs soil that stays in place, and does best where there is water.
    float soil = smoothstep(0.24, 0.42, slope + highland + worn * 0.10 - settled * 0.15 - water * 0.08);
    // Glaciers leave bare rock behind on the slopes, and cover everything while they last.
    vec4 frozen = texture(iceMap, inUv);
    rock = max(rock, smoothstep(0.35, 0.60, slope + frozen.z * 0.12) * smoothstep(0.1, 0.4, frozen.z));
    // Moraines are heaps of stones, with soil and some grass between them where they are flat.
    float moraine = smoothstep(0.15, 0.6, frozen.w + detail * 0.4 + patches * 0.15);
    // Volcanoes are bare too: dark ash, and lava that is darker still. Glaciers scrape them off.
    vec4 marks = texture(landmarkMap, inUv);
    marks.xyz *= 1.0 - smoothstep(0.1, 0.4, frozen.z);
    float lava = smoothstep(0.25, 0.60, marks.x + detail * 0.25);
    float ash = smoothstep(0.30, 0.60, marks.z + detail * 0.3 + patches * 0.2);
    float ejecta = smoothstep(0.25, 0.75, marks.w + detail * 0.5 + patches * 0.15);
    float ice = smoothstep(0.10, 0.30, frozen.x + detail * 0.15);
    float firn = smoothstep(0.40, 0.60, frozen.y + patches * 0.15 + detail * 0.2);
    snow = mix(snow * (1.0 - lava), firn, ice);
    lava *= 1.0 - ice;
    float bare = ice * (1.0 - firn);
    rock *= 1.0 - ice;
    rock *= 1.0 - snow;
    rock *= 1.0 - moraine * 0.8;
    rock *= (1.0 - ash * 0.6) * (1.0 - ejecta * 0.7);
    rock = max(rock, lava);
    scree = max(scree, moraine * smoothstep(0.10, 0.35, slope + detail * 0.2));
    scree = max(scree * (1.0 - ash * 0.7), ejecta * smoothstep(-0.15, 0.25, detail + (marks.w - 0.5) * 0.4) * 0.8);
    scree *= (1.0 - snow) * (1.0 - rock) * (1.0 - ice);
    soil = max(soil, max(moraine * 0.75, max(ash, ejecta)));
    soil *= (1.0 - snow) * (1.0 - rock) * (1.0 - scree) * (1.0 - ice);
    float grass = (1.0 - snow) * (1.0 - ice) * (1.0 - rock) * (1.0 - scree) * (1.0 - soil);
    cover(kGrass, grass);
    // From dry ridges to damp valley floors.
    float damp = clamp(water * 1.2 + settled * 0.5 - highland * 1.5 + patches * 0.4, 0.0, 1.0);
    color *= mix(vec3(1.28, 1.08, 1.0), vec3(0.72, 0.92, 0.75), damp);
    // Gravel is greyer than soil. Rivers leave it on the plains below glaciers.
    vec3 above = color;
    cover(kSoil, soil);
    color = above + (color - above) * mix(mix(vec3(1.0), vec3(0.78, 0.90, 1.05), max(moraine, ejecta)), vec3(0.36, 0.30, 0.29), ash);
    cover(kScree, scree);
    above = color;
    coverAllSides(kRock, rock);
    color = above + (color - above) * mix(vec3(mix(1.0, 0.55, ash)), vec3(0.22, 0.20, 0.20), lava);
    cover(kSnow, snow + bare);
    color *= (1.0 + patches * 0.5) / total;
    // A dark crust forms on lava, and what is still hot shows through the cracks.
    float hot = marks.y * lava;
    float cracks = smoothstep(0.15, 0.75, hot * 1.25 - (detail + 0.35) * 0.55);
    glow = mix(vec3(0.9, 0.06, 0.005), vec3(5.5, 1.5, 0.18), cracks * hot) * cracks + vec3(0.25, 0.02, 0.0) * hot * hot;
    // Bare ice is blue-grey, with dirt on it where it is thin. Its bumps come from the snow's.
    vec3 glacier = mix(vec3(0.20, 0.20, 0.19), vec3(0.33, 0.46, 0.54), smoothstep(0.2, 0.9, frozen.x + detail * 0.4)) * (1.0 + detail * 0.5);
    // Rock melts out of it, in dark bands along the flow.
    glacier = mix(glacier, vec3(0.13, 0.12, 0.11) * (1.0 + detail), smoothstep(0.15, 0.7, frozen.w + detail * 0.3) * 0.85);
    color = mix(color, glacier, bare);
    normal = normalize(normal);
    roughness = clamp(roughness / total, 0.25, 1.0);
    roughness = mix(roughness, 0.35, bare);
    openness /= total;
}

void main() {
    positionDx = dFdx(inPosition);
    positionDy = dFdy(inPosition);
    vec4 light = texture(lightMap, inUv);
    terrainNormal = vec3(light.xy * 2.0 - 1.0, 0.0);
    terrainNormal.z = sqrt(max(1.0 - dot(terrainNormal.xy, terrainNormal.xy), 0.01));

    // A scan enlarged until it only shows broad patches. It hides the repetition of the others and roughens their borders.
    vec2 patchUv = mat2(0.8, 0.6, -0.6, 0.8) * inPosition.xy;
    float patches = dot(texture(materialColor, vec3(patchUv / 1.7, kSoil)).rgb, vec3(3.0)) - 1.2;
    float detail = texture(materialColor, vec3(patchUv / 0.27, kScree)).a - 0.5;
    if (sandy > 0.5) coverDesert(patches, detail);
    else coverLand(patches, detail);

    const vec3 sunColor = vec3(3.5, 3.05, 2.45), skyColor = vec3(0.34, 0.45, 0.62);
    float lit = max(dot(normal, toSun), 0.0);
    // Black is see-through on an additive display, so some light gets everywhere.
    vec3 sky = skyColor * mix(0.25, 1.0, light.w) * openness;
    // Sunlit ground lights up the slopes around it.
    vec3 bounce = sunColor * 0.12 * color * (1.0 - light.w);
    vec3 result = color * (sunColor * lit * light.z + sky + bounce);
    result += sunColor * light.z * lit * specular(normal, normalize(inToEye), lit);
    result += glow;
    outColor = vec4(toneMap(result) * inVisibility, inVisibility);  // premultiplied alpha
}
