#version 450
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D sceneColor;
layout(set = 0, binding = 1) uniform sampler2D depthTexture;
// Material albedo from the scene pass (second color attachment):
// rgb = true albedo, a = 1 where a surface was drawn, 0 on sky /
// cleared pixels, where the composite falls back to estimating
// albedo from the lit base color.
layout(set = 0, binding = 5) uniform sampler2D albedoTexture;

// Volumetric fog uniforms (same buffer as the scene-pass post uniforms):
// volColorDensity: rgb = fog color, a = density (0 = off)
// volParams: x = height falloff, y = base height, z = anisotropy g,
//            w = intensity
// volLight: xyz = direction TO the key light, w = max raymarch distance
// volMisc: x = steps, y = start distance, z = max opacity, w = enabled
// volShadow: x = shadow strength (0 = off), y = march length toward the
//            light in world units, z = depth taps per fog sample,
//            w = soft-edge / tolerance width in world units
layout(set = 0, binding = 2) uniform PostProcessUniforms {
    mat4 invViewProjection;
    vec4 fogColorDensity;
    vec4 fogParams;
    vec4 volColorDensity;
    vec4 volParams;
    vec4 volLight;
    vec4 volMisc;
    vec4 volShadow;
    // omniParams: x = strength * tier scale, y = enabled,
    //             z = leak softness, w = packed probe count
    // omniParams2: x = influence radius, y = probe spacing
    // omniGridOrigin: xyz = grid origin, w = cell size (= radius)
    // omniGridDims: xyz = grid dimensions in cells
    vec4 omniParams;
    vec4 omniParams2;
    vec4 omniGridOrigin;
    vec4 omniGridDims;
} post;

// Omni-GI probes (CPU-measured, packed by PackOmniGiProbesForScreen):
// positionConfidence: xyz = world position, w = confidence
// colorWall: rgb = mean indirect irradiance, w = wall distance
// wallNormalValid: xyz = wall normal (open side), w = 1 if usable
// gradientX/Y/Z: rgb = directional color gradient per axis, so the
//   light for surface normal n is color + n.x*gx + n.y*gy + n.z*gz
// wallDistancesA: wall plane offsets +x, -x, +y, -y
// wallDistancesB: +z, -z, z = 1 when axis distances are measured
struct OmniGiProbe {
    vec4 positionConfidence;
    vec4 colorWall;
    vec4 wallNormalValid;
    vec4 gradientX;
    vec4 gradientY;
    vec4 gradientZ;
    vec4 wallDistancesA;
    vec4 wallDistancesB;
};
layout(set = 0, binding = 3) readonly buffer OmniGiProbes {
    OmniGiProbe probes[];
} omniGi;
// Probe grid cell table: (start, count) into the probe buffer,
// probes packed in cell order. Each pixel checks its 27 neighbouring
// cells instead of scanning the whole field.
layout(set = 0, binding = 4) readonly buffer OmniGiGrid {
    uvec2 cells[];
} omniGrid;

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

vec3 unprojectNdc(vec3 ndc) {
    vec4 world = compositeData.invViewProjection * vec4(ndc, 1.0);
    return world.xyz / world.w;
}

// Camera position recovered from the inverse view-projection (near->far
// rays through opposite frustum corners intersect at the camera), the same
// trick triangle.frag uses. Returns false for orthographic projections.
bool cameraPosition(out vec3 camera) {
    vec3 a = unprojectNdc(vec3(-1.0, -1.0, 0.0));
    vec3 b = unprojectNdc(vec3(-1.0, -1.0, 1.0));
    vec3 c = unprojectNdc(vec3(1.0, 1.0, 0.0));
    vec3 d = unprojectNdc(vec3(1.0, 1.0, 1.0));
    vec3 r1 = b - a;
    vec3 r2 = d - c;
    float a11 = dot(r1, r1);
    float a12 = dot(r1, r2);
    float a22 = dot(r2, r2);
    float det = a11 * a22 - a12 * a12;
    if (abs(det) < 1e-6 * max(a11 * a22, 1e-12)) return false;
    vec3 w = a - c;
    float b1 = dot(r1, w);
    float b2 = dot(r2, w);
    float t = (a12 * b2 - a22 * b1) / det;
    camera = a + r1 * t;
    return true;
}

