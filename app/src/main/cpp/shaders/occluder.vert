#version 450
#extension GL_EXT_multiview : require
#extension GL_GOOGLE_include_directive : require
#define DEPTH_SET 0
#include "depth.glsl"

// Draws the room mesh as an invisible occluder, except where live depth sees past it.
layout(push_constant) uniform Push { mat4 viewProjection[2]; };
layout(location = 0) in vec3 inPosition;
layout(location = 0) out float outGone;

// How much of the last few images agree that what was here is gone, from 0 to 1.
float gone(vec3 position) {
    vec2 total = vec2(0.0);
    for (int i = 0; i < kImages; ++i) {
        if (header.weights[i] <= 0.0) continue;
        DepthView view = header.views[2 * i + gl_ViewIndex];
        vec3 p = (view.toCamera * vec4(position, 1.0)).xyz;
        vec2 pixel;
        if (!toPixel(view, p, pixel)) continue;
        // Everything around the point has to be further away, so a noisy edge doesn't count.
        float nearest = depthAt(i, kNearest, ivec2(round(pixel)));
        if (nearest <= 0.0) continue;
        float error = max(-p.z, 1.0);
        float seenPast = isinf(nearest) ? 1.0 : smoothstep(0.05 * error, 0.09 * error, nearest + p.z);
        total += header.weights[i] * vec2(seenPast, 1.0);
    }
    return total.y > 0.0 ? total.x / total.y : 0.0;
}

void main() {
    outGone = gone((header.worldToTerrain * vec4(inPosition, 1.0)).xyz);
    gl_Position = viewProjection[gl_ViewIndex] * vec4(inPosition, 1.0);
}
