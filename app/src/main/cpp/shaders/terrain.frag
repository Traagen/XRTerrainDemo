#version 450
// Blends four textures by height and slope, as PixelShader.hlsl did. TerrainLighting works out the shadows.
// Layers: 0 low ground, 1 low slopes, 2 mid height and cliffs, 3 peaks. Alpha holds a blend height.

layout(set = 0, binding = 1) uniform sampler2DArray diffuseMaps;

layout(set = 0, binding = 2) uniform Shading {
    vec3 toSun;
    float heightScale;  // makes heights comparable with those of the original demo, whatever the size of the terrain
};
// Normal in xy, then how much of the sun and the sky each point can see.
layout(set = 0, binding = 3) uniform sampler2D lightMap;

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

// Bright colours fade towards white instead of being cut off. Approximates the ACES film curve.
vec3 toneMap(vec3 c) { return clamp(c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14), 0.0, 1.0); }

void main() {
    for (int i = 0; i < 4; ++i) layers[i] = texture(diffuseMaps, vec3(inUv * 10.0, i));
    vec4 light = texture(lightMap, inUv);
    vec3 normal = vec3(light.xy * 2.0 - 1.0, 0.0);
    normal.z = sqrt(max(1.0 - dot(normal.xy, normal.xy), 0.01));
    normal = normalize(normal);
    vec3 color = bySlope(acos(normal.z), inHeight * heightScale);

    const vec3 sunColor = vec3(1.50, 1.30, 1.02), skyColor = vec3(0.12, 0.165, 0.24);
    vec3 sun = sunColor * max(dot(normal, toSun), 0.0) * light.z;
    // Black is see-through on an additive display, so some light gets everywhere.
    vec3 sky = skyColor * mix(0.25, 1.0, light.w);
    // Sunlit ground lights up the slopes around it.
    vec3 bounce = sunColor * 0.12 * color * (1.0 - light.w);
    outColor = vec4(toneMap(color * (sun + sky + bounce)) * inVisibility, inVisibility);  // premultiplied alpha
}