// Shadow occlusion for one fog sample: march from the sample toward the
// key light and test the scene depth buffer (there is no shadow map yet;
// this is the same screen-space basis as contact shadows/GTAO). A depth
// surface lying near the light segment blocks the direct inscatter, so
// shafts break up behind geometry. Screen-space limits apply: occluders
// outside the frame or hidden behind other surfaces cannot block, and
// thin geometry can leak. Returns visibility in [1 - strength, 1];
// strength 0 returns 1 (legacy unoccluded fog).
float fogShadowVisibility(vec3 pos, vec3 lightDir, mat4 viewProjection,
                          int maxShadowSteps) {
    float strength = clamp(post.volShadow.x, 0.0, 1.0);
    float lengthWorld = post.volShadow.y;
    if (strength <= 0.0 || lengthWorld <= 0.0 || maxShadowSteps <= 0)
        return 1.0;
    int taps = clamp(min(int(post.volShadow.z + 0.5), maxShadowSteps), 1, 16);
    float bias = max(post.volShadow.w, 0.0);
    float occlusion = 0.0;
    for (int k = 1; k <= taps; ++k) {
        float s = lengthWorld * float(k) / float(taps);
        vec3 probe = pos + lightDir * s;
        vec4 clip = viewProjection * vec4(probe, 1.0);
        if (clip.w <= 1e-6) continue;
        vec3 ndc = clip.xyz / clip.w;
        if (ndc.x < -1.0 || ndc.x > 1.0 || ndc.y < -1.0 || ndc.y > 1.0 ||
            ndc.z < 0.0 || ndc.z > 1.0)
            continue;
        vec2 probeUv = ndc.xy * 0.5 + 0.5;
        float sceneDepth = texture(depthTexture, probeUv).r;
        if (sceneDepth >= 0.9999) continue;
        // The probe must be behind the visible surface at that pixel,
        // and that surface must lie near the light segment.
        if (ndc.z <= sceneDepth) continue;
        vec3 occluder = worldAt(probeUv, sceneDepth);
        vec3 toOccluder = occluder - pos;
        float along = dot(toOccluder, lightDir);
        if (along <= bias || along > lengthWorld) continue;
        float perp = length(toOccluder - lightDir * along);
        float thickness = max(0.08, s * 0.05) + bias;
        float hit = clamp(1.0 - perp / thickness, 0.0, 1.0);
        occlusion = max(occlusion, hit);
        if (occlusion >= 0.999) break;
    }
    return 1.0 - strength * occlusion;
}

