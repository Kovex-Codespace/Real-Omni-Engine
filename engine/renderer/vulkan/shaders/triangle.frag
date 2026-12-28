#version 450
layout(location = 0) in vec3 color;
layout(location = 1) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D baseColorTexture;

layout(push_constant) uniform DrawConstants {
    mat4 mvp;
    vec4 baseColor;
} drawData;

layout(location = 0) out vec4 outColor;

void main() {
    vec4 texel = texture(baseColorTexture, uv);
    outColor = vec4(color * drawData.baseColor.rgb * texel.rgb,
                    drawData.baseColor.a * texel.a);
}
