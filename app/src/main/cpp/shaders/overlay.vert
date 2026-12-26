#version 450
#extension GL_EXT_multiview : require

layout(push_constant) uniform Push { mat4 viewProjection[2]; };
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec4 inColor;
layout(location = 2) in vec2 inUv;
layout(location = 0) out vec4 outColor;
layout(location = 1) out vec2 outUv;

void main() {
    outColor = vec4(inColor.rgb * inColor.a, inColor.a);  // premultiplied
    outUv = inUv;
    gl_Position = viewProjection[gl_ViewIndex] * vec4(inPosition, 1.0);
}