// Volumetric fog raymarch, mirroring EvaluateVolumetricFog on the CPU:
// height-attenuated density, Henyey-Greenstein forward scattering toward
// the key light (light shafts), soft-capped phase and capped opacity so
// the frame keeps contrast instead of washing white. Each sample's
// inscatter is reduced by fogShadowVisibility; extinction is unchanged.
vec3 applyVolumetricFog(vec3 base, vec3 worldPos, float centerDepth,
                        vec2 sampleUv, int maxSteps, int maxShadowSteps,
                        mat4 viewProjection) {
    if (post.volMisc.w < 0.5 || post.volColorDensity.a <= 0.0 ||
        post.volParams.w <= 0.0)
        return base;
    vec3 camera;
    if (!cameraPosition(camera)) return base;
    vec3 toSurface = worldPos - camera;
    float surfaceDistance = length(toSurface);
    vec3 rayDir;
    float farDistance;
    if (centerDepth < 0.9999 && surfaceDistance > 1e-4) {
        rayDir = toSurface / surfaceDistance;
        farDistance = min(surfaceDistance, post.volLight.w);
    } else {
        // Sky: march to the far limit along the view ray.
        vec3 farPoint = unprojectNdc(vec3(sampleUv * 2.0 - 1.0, 1.0));
        rayDir = normalize(farPoint - camera);
        farDistance = post.volLight.w;
    }
    float nearDistance = min(post.volMisc.y, farDistance);
    if (farDistance <= nearDistance) return base;
    vec3 lightDir = normalize(post.volLight.xyz);
    float cosTheta = clamp(dot(rayDir, lightDir), -1.0, 1.0);
    float g = clamp(post.volParams.z, -0.9, 0.9);
    float denom = 1.0 + g * g - 2.0 * g * cosTheta;
    float phase = (1.0 - g * g) / max(denom * sqrt(max(denom, 1e-6)), 1e-6);
    float phaseCapped = phase / (1.0 + 0.35 * phase);
    int steps = clamp(min(int(post.volMisc.x + 0.5), maxSteps), 4, 32);
    float stepLength = (farDistance - nearDistance) / float(steps);
    // Per-pixel jitter hides raymarch banding.
    float jitter = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) *
                         43758.5453);
    float transmittance = 1.0;
    vec3 inscatter = vec3(0.0);
    for (int i = 0; i < steps; ++i) {
        float t = nearDistance + (float(i) + jitter) * stepLength;
        vec3 pos = camera + rayDir * t;
        float aboveBase = max(pos.y - post.volParams.y, 0.0);
        float density = post.volColorDensity.a *
                        exp(-post.volParams.x * aboveBase);
        if (density <= 0.0) continue;
        float stepTransmittance = exp(-density * stepLength);
        float visibility =
            fogShadowVisibility(pos, lightDir, viewProjection, maxShadowSteps);
        inscatter += post.volColorDensity.rgb *
                     (1.0 - stepTransmittance) * transmittance * visibility;
        transmittance *= stepTransmittance;
        if (transmittance < 0.01) break;
    }
    float minTransmittance = 1.0 - clamp(post.volMisc.z, 0.0, 1.0);
    if (transmittance < minTransmittance) {
        inscatter *= (1.0 - minTransmittance) /
                     max(1.0 - transmittance, 1e-6);
        transmittance = minTransmittance;
    }
    return base * transmittance +
           inscatter * post.volParams.w * phaseCapped;
}

