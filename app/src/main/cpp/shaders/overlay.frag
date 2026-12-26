#version 450
layout(set = 0, binding = 0) uniform sampler2D atlas;  // 0.5 on the edges of characters, more inside
layout(location = 0) in vec4 inColor;
layout(location = 1) in vec2 inUv;
layout(location = 0) out vec4 outColor;

void main() {
    float inside = texture(atlas, inUv).r;
    float width = max(fwidth(inside), 0.001) * 0.7;
    float coverage = inUv.x < 0.0 ? 1.0 : smoothstep(0.5 - width, 0.5 + width, inside);
    outColor = inColor * coverage;
}
