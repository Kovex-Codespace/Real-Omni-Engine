#version 450
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec2 inUv;
layout(location = 0) out vec3 color;
layout(location = 1) out vec2 uv;

layout(push_constant) uniform DrawConstants {
    mat4 mvp;
    vec4 baseColor;
    vec4 tonemapParams; // x: exposure, y: mode (0 = off, 1 = ACES)
} drawData;

void main() {
    gl_Position = drawData.mvp * vec4(inPosition, 1.0);
    color = inColor;
    uv = inUv;
}