// Omni-GI probe composite, mirroring ApplyOmniGiToPixel on the CPU:
// inverse-distance weights times the leak factor inside a world-fixed
// influence radius, confidence-weighted (never double-added when the
// screen-space layer joins), scaled by the surface brightness
// estimate. Each probe contributes its directional estimate for the
// surface normal, probes behind the surface plane are down-weighted,
// and leak uses the six axis wall planes when measured (the floor
// below a probe no longer hides the wall beside it). Probes are
// reached through the uniform grid (27 neighbouring cells), so
// per-pixel cost follows local density, not field size; worst case
// is still the whole packed field. Disabled (Fast Test) returns
// base unchanged.
vec3 applyOmniGi(vec3 base, vec3 worldPos, vec3 normal,
                 float centerDepth) {
    if (post.omniParams.y < 0.5 || post.omniParams.x <= 0.0 ||
        centerDepth >= 0.9999)
        return base;
    float radius = max(post.omniParams2.x, 0.1);
    float softness = max(post.omniParams.z, 0.01);
    float weightSum = 0.0;
    vec3 colorSum = vec3(0.0);
    float confidenceSum = 0.0;
    ivec3 dims = ivec3(post.omniGridDims.xyz + 0.5);
    float cellSize = max(post.omniGridOrigin.w, 0.01);
    ivec3 center = ivec3(floor((worldPos - post.omniGridOrigin.xyz) /
                               cellSize));
    for (int cz = -1; cz <= 1; ++cz)
    for (int cy = -1; cy <= 1; ++cy)
    for (int cx = -1; cx <= 1; ++cx) {
        ivec3 coord = center + ivec3(cx, cy, cz);
        if (any(lessThan(coord, ivec3(0))) ||
            any(greaterThanEqual(coord, dims)))
            continue;
        uvec2 cell = omniGrid.cells[coord.x +
                                    dims.x * (coord.y + dims.y * coord.z)];
        for (uint j = 0u; j < cell.y; ++j) {
        OmniGiProbe probe = omniGi.probes[cell.x + j];
        if (probe.wallNormalValid.w < 0.5) continue;
        float confidence = clamp(probe.positionConfidence.w, 0.0, 1.0);
        if (confidence <= 0.0) continue;
        vec3 delta = worldPos - probe.positionConfidence.xyz;
        float distSq = dot(delta, delta);
        if (distSq >= radius * radius) continue;
        float leak;
        if (probe.wallDistancesB.z > 0.5) {
            // Six axis wall planes; the tightest one decides.
            vec3 plus = vec3(probe.wallDistancesA.x,
                             probe.wallDistancesA.z,
                             probe.wallDistancesB.x) - delta;
            vec3 minus = vec3(probe.wallDistancesA.y,
                              probe.wallDistancesA.w,
                              probe.wallDistancesB.y) + delta;
            float signedDistance = min(min(plus.x, plus.y),
                                       min(plus.z, minus.x));
            signedDistance = min(signedDistance, min(minus.y, minus.z));
            leak = smoothstep(-softness, softness, signedDistance);
        } else {
            float signedDistance = probe.colorWall.w +
                                   dot(delta, probe.wallNormalValid.xyz);
            leak = smoothstep(-softness, softness, signedDistance);
        }
        if (leak <= 0.0) continue;
        float window = 1.0 - distSq / (radius * radius);
        float dist = sqrt(distSq);
        float facing = 1.0;
        if (dist > 1e-4) {
            float cosine = dot(normal, -delta) / dist;
            facing = 0.25 + 0.75 * clamp(cosine * 0.5 + 0.5, 0.0, 1.0);
        }
        // Smootherstep window over softened falloff times the
        // locality factor, mirroring OmniGiProbeWeight: nearest
        // probes lead so the field keeps its near-to-far gradient
        // instead of washing flat, window still blends smoothly.
        float smoothWindow = window * window * (3.0 - 2.0 * window);
        float weight = smoothWindow * leak * facing * confidence /
                       (0.5 + distSq) / (0.7 + 0.3 * distSq);
        weightSum += weight;
        vec3 directional = max(probe.colorWall.rgb +
                                   normal.x * probe.gradientX.rgb +
                                   normal.y * probe.gradientY.rgb +
                                   normal.z * probe.gradientZ.rgb,
                               vec3(0.0));
        // Spatial gradient, mirroring EvaluateOmniGiProbeAt: the
        // packed gradient is pre-windowed by 0.75, so the CPU rate
        // 0.45 becomes 0.6 here. Offset clamped to one spacing;
        // adjustment capped so it shapes, never invents light.
        float spacing = max(post.omniParams2.y, 0.05);
        vec3 offset = delta;
        float offsetLength = length(offset);
        if (offsetLength > spacing)
            offset *= spacing / offsetLength;
        vec3 growth = (probe.gradientX.rgb * offset.x +
                       probe.gradientY.rgb * offset.y +
                       probe.gradientZ.rgb * offset.z) / spacing;
        vec3 cap = 0.6 * directional + vec3(0.05);
        directional = max(directional +
                              clamp(0.6 * growth, -cap, cap),
                          vec3(0.0));
        // Grounding, mirroring OmniGiDirectionalOcclusion on CPU:
        // a wall close beside the point blocks part of the
        // hemisphere, so corners and object feet receive less
        // bounce than open floor. plus/minus are the point's
        // distances to the six wall planes on the open side.
        if (probe.wallDistancesB.z > 0.5) {
            vec3 plus = vec3(probe.wallDistancesA.x,
                             probe.wallDistancesA.z,
                             probe.wallDistancesB.x) - delta;
            vec3 minus = vec3(probe.wallDistancesA.y,
                              probe.wallDistancesA.w,
                              probe.wallDistancesB.y) + delta;
            float occlusion = 1.0;
            for (int axis = 0; axis < 3; ++axis) {
                float alignPlus = -normal[axis];
                float alignMinus = normal[axis];
                if (plus[axis] >= 0.0)
                    occlusion *= 1.0 - 0.45 * 0.5 * (1.0 - alignPlus) /
                                     (1.0 + plus[axis] * plus[axis]);
                if (minus[axis] >= 0.0)
                    occlusion *= 1.0 - 0.45 * 0.5 * (1.0 - alignMinus) /
                                     (1.0 + minus[axis] * minus[axis]);
            }
            directional *= clamp(occlusion, 0.25, 1.0);
        }
        colorSum += directional * weight;
        confidenceSum += confidence * weight;
        }
    }
    if (weightSum <= 0.0) return base;
    vec3 indirect = colorSum / weightSum;
    // Coverage divisor 0.95 mirrors the CPU composite (0.6
    // saturated across a room and erased the gradient).
    float coverage = clamp(weightSum / 0.95, 0.0, 1.0);
    float confidence = clamp(confidenceSum / weightSum, 0.0, 1.0) * coverage;
    // True material albedo from the scene pass when available
    // (alpha 1): bounce scales by albedo exactly, so a dark
    // material in bright light stays dark and a white shadowed
    // floor receives the full bounce. Where no albedo was drawn
    // (alpha 0), fall back to the estimate curve mirroring
    // OmniGiAlbedoEstimate on CPU.
    vec4 albedoSample = texture(albedoTexture, uv);
    vec3 albedoEstimate = min(vec3(1.0),
        vec3(0.04) + 0.96 * pow(min(vec3(1.0),
            clamp(base, vec3(0.0), vec3(1.0)) * 2.4), vec3(0.65)));
    vec3 albedo = albedoSample.a > 0.5
                      ? clamp(albedoSample.rgb, vec3(0.0), vec3(1.0))
                      : albedoEstimate;
    return base + indirect * post.omniParams.x * confidence * albedo;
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

    // Order: contact shadow -> GTAO -> Omni-GI -> volumetric fog ->
    // bloom -> ACES.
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

    // Omni-GI after GTAO, before fog: indirect bounce joins the scene
    // color, then fog and bloom treat it like any other light.
    base = applyOmniGi(base, worldPos, normal, centerDepth);

    // Volumetric fog after contact/GTAO/Omni-GI, before bloom. The
    // view-projection for shadow occlusion is recovered once per pixel
    // here and shared by the main fog pass and every bloom tap, instead
    // of inverting per fog call.
    mat4 fogViewProjection = mat4(1.0);
    if (post.volShadow.x > 0.0 && post.volShadow.y > 0.0)
        fogViewProjection = inverse(post.invViewProjection);
    base = applyVolumetricFog(base, worldPos, centerDepth, uv, 32, 16,
                              fogViewProjection);

    // Bloom after fog and before ACES. Taps sample the fogged image: each
    // tap runs the same fog (capped at 4 steps) over its scene sample, so
    // glow comes from the post-fog picture, not the raw scene.
    if (compositeData.bloom.w > 0.5 && compositeData.bloom.x > 0.0) {
        float radius = max(compositeData.bloom.z, 0.0);
        const int kTaps = 12;
        vec3 glow = vec3(0.0);
        float weight_sum = 0.0;
        for (int i = 0; i < kTaps; ++i) {
            float angle = float(i) * 2.39996323; // golden angle spiral
            float r = sqrt((float(i) + 0.5) / float(kTaps)) * radius;
            vec2 offset = vec2(cos(angle), sin(angle)) * texel * r;
            vec2 tap_uv = clamp(uv + offset, vec2(0.0), vec2(1.0));
            vec3 sample_color = texture(sceneColor, tap_uv).rgb;
            float tap_depth = texture(depthTexture, tap_uv).r;
            // Bloom taps use fewer fog steps and shadow taps: glow only
            // needs the approximate post-fog color.
            sample_color = applyVolumetricFog(sample_color,
                                              worldAt(tap_uv, tap_depth),
                                              tap_depth, tap_uv, 4, 2,
                                              fogViewProjection);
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
    // ACES is the final output stage, after contact/GTAO, Omni-GI, fog
    // and bloom.
    // No clamp before it: clamping here first would double-crush highlights.
    if (compositeData.tonemap.y > 0.5) {
        base = acesFilm(base * compositeData.tonemap.x);
    }
    outColor = vec4(clamp(base, 0.0, 1.0), 1.0);
}
