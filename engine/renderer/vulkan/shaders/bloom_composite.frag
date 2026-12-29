#version 450
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D sceneColor;
layout(set = 0, binding = 1) uniform sampler2D depthTexture;

// bloom: x = intensity, y = threshold, z = radius in pixels, w = enabled
// tonemap: x = exposure, y = mode (0 = off, 1 = ACES)
// gtao: x = radius world, y = intensity, z = bias, w = samples (0 = off)
// contact: x = strength, y = length world, z = thickness, w = enabled
layout(push_constant) uniform CompositeConstants {
    vec4 bloom;
    vec4 tonemap;
    vec4 gtao;
    vec4 contact;
    mat4 invViewProjection;
} compositeData;

// ACES filmic approximation (Narkowicz fit), matching roe_tonemap.h.
vec3 acesFilm(vec3 x) {
    x = max(x, vec3(0.0));
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}

vec3 worldAt(vec2 sampleUv, float depth) {
    vec4 clip = vec4(sampleUv * 2.0 - 1.0, depth, 1.0);
    vec4 world = compositeData.invViewProjection * clip;
    return world.xyz / max(abs(world.w), 1e-6);
}

layout(location = 0) out vec4 outColor;

void main() {
    vec2 texel = 1.0 / vec2(textureSize(sceneColor, 0));
    vec4 scene = texture(sceneColor, uv);
    vec3 base = scene.rgb;
    float centerDepth = texture(depthTexture, uv).r;
    vec3 worldPos = worldAt(uv, centerDepth);
    vec3 worldDx = dFdx(worldPos);
    vec3 worldDy = dFdy(worldPos);
    float pixelWorld = max(length(worldDx) + length(worldDy), 1e-5);
    vec3 normalCross = cross(worldDx, worldDy);
    float normalLength = length(normalCross);
    vec3 normal = normalLength > 1e-8 ? normalCross / normalLength : vec3(0.0, 1.0, 0.0);
    if (normalLength > 1e-8 && centerDepth < 0.9999) {
        vec3 nearPoint = worldAt(uv, 0.0);
        if (dot(normal, nearPoint - worldPos) < 0.0) normal = -normal;
    }

    // Contact shadow first: short screen-space march toward the key light.
    if (compositeData.contact.w > 0.5 && compositeData.contact.x > 0.0 &&
        centerDepth < 0.9999) {
        vec2 lightDir = normalize(vec2(0.45, 0.89));
        float lengthPx = clamp(compositeData.contact.y / pixelWorld, 1.0, 64.0);
        const int steps = 8;
        float occluded = 0.0;
        for (int i = 1; i <= steps; ++i) {
            float t = float(i) / float(steps);
            vec2 sampleUv = clamp(uv + lightDir * texel * lengthPx * t,
                                  vec2(0.0), vec2(1.0));
            float sampleDepth = texture(depthTexture, sampleUv).r;
            if (sampleDepth >= 0.9999 || sampleDepth >= centerDepth) continue;
            vec3 sampleWorld = worldAt(sampleUv, sampleDepth);
            float dist = length(sampleWorld - worldPos);
            if (dist > compositeData.contact.y || dist <= 1e-4) continue;
            float depthDelta = centerDepth - sampleDepth;
            float thickness = clamp(compositeData.contact.z, 1e-4, 1.0);
            float weight = clamp(1.0 - depthDelta / thickness, 0.0, 1.0);
            occluded = max(occluded, (1.0 - t) * weight);
        }
        base *= 1.0 - clamp(compositeData.contact.x * occluded, 0.0, 1.0);
    }

    // GTAO: depth-reconstructed screen-space occlusion around world normal.
    if (compositeData.gtao.w >= 1.0 && compositeData.gtao.y > 0.0 &&
        centerDepth < 0.9999) {
        int taps = clamp(int(compositeData.gtao.w + 0.5), 1, 16);
        float radiusWorld = max(compositeData.gtao.x, 1e-4);
        float radiusPx = clamp(radiusWorld / pixelWorld, 1.0, 64.0);
        float occlusion = 0.0;
        for (int i = 0; i < taps; ++i) {
            float angle = (float(i) + 0.5) / float(taps) * 6.2831853;
            float r = sqrt((float(i) + 0.5) / float(taps)) * radiusPx;
            vec2 sampleUv = clamp(uv + vec2(cos(angle), sin(angle)) * texel * r,
                                  vec2(0.0), vec2(1.0));
            float sampleDepth = texture(depthTexture, sampleUv).r;
            if (sampleDepth >= 0.9999) continue;
            vec3 sampleWorld = worldAt(sampleUv, sampleDepth);
            vec3 toSample = sampleWorld - worldPos;
            float dist = length(toSample);
            if (dist <= 1e-4 || dist >= radiusWorld) continue;
            float ndl = dot(toSample / dist, normal);
            float horizon = clamp(ndl - compositeData.gtao.z, 0.0, 1.0);
            occlusion += horizon * (1.0 - dist / radiusWorld);
        }
        float visibility = clamp(1.0 - compositeData.gtao.y * occlusion / float(taps),
                                 0.0, 1.0);
        base *= visibility;
    }

    // Bloom after fog/AO and before ACES.
    if (compositeData.bloom.w > 0.5 && compositeData.bloom.x > 0.0) {
        float radius = max(compositeData.bloom.z, 0.0);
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
            float contribution = max(luminance - compositeData.bloom.y, 0.0) /
                                 max(luminance, 1e-4);
            float weight = 1.0 - 0.5 * (r / max(radius, 1e-5));
            glow += sample_color * contribution * weight;
            weight_sum += weight;
        }
        glow /= max(weight_sum, 1e-4);
        base += glow * compositeData.bloom.x;
    }
    // ACES is the final output stage, after fog, AO/contact shadows and bloom.
    // No clamp before it: clamping here first would double-crush highlights.
    if (compositeData.tonemap.y > 0.5) {
        base = acesFilm(base * compositeData.tonemap.x);
    }
    outColor = vec4(clamp(base, 0.0, 1.0), 1.0);
}
