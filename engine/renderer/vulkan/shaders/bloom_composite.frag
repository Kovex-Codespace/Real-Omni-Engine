#version 450
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D sceneColor;

// bloom: x = intensity, y = threshold, z = radius in pixels, w = enabled
// tonemap: x = exposure, y = mode (0 = off, 1 = ACES)
layout(push_constant) uniform BloomConstants {
    vec4 bloom;
    vec4 tonemap;
} bloomData;

// ACES filmic approximation (Narkowicz fit), matching roe_tonemap.h.
vec3 acesFilm(vec3 x) {
    x = max(x, vec3(0.0));
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}

layout(location = 0) out vec4 outColor;

void main() {
    vec4 scene = texture(sceneColor, uv);
    vec3 base = scene.rgb;
    if (bloomData.bloom.w > 0.5 && bloomData.bloom.x > 0.0) {
        vec2 texel = 1.0 / vec2(textureSize(sceneColor, 0));
        float radius = max(bloomData.bloom.z, 0.0);
        const int kTaps = 12;
        vec3 glow = vec3(0.0);
        float weight_sum = 0.0;
        for (int i = 0; i < kTaps; ++i) {
            float angle = float(i) * 2.39996323; // golden angle spiral
            float r = sqrt((float(i) + 0.5) / float(kTaps)) * radius;
            vec2 offset = vec2(cos(angle), sin(angle)) * texel * r;
            vec3 sample_color =
                texture(sceneColor, clamp(uv + offset, vec2(0.0), vec2(1.0))).rgb;
            float luminance = dot(sample_color, vec3(0.2126, 0.7152, 0.0722));
            float contribution = max(luminance - bloomData.bloom.y, 0.0) /
                                 max(luminance, 1e-4);
            float weight = 1.0 - 0.5 * (r / max(radius, 1e-5));
            glow += sample_color * contribution * weight;
            weight_sum += weight;
        }
        glow /= max(weight_sum, 1e-4);
        base += glow * bloomData.bloom.x;
    }
    // ACES is the final output stage, after fog (scene pass) and bloom.
    // No clamp before it: clamping here first would double-crush highlights.
    if (bloomData.tonemap.y > 0.5) {
        base = acesFilm(base * bloomData.tonemap.x);
    }
    outColor = vec4(clamp(base, 0.0, 1.0), 1.0);
}
