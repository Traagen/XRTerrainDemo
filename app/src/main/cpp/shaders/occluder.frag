#version 450
layout(location = 0) in float inGone;

void main() {
    if (inGone > 0.5) discard;
}
