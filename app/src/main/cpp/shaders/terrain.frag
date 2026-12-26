#version 450
// Port of PixelShader.hlsl: blends four textures by height and slope.
// Layers: 0 low ground, 1 low slopes, 2 mid height and cliffs, 3 peaks. Alpha holds a blend height.

layout(set = 0, binding = 0) uniform sampler2D heightmap;
layout(set = 0, binding = 1) uniform sampler2DArray diffuseMaps;

// Makes heights comparable with those of the original demo, whatever the size of the terrain.
layout(set = 0, binding = 2) uniform Scale { float heightScale; };

layout(location = 0) in vec2 inUv;
layout(location = 1) in float inHeight;
layout(location = 2) in float inVisibility;
layout(location = 0) out vec4 outColor;

// Sampled once, outside any branch, so that mip selection is always well defined.
vec4 layers[4];

vec4 blendLayers(vec4 a, float weightA, vec4 b, float weightB) {
    const float depth = 0.2;
    float cutoff = max(a.a + weightA, b.a + weightB) - depth;
    float wa = max(a.a + weightA - cutoff, 0.0);
    float wb = max(b.a + weightB - cutoff, 0.0);
    return (a * wa + b * wb) / (wa + wb);
}

vec4 byHeight(float height, vec4 low, vec4 mid, vec4 high) {
    const float transition = 0.2, blendStart = 0.1, blendEnd = 0.3;
    if (height < transition) {
        float t = clamp((height - blendStart) / (transition - blendStart), 0.0, 1.0);
        return t == 0.0 ? low : blendLayers(low, 1.0 - t, mid, t);
    }
    float t = clamp((height - transition) / (blendEnd - transition), 0.0, 1.0);
    return t == 1.0 ? high : blendLayers(mid, 1.0 - t, high, t);
}

vec3 bySlope(float slope, float height) {
    vec4 steep = byHeight(height, layers[1], layers[2], layers[3]);
    if (slope < 0.6) {
        float t = slope / 0.6;
        return blendLayers(byHeight(height, layers[0], layers[2], layers[3]), 1.0 - t, steep, t).rgb;
    }
    if (slope < 0.7) {
        float t = (slope - 0.6) / 0.1;
        return blendLayers(steep, 1.0 - t, layers[2], t).rgb;
    }
    return layers[2].rgb;
}

float heightAt(vec2 offset) { return textureLod(heightmap, inUv + offset, 0.0).r * heightScale * 50.0; }

// Sobel filter over the heightmap.
vec3 estimateNormal() {
    const float o = 0.01;
    float zb = heightAt(vec2(0, -o)), zc = heightAt(vec2(o, -o)), zd = heightAt(vec2(o, 0)), ze = heightAt(vec2(o, o));
    float zf = heightAt(vec2(0, o)), zg = heightAt(vec2(-o, o)), zh = heightAt(vec2(-o, 0)), zi = heightAt(vec2(-o, -o));
    return normalize(vec3(zg + 2.0 * zh + zi - zc - 2.0 * zd - ze,
                          2.0 * zb + zc + zi - ze - 2.0 * zf - zg, 8.0));
}

// The original blended and lit gamma-encoded colours and wrote them out directly. The swapchain
// is sRGB, which encodes on write, so decode here to end up with the same values on screen.
vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main() {
    for (int i = 0; i < 4; ++i) layers[i] = texture(diffuseMaps, vec3(inUv * 10.0, i));
    vec3 normal = estimateNormal();
    vec3 color = bySlope(acos(clamp(normal.z, -1.0, 1.0)), inHeight * heightScale);
    vec3 toLight = normalize(vec3(-1.0, 0.5, 1.0));
    float diffuse = clamp(dot(normal, toLight), 0.0, 1.0);
    // Premultiplied alpha. Black is see-through on an additive display.
    outColor = vec4(srgbToLinear(clamp(color * (diffuse + 0.1), 0.0, 1.0)) * inVisibility, inVisibility);
}
