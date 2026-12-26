#version 450
#extension GL_EXT_multiview : require

// Terrain space: x across, y away from the viewer, z up. One matrix per eye.
layout(push_constant) uniform Push { mat4 modelViewProjection[2]; };
layout(set = 0, binding = 0) uniform sampler2D heightmap;

layout(location = 0) in vec2 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 0) out vec2 outUv;
layout(location = 1) out float outHeight;

void main() {
    outUv = inUv;
    outHeight = textureLod(heightmap, inUv, 0.0).r;
    gl_Position = modelViewProjection[gl_ViewIndex] * vec4(inPosition, outHeight, 1.0);
}
