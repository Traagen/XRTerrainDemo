#version 450
#extension GL_EXT_multiview : require
#extension GL_GOOGLE_include_directive : require
#define DEPTH_SET 1
#include "depth.glsl"

// Terrain space: x across, y away from the viewer, z up. One matrix per eye.
layout(push_constant) uniform Push { mat4 modelViewProjection[2]; };
layout(set = 0, binding = 0) uniform sampler2D heightmap;

layout(set = 0, binding = 2) uniform Shading {
    vec4 eyes[2];
    vec3 toSun;
    float heightScale;
    vec2 wind;
    float sandy;
};

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 0) out vec2 outUv;
layout(location = 1) out vec3 outPosition;
layout(location = 2) out vec3 outToEye;
layout(location = 3) out float outVisibility;

// How far one depth image shows something new, which the mesh lacks, in front of a point, from 0 to 1, and how much
// of that is known.
vec2 hiddenIn(int image, vec3 position) {
    DepthView view = header.views[2 * image + gl_ViewIndex];
    int resolution = header.resolution;
    vec3 p = (view.toCamera * vec4(position, 1.0)).xyz;
    vec2 texel;
    if (!toPixel(view, p, texel)) return vec2(0.0);
    vec4 f = frame(view);

    // Compare with each of the nearest samples and blend the results. Blending the distances
    // instead would invent points between an object and what is behind it.
    ivec2 centre = ivec2(round(texel));
    vec2 result = vec2(0.0);
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            ivec2 c = centre + ivec2(x, y);
            if (any(lessThan(c, ivec2(0))) || any(greaterThanEqual(c, ivec2(resolution)))) continue;
            float d = depthAt(image, kNew, c);
            if (d <= 0.0) continue;
            vec2 weights = max(1.5 - abs(vec2(c) - texel), 0.0);
            float weight = weights.x * weights.y, hidden = 0.0;
            if (!isinf(d)) {
                float error = max(d, 1.0);  // measured distances get less exact further away
                // The surface that the terrain stands on doesn't count, or its bumps would show through.
                vec2 slope = f.xy + (vec2(c) + 0.5) / resolution * f.zw;
                vec3 point = (view.fromCamera * vec4(slope * d, -d, 1.0)).xyz;
                const float margin = 0.1, bumps = 0.05;
                bool surface = point.z < bumps * error && all(greaterThan(point.xy, vec2(-margin))) && all(lessThan(point.xy, header.terrainSize + margin));
                if (!surface) hidden = smoothstep(0.02 * error, 0.06 * error, -p.z - d);
            }
            result += vec2(hidden, 1.0) * weight;
        }
    return result;
}

// 0 behind something new, 1 elsewhere. The mesh hides the terrain by itself. Single images are noisy, so let several of them vote.
float visibility(vec3 position) {
    vec2 total = vec2(0.0);
    for (int i = 0; i < kImages; ++i)
        if (header.weights[i] > 0.0) total += header.weights[i] * hiddenIn(i, position);
    return total.y > 0.0 ? 1.0 - smoothstep(0.25, 0.75, total.x / total.y) : 1.0;
}

void main() {
    outUv = inUv;
    outPosition = vec3(inPosition, textureLod(heightmap, inUv, 0.0).r);
    outToEye = eyes[gl_ViewIndex].xyz - outPosition;
    outVisibility = visibility(outPosition);
    gl_Position = modelViewProjection[gl_ViewIndex] * vec4(outPosition, 1.0);
}
