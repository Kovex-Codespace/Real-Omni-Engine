#version 450
layout(location = 0) in vec3 color;
layout(location = 1) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D baseColorTexture;

layout(push_constant) uniform DrawConstants {
    mat4 mvp;
    vec4 baseColor;
    vec4 tonemapParams; // x: exposure, y: mode (0 = off, 1 = ACES)
} drawData;

layout(location = 0) out vec4 outColor;

// ACES filmic approximation (Narkowicz fit). Must match the CPU reference
// in engine/renderer/include/roe_tonemap.h, which the tests pin down.
vec3 acesFilm(vec3 x) {
    x = max(x, vec3(0.0));
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}

void main() {
    vec4 texel = texture(baseColorTexture, uv);
    vec3 linearColor = color * drawData.baseColor.rgb * texel.rgb;
    // Final output stage: tonemap the shaded color. Mode 0 (Fast Test /
    // 2D overlay draws) is an exact passthrough.
    if (drawData.tonemapParams.y > 0.5) {
        linearColor = acesFilm(linearColor * drawData.tonemapParams.x);
    }
    outColor = vec4(linearColor, drawData.baseColor.a * texel.a);
}
