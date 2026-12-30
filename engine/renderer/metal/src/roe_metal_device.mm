// Native Metal backend (Apple platforms only, v0.8).
// Real Metal, not a translation layer. Big milestone: MTLDevice probe,
// first frame, scene meshes offscreen (depth, PBR, quality tiers, MSAA
// resolve, pixel readback), CAMetalLayer presentation for a window, and
// post stages: contact shadow -> GTAO -> volumetric fog -> bloom ->
// ACES, mirroring the Vulkan order (2D overlay after the composite).
// A real shown Mac/iPhone window is still unverified.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <array>
#include <cstring>
#include <map>

#include "roe_metal.h"

namespace roe {

MetalDeviceInfo ProbeMetalDevice() {
    MetalDeviceInfo info{};
    @autoreleasepool {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        if (device == nil) return info;
        info.available = true;
        const char* name = [[device name] UTF8String];
        info.name = name != nullptr ? name : "";
        info.unified_memory = [device hasUnifiedMemory];
        info.max_buffer_length =
            static_cast<std::uint64_t>([device maxBufferLength]);
    }
    return info;
}

namespace {

std::string ErrorText(NSError* error, const char* fallback) {
    if (error != nil) {
        const char* text = [[error localizedDescription] UTF8String];
        if (text != nullptr && text[0] != '\0') return text;
    }
    return fallback;
}

struct Uniforms {
    float mvp[16];
    float model[16];
    float base_color[4];
    float material[4];       // metallic, roughness, overlay, aces
    float light[4];          // direction xyz, intensity
    float camera_mode[4];    // camera xyz, PbrMode as float
    float texture_params[4]; // has_texture, unused x3
};

const char* kSceneShader = R"MSL(
#include <metal_stdlib>
using namespace metal;
struct VertexIn {
    packed_float3 position;
    packed_float3 color;
    packed_float2 uv;
};
struct Uniforms {
    float4x4 mvp;
    float4x4 model;
    float4 base_color;
    float4 material;
    float4 light;
    float4 camera_mode;
    float4 texture_params;
};
struct VertexOut {
    float4 position [[position]];
    float3 world_position;
    float3 color;
    float2 uv;
};
vertex VertexOut roe_scene_vertex(const device VertexIn* vertices [[buffer(0)]],
                                  constant Uniforms& u [[buffer(1)]],
                                  uint vertex_id [[vertex_id]]) {
    VertexIn in = vertices[vertex_id];
    VertexOut out;
    out.position = u.mvp * float4(float3(in.position), 1.0);
    out.world_position = (u.model * float4(float3(in.position), 1.0)).xyz;
    out.color = float3(in.color);
    out.uv = float2(in.uv);
    return out;
}
float3 aces(float3 x) {
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}
fragment float4 roe_scene_fragment(VertexOut in [[stage_in]],
                                   constant Uniforms& u [[buffer(0)]],
                                   texture2d<float> base_texture [[texture(0)]],
                                   sampler base_sampler [[sampler(0)]]) {
    float3 albedo = in.color * u.base_color.rgb;
    float alpha = u.base_color.a;
    if (u.texture_params.x > 0.5) {
        float4 sampled = base_texture.sample(base_sampler, in.uv);
        albedo *= sampled.rgb;
        alpha *= sampled.a;
    }
    if (u.material.z > 0.5 || u.camera_mode.w < 0.5) {
        return float4(albedo, alpha);  // overlay / PBR off: exact albedo
    }
    float metallic = u.material.x;
    float roughness = clamp(u.material.y, 0.04, 1.0);
    float3 n = normalize(cross(dfdx(in.world_position),
                               dfdy(in.world_position)));
    float3 v = normalize(u.camera_mode.xyz - in.world_position);
    if (dot(n, v) < 0.0) n = -n;
    float3 l = normalize(u.light.xyz);
    float3 f0 = mix(float3(0.04), albedo, metallic);
    float3 result = 0.2 * (albedo * (1.0 - metallic) + f0 * metallic);
    float ndl = dot(n, l);
    if (ndl > 0.0) {
        float3 h = normalize(v + l);
        float ndv = max(dot(n, v), 0.0);
        float ndh = max(dot(n, h), 0.0);
        float vdh = max(dot(v, h), 0.0);
        float3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vdh, 5.0);
        const float pi = 3.141592653589793;
        float3 specular;
        if (u.camera_mode.w < 1.5) {  // Cheap (Fast Test)
            float exponent = max(2.0 / (roughness * roughness) - 2.0, 0.0);
            float scale = 1.0 / (pi * (roughness * roughness + 0.02));
            specular = fresnel * pow(ndh, exponent) * scale;
        } else {  // Full GGX, same model as roe_pbr.h / triangle.frag
            float alpha_r = roughness * roughness;
            float alpha2 = alpha_r * alpha_r;
            float denom = ndh * ndh * (alpha2 - 1.0) + 1.0;
            float distribution = alpha2 / (pi * denom * denom);
            float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
            float geometry = (ndv / (ndv * (1.0 - k) + k)) *
                             (ndl / (ndl * (1.0 - k) + k));
            specular = distribution * geometry * fresnel /
                       (4.0 * ndv * ndl + 0.0001);
        }
        float3 kd = (1.0 - fresnel) * (1.0 - metallic);
        result += (kd * albedo / pi + specular) * u.light.w * ndl;
    }
    if (u.material.w > 0.5) result = aces(result);
    return float4(result, alpha);
}
// Composite pass, mirroring bloom_composite.frag order: contact
// shadow -> GTAO -> volumetric fog -> bloom (12 golden-angle taps)
// -> ACES.
struct CompositeUniforms {
    float4 bloom;    // intensity, threshold, radius px, enabled
    float4 tonemap;  // exposure, aces on/off, unused x2
    float4 contact;  // strength, length world, thickness, enabled
    float4 contact_light;  // direction to key light xyz, bias
    float4 gtao;  // radius world, intensity, bias, samples (0 = off)
    float4 fog_color;  // rgb, enabled
    float4 fog_params; // density, height falloff, base height, anisotropy
    float4 fog_range;  // intensity, start, max distance, max opacity
    float4 fog_light;  // direction to key light xyz, steps
    float4 fog_shadow; // strength, march length, taps, bias
    float4 camera;     // camera position xyz, unused
    float4x4 inverse_vp;
    float4x4 view_projection;  // Y-flipped, matching inverse_vp
};
float3 world_at(float2 sample_uv, float depth, float4x4 inverse_vp) {
    // Metal clip Y points up while texture UV (0, 0) is top-left.
    float4 clip = float4(sample_uv.x * 2.0 - 1.0,
                         1.0 - sample_uv.y * 2.0, depth, 1.0);
    float4 world = inverse_vp * clip;
    return world.xyz / max(abs(world.w), 1e-6);
}
// Contact shadow, same short screen-space march toward the key light
// as bloom_composite.frag, except the march direction and bias come
// from ContactShadowSettings (direction xy in image space, exactly
// like the CPU reference ApplyContactShadowsToImage) instead of the
// Vulkan shader's fixed (0.45, 0.89).
float3 apply_contact_shadow(float3 scene_color, float2 uv,
                            constant CompositeUniforms& u,
                            depth2d<float> depth_texture,
                            sampler depth_sampler, float2 texel) {
    if (u.contact.w < 0.5 || u.contact.x <= 0.0) return scene_color;
    float center_depth = depth_texture.sample(depth_sampler, uv);
    if (center_depth >= 0.9999) return scene_color;
    float3 world_pos = world_at(uv, center_depth, u.inverse_vp);
    float pixel_world = max(length(dfdx(world_pos)) +
                            length(dfdy(world_pos)), 1e-5);
    float2 light_xy = u.contact_light.xy;
    float xy_length = length(light_xy);
    if (xy_length <= 1e-4) return scene_color;
    float2 light_dir = light_xy / xy_length;
    float length_px = clamp(u.contact.y / pixel_world, 1.0, 64.0);
    const int steps = 8;
    float occluded = 0.0;
    for (int i = 1; i <= steps; ++i) {
        float t = float(i) / float(steps);
        float2 sample_uv = clamp(uv + light_dir * texel * length_px * t,
                                 float2(0.0), float2(1.0));
        float sample_depth = depth_texture.sample(depth_sampler, sample_uv);
        if (sample_depth >= 0.9999 || sample_depth >= center_depth) continue;
        float3 sample_world = world_at(sample_uv, sample_depth,
                                       u.inverse_vp);
        float dist = length(sample_world - world_pos);
        if (dist > u.contact.y || dist <= 1e-4) continue;
        float depth_delta = center_depth - sample_depth - u.contact_light.w;
        if (depth_delta <= 0.0) continue;
        float thickness = clamp(u.contact.z, 1e-4, 1.0);
        float weight = clamp(1.0 - depth_delta / thickness, 0.0, 1.0);
        occluded = max(occluded, (1.0 - t) * weight);
    }
    return scene_color *
           (1.0 - clamp(u.contact.x * occluded, 0.0, 1.0));
}
// GTAO, same depth-reconstructed screen-space occlusion as
// bloom_composite.frag: spiral taps within the world radius, horizon
// measured against the derivative normal (flipped toward the camera).
float3 apply_gtao(float3 scene_color, float2 uv,
                  constant CompositeUniforms& u,
                  depth2d<float> depth_texture,
                  sampler depth_sampler, float2 texel) {
    if (u.gtao.w < 1.0 || u.gtao.y <= 0.0) return scene_color;
    float center_depth = depth_texture.sample(depth_sampler, uv);
    if (center_depth >= 0.9999) return scene_color;
    float3 world_pos = world_at(uv, center_depth, u.inverse_vp);
    float3 world_dx = dfdx(world_pos);
    float3 world_dy = dfdy(world_pos);
    float pixel_world = max(length(world_dx) + length(world_dy), 1e-5);
    float3 normal_cross = cross(world_dx, world_dy);
    float normal_length = length(normal_cross);
    float3 normal = normal_length > 1e-8
                        ? normal_cross / normal_length
                        : float3(0.0, 1.0, 0.0);
    if (dot(normal, u.camera.xyz - world_pos) < 0.0) normal = -normal;
    int taps = int(clamp(u.gtao.w + 0.5, 1.0, 16.0));
    float radius_world = max(u.gtao.x, 1e-4);
    float radius_px = clamp(radius_world / pixel_world, 1.0, 64.0);
    float occlusion = 0.0;
    for (int i = 0; i < taps; ++i) {
        float angle = (float(i) + 0.5) / float(taps) * 6.2831853;
        float r = sqrt((float(i) + 0.5) / float(taps)) * radius_px;
        float2 sample_uv = clamp(
            uv + float2(cos(angle), sin(angle)) * texel * r,
            float2(0.0), float2(1.0));
        float sample_depth = depth_texture.sample(depth_sampler, sample_uv);
        if (sample_depth >= 0.9999) continue;
        float3 sample_world = world_at(sample_uv, sample_depth,
                                       u.inverse_vp);
        float3 to_sample = sample_world - world_pos;
        float dist = length(to_sample);
        if (dist <= 1e-4 || dist >= radius_world) continue;
        float ndl = dot(to_sample / dist, normal);
        float horizon = clamp(ndl - u.gtao.z, 0.0, 1.0);
        occlusion += horizon * (1.0 - dist / radius_world);
    }
    float visibility = clamp(
        1.0 - u.gtao.y * occlusion / float(taps), 0.0, 1.0);
    return scene_color * visibility;
}
// Shadow occlusion for one fog sample, same screen-space march as
// bloom_composite.frag fogShadowVisibility: probe from the sample
// toward the key light and test the scene depth (no shadow map yet;
// occluders outside the frame or hidden cannot block). Returns
// visibility in [1 - strength, 1]; strength 0 returns 1 exactly, so
// legacy unoccluded fog is unchanged. Extinction is never touched.
float fog_shadow_visibility(float3 pos, float3 light_dir,
                            constant CompositeUniforms& u,
                            depth2d<float> depth_texture,
                            sampler depth_sampler, int max_taps) {
    float strength = clamp(u.fog_shadow.x, 0.0, 1.0);
    float length_world = u.fog_shadow.y;
    if (strength <= 0.0 || length_world <= 0.0 || max_taps <= 0)
        return 1.0;
    int taps = clamp(min(int(u.fog_shadow.z + 0.5), max_taps), 1, 16);
    float bias = max(u.fog_shadow.w, 0.0);
    float occlusion = 0.0;
    for (int k = 1; k <= taps; ++k) {
        float s = length_world * float(k) / float(taps);
        float3 probe = pos + light_dir * s;
        float4 clip = u.view_projection * float4(probe, 1.0);
        if (clip.w <= 1e-6) continue;
        float3 ndc = clip.xyz / clip.w;
        if (ndc.x < -1.0 || ndc.x > 1.0 || ndc.y < -1.0 ||
            ndc.y > 1.0 || ndc.z < 0.0 || ndc.z > 1.0)
            continue;
        // view_projection is the Y-flipped matrix inverse_vp inverts,
        // so texture UV flips Y back (see world_at).
        float2 probe_uv = float2(ndc.x * 0.5 + 0.5,
                                 0.5 - ndc.y * 0.5);
        float scene_depth = depth_texture.sample(depth_sampler, probe_uv);
        if (scene_depth >= 0.9999) continue;
        if (ndc.z <= scene_depth) continue;
        float3 occluder = world_at(probe_uv, scene_depth, u.inverse_vp);
        float3 to_occluder = occluder - pos;
        float along = dot(to_occluder, light_dir);
        if (along <= bias || along > length_world) continue;
        float perp = length(to_occluder - light_dir * along);
        float thickness = max(0.08, s * 0.05) + bias;
        float hit = clamp(1.0 - perp / thickness, 0.0, 1.0);
        occlusion = max(occlusion, hit);
        if (occlusion >= 0.999) break;
    }
    return 1.0 - strength * occlusion;
}
// Volumetric fog, same raymarch as EvaluateVolumetricFog / the Vulkan
// composite: height-attenuated density, Henyey-Greenstein phase with
// the same soft cap, opacity capped by max_opacity, and each sample's
// inscatter reduced by fog_shadow_visibility. Returns
// scene * transmittance + inscatter.
float3 apply_fog(float3 scene_color, float2 uv,
                 constant CompositeUniforms& u,
                 depth2d<float> depth_texture,
                 sampler depth_sampler, int max_steps,
                 int max_shadow_taps) {
    if (u.fog_color.w < 0.5) return scene_color;
    float depth = depth_texture.sample(depth_sampler, uv);
    float4 clip = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    float4 world_h = u.inverse_vp * clip;
    if (abs(world_h.w) < 1e-6) return scene_color;
    float3 world = world_h.xyz / world_h.w;
    float3 ray = world - u.camera.xyz;
    float distance = length(ray);
    if (distance <= 1e-6) return scene_color;
    float3 dir = ray / distance;
    float3 light = normalize(u.fog_light.xyz);
    float cos_theta = clamp(dot(dir, light), -1.0, 1.0);
    float g = clamp(u.fog_params.w, -0.9, 0.9);
    float denom = 1.0 + g * g - 2.0 * g * cos_theta;
    float phase = (1.0 - g * g) /
                  max(denom * sqrt(max(denom, 1e-6)), 1e-6);
    float phase_capped = phase / (1.0 + 0.35 * phase);
    float far_distance = min(distance, u.fog_range.z);
    float near_distance = min(u.fog_range.y, far_distance);
    if (far_distance <= near_distance) return scene_color;
    int steps = int(clamp(min(u.fog_light.w, float(max_steps)),
                          4.0, 32.0));
    float step_length = (far_distance - near_distance) / float(steps);
    float transmittance = 1.0;
    float3 inscatter = float3(0.0);
    for (int i = 0; i < steps; ++i) {
        float t = near_distance + (float(i) + 0.5) * step_length;
        float3 pos = u.camera.xyz + dir * t;
        float above_base = max(pos.y - u.fog_params.z, 0.0);
        float density = u.fog_params.x *
                        exp(-u.fog_params.y * above_base);
        if (density <= 0.0) continue;
        float step_transmittance = exp(-density * step_length);
        float visibility = fog_shadow_visibility(
            pos, light, u, depth_texture, depth_sampler,
            max_shadow_taps);
        float scattered = (1.0 - step_transmittance) * transmittance *
                          visibility;
        inscatter += u.fog_color.rgb * scattered;
        transmittance *= step_transmittance;
        if (transmittance < 0.01) break;
    }
    float min_transmittance = 1.0 - u.fog_range.w;
    if (transmittance < min_transmittance) {
        float scale = (1.0 - min_transmittance) /
                      max(1.0 - transmittance, 1e-6);
        inscatter *= scale;
        transmittance = min_transmittance;
    }
    inscatter *= u.fog_range.x * phase_capped;
    return scene_color * transmittance + inscatter;
}
struct CompositeOut {
    float4 position [[position]];
    float2 uv;
};
vertex CompositeOut roe_composite_vertex(uint vertex_id [[vertex_id]]) {
    float2 xy = float2(float((vertex_id << 1) & 2), float(vertex_id & 2));
    CompositeOut out;
    out.position = float4(xy * 2.0 - 1.0, 0.0, 1.0);
    out.uv = float2(xy.x, 1.0 - xy.y);
    return out;
}
fragment float4 roe_composite_fragment(
        CompositeOut in [[stage_in]],
        constant CompositeUniforms& u [[buffer(0)]],
        texture2d<float> scene [[texture(0)]],
        depth2d<float> depth_texture [[texture(1)]],
        sampler scene_sampler [[sampler(0)]],
        sampler depth_sampler [[sampler(1)]]) {
    float2 texel = 1.0 / float2(float(scene.get_width()),
                                float(scene.get_height()));
    // Contact shadow, then GTAO, then fog; bloom below samples the
    // shadowed+occluded+fogged image, like Vulkan.
    float3 base = apply_fog(
        apply_gtao(
            apply_contact_shadow(scene.sample(scene_sampler, in.uv).rgb,
                                 in.uv, u, depth_texture, depth_sampler,
                                 texel),
            in.uv, u, depth_texture, depth_sampler, texel),
        in.uv, u, depth_texture, depth_sampler, 32, 16);
    if (u.bloom.w > 0.5 && u.bloom.x > 0.0) {
        float radius = max(u.bloom.z, 0.0);
        const int kTaps = 12;
        float3 glow = float3(0.0);
        float weight_sum = 0.0;
        for (int i = 0; i < kTaps; ++i) {
            float angle = float(i) * 2.39996323;  // golden angle spiral
            float r = sqrt((float(i) + 0.5) / float(kTaps)) * radius;
            float2 offset = float2(cos(angle), sin(angle)) * texel * r;
            float2 tap_uv = clamp(in.uv + offset, float2(0.0), float2(1.0));
            float3 sample_color = apply_fog(
                apply_gtao(
                    apply_contact_shadow(
                        scene.sample(scene_sampler, tap_uv).rgb, tap_uv, u,
                        depth_texture, depth_sampler, texel),
                    tap_uv, u, depth_texture, depth_sampler, texel),
                tap_uv, u, depth_texture, depth_sampler, 4, 2);
            float luminance = dot(sample_color,
                                  float3(0.2126, 0.7152, 0.0722));
            float contribution = max(luminance - u.bloom.y, 0.0) /
                                 max(luminance, 1e-4);
            float weight = 1.0 - 0.5 * (r / max(radius, 1e-5));
            glow += sample_color * contribution * weight;
            weight_sum += weight;
        }
        glow /= max(weight_sum, 1e-4);
        base += glow * u.bloom.x;
    }
    // ACES last, no clamp before it (would double-crush highlights).
    if (u.tonemap.y > 0.5) base = aces(base * u.tonemap.x);
    return float4(clamp(base, 0.0, 1.0), 1.0);
}
)MSL";

struct CompositeUniforms {
    float bloom[4];
    float tonemap[4];
    float contact[4];
    float contact_light[4];
    float gtao[4];
    float fog_color[4];
    float fog_params[4];
    float fog_range[4];
    float fog_light[4];
    float fog_shadow[4];
    float camera[4];
    float inverse_vp[16];
    float view_projection[16];
};
// bloom+tonemap+contact+contact_light+gtao+fog(5x4)+camera+inverse_vp
// +view_projection (for shadow-occlusion probes).
static_assert(sizeof(CompositeUniforms) == sizeof(float) * 76);

// Column-major 4x4 inverse (adjugate); false when singular.
bool InvertMatrix(const std::array<float, 16>& m,
                  std::array<float, 16>& out) {
    const float* a = m.data();
    float inv[16];
    inv[0] = a[5]*a[10]*a[15] - a[5]*a[11]*a[14] - a[9]*a[6]*a[15] +
             a[9]*a[7]*a[14] + a[13]*a[6]*a[11] - a[13]*a[7]*a[10];
    inv[4] = -a[4]*a[10]*a[15] + a[4]*a[11]*a[14] + a[8]*a[6]*a[15] -
             a[8]*a[7]*a[14] - a[12]*a[6]*a[11] + a[12]*a[7]*a[10];
    inv[8] = a[4]*a[9]*a[15] - a[4]*a[11]*a[13] - a[8]*a[5]*a[15] +
             a[8]*a[7]*a[13] + a[12]*a[5]*a[11] - a[12]*a[7]*a[9];
    inv[12] = -a[4]*a[9]*a[14] + a[4]*a[10]*a[13] + a[8]*a[5]*a[14] -
              a[8]*a[6]*a[13] - a[12]*a[5]*a[10] + a[12]*a[6]*a[9];
    inv[1] = -a[1]*a[10]*a[15] + a[1]*a[11]*a[14] + a[9]*a[2]*a[15] -
             a[9]*a[3]*a[14] - a[13]*a[2]*a[11] + a[13]*a[3]*a[10];
    inv[5] = a[0]*a[10]*a[15] - a[0]*a[11]*a[14] - a[8]*a[2]*a[15] +
             a[8]*a[3]*a[14] + a[12]*a[2]*a[11] - a[12]*a[3]*a[10];
    inv[9] = -a[0]*a[9]*a[15] + a[0]*a[11]*a[13] + a[8]*a[1]*a[15] -
             a[8]*a[3]*a[13] - a[12]*a[1]*a[11] + a[12]*a[3]*a[9];
    inv[13] = a[0]*a[9]*a[14] - a[0]*a[10]*a[13] - a[8]*a[1]*a[14] +
              a[8]*a[2]*a[13] + a[12]*a[1]*a[10] - a[12]*a[2]*a[9];
    inv[2] = a[1]*a[6]*a[15] - a[1]*a[7]*a[14] - a[5]*a[2]*a[15] +
             a[5]*a[3]*a[14] + a[13]*a[2]*a[7] - a[13]*a[3]*a[6];
    inv[6] = -a[0]*a[6]*a[15] + a[0]*a[7]*a[14] + a[4]*a[2]*a[15] -
             a[4]*a[3]*a[14] - a[12]*a[2]*a[7] + a[12]*a[3]*a[6];
    inv[10] = a[0]*a[5]*a[15] - a[0]*a[7]*a[13] - a[4]*a[1]*a[15] +
              a[4]*a[3]*a[13] + a[12]*a[1]*a[7] - a[12]*a[3]*a[5];
    inv[14] = -a[0]*a[5]*a[14] + a[0]*a[6]*a[13] + a[4]*a[1]*a[14] -
              a[4]*a[2]*a[13] - a[12]*a[1]*a[6] + a[12]*a[2]*a[5];
    inv[3] = -a[1]*a[6]*a[11] + a[1]*a[7]*a[10] + a[5]*a[2]*a[11] -
             a[5]*a[3]*a[10] - a[9]*a[2]*a[7] + a[9]*a[3]*a[6];
    inv[7] = a[0]*a[6]*a[11] - a[0]*a[7]*a[10] - a[4]*a[2]*a[11] +
             a[4]*a[3]*a[10] + a[8]*a[2]*a[7] - a[8]*a[3]*a[6];
    inv[11] = -a[0]*a[5]*a[11] + a[0]*a[7]*a[9] + a[4]*a[1]*a[11] -
              a[4]*a[3]*a[9] - a[8]*a[1]*a[7] + a[8]*a[3]*a[5];
    inv[15] = a[0]*a[5]*a[10] - a[0]*a[6]*a[9] - a[4]*a[1]*a[10] +
              a[4]*a[2]*a[9] + a[8]*a[1]*a[6] - a[8]*a[2]*a[5];
    const float det = a[0]*inv[0] + a[1]*inv[4] + a[2]*inv[8] + a[3]*inv[12];
    if (!(det > 1e-12f || det < -1e-12f)) return false;
    const float scale = 1.0f / det;
    for (int i = 0; i < 16; ++i) out[i] = inv[i] * scale;
    return true;
}

struct Context {
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLLibrary> library = nil;
    std::map<std::uint64_t, id<MTLRenderPipelineState>> pipelines;
    std::map<std::uint64_t, id<MTLRenderPipelineState>> composite_pipelines;
    id<MTLDepthStencilState> depth_on = nil;
    id<MTLDepthStencilState> depth_off = nil;
    id<MTLSamplerState> sampler = nil;
    id<MTLSamplerState> clamp_sampler = nil;  // composite color: clamp
    id<MTLSamplerState> nearest_clamp_sampler = nil;  // composite depth
    id<MTLTexture> white = nil;  // bound when a draw is untextured
    id<MTLTexture> depth_white = nil;  // depth stand-in when post is off
};

bool MakeContext(Context& ctx, std::string& error) {
    ctx.device = MTLCreateSystemDefaultDevice();
    if (ctx.device == nil) {
        error = "no Metal device on this machine";
        return false;
    }
    ctx.queue = [ctx.device newCommandQueue];
    if (ctx.queue == nil) {
        error = "could not create a Metal command queue";
        return false;
    }
    NSError* ns_error = nil;
    ctx.library = [ctx.device
        newLibraryWithSource:[NSString stringWithUTF8String:kSceneShader]
                     options:nil
                       error:&ns_error];
    if (ctx.library == nil) {
        error = ErrorText(ns_error, "Metal shader library failed");
        return false;
    }
    MTLDepthStencilDescriptor* on = [[MTLDepthStencilDescriptor alloc] init];
    on.depthCompareFunction = MTLCompareFunctionLess;
    on.depthWriteEnabled = YES;
    ctx.depth_on = [ctx.device newDepthStencilStateWithDescriptor:on];
    MTLDepthStencilDescriptor* off = [[MTLDepthStencilDescriptor alloc] init];
    off.depthCompareFunction = MTLCompareFunctionAlways;
    off.depthWriteEnabled = NO;
    ctx.depth_off = [ctx.device newDepthStencilStateWithDescriptor:off];
    if (ctx.depth_on == nil || ctx.depth_off == nil) {
        error = "could not create Metal depth states";
        return false;
    }
    // Same sampling as the Vulkan texture sampler: linear, repeat wrap.
    MTLSamplerDescriptor* sampler_desc = [[MTLSamplerDescriptor alloc] init];
    sampler_desc.minFilter = MTLSamplerMinMagFilterLinear;
    sampler_desc.magFilter = MTLSamplerMinMagFilterLinear;
    sampler_desc.sAddressMode = MTLSamplerAddressModeRepeat;
    sampler_desc.tAddressMode = MTLSamplerAddressModeRepeat;
    ctx.sampler = [ctx.device newSamplerStateWithDescriptor:sampler_desc];
    sampler_desc.sAddressMode = MTLSamplerAddressModeClampToEdge;
    sampler_desc.tAddressMode = MTLSamplerAddressModeClampToEdge;
    ctx.clamp_sampler =
        [ctx.device newSamplerStateWithDescriptor:sampler_desc];
    sampler_desc.minFilter = MTLSamplerMinMagFilterNearest;
    sampler_desc.magFilter = MTLSamplerMinMagFilterNearest;
    ctx.nearest_clamp_sampler =
        [ctx.device newSamplerStateWithDescriptor:sampler_desc];
    MTLTextureDescriptor* white_desc = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                     width:1 height:1 mipmapped:NO];
    white_desc.usage = MTLTextureUsageShaderRead;
    white_desc.storageMode = MTLStorageModeShared;
    ctx.white = [ctx.device newTextureWithDescriptor:white_desc];
    MTLTextureDescriptor* depth_desc = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:MTLPixelFormatDepth32Float
                                     width:1 height:1 mipmapped:NO];
    depth_desc.usage = MTLTextureUsageShaderRead;
    depth_desc.storageMode = MTLStorageModePrivate;
    ctx.depth_white = [ctx.device newTextureWithDescriptor:depth_desc];
    if (ctx.sampler == nil || ctx.clamp_sampler == nil ||
        ctx.nearest_clamp_sampler == nil || ctx.white == nil ||
        ctx.depth_white == nil) {
        error = "could not create Metal sampler";
        return false;
    }
    const std::uint8_t white_pixel[4] = {255, 255, 255, 255};
    [ctx.white replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                 mipmapLevel:0 withBytes:white_pixel bytesPerRow:4];
    return true;
}

id<MTLRenderPipelineState> PipelineFor(Context& ctx, MTLPixelFormat format,
                                       std::uint32_t samples, bool overlay,
                                       std::string& error) {
    const std::uint64_t key = (static_cast<std::uint64_t>(format) << 8) |
                              (samples << 1) | (overlay ? 1 : 0);
    auto found = ctx.pipelines.find(key);
    if (found != ctx.pipelines.end()) return found->second;
    id<MTLFunction> vertex =
        [ctx.library newFunctionWithName:@"roe_scene_vertex"];
    id<MTLFunction> fragment =
        [ctx.library newFunctionWithName:@"roe_scene_fragment"];
    if (vertex == nil || fragment == nil) {
        error = "Metal shader functions not found";
        return nil;
    }
    MTLRenderPipelineDescriptor* desc =
        [[MTLRenderPipelineDescriptor alloc] init];
    desc.vertexFunction = vertex;
    desc.fragmentFunction = fragment;
    desc.rasterSampleCount = samples;
    desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    auto* attachment = desc.colorAttachments[0];
    attachment.pixelFormat = format;
    if (overlay) {
        attachment.blendingEnabled = YES;
        attachment.rgbBlendOperation = MTLBlendOperationAdd;
        attachment.alphaBlendOperation = MTLBlendOperationAdd;
        attachment.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
        attachment.destinationRGBBlendFactor =
            MTLBlendFactorOneMinusSourceAlpha;
        attachment.sourceAlphaBlendFactor = MTLBlendFactorOne;
        attachment.destinationAlphaBlendFactor =
            MTLBlendFactorOneMinusSourceAlpha;
    }
    NSError* ns_error = nil;
    id<MTLRenderPipelineState> pipeline =
        [ctx.device newRenderPipelineStateWithDescriptor:desc error:&ns_error];
    if (pipeline == nil) {
        error = ErrorText(ns_error, "Metal pipeline creation failed");
        return nil;
    }
    ctx.pipelines[key] = pipeline;
    return pipeline;
}

id<MTLRenderPipelineState> CompositePipelineFor(Context& ctx,
                                                MTLPixelFormat format,
                                                std::string& error) {
    const std::uint64_t key = static_cast<std::uint64_t>(format);
    auto found = ctx.composite_pipelines.find(key);
    if (found != ctx.composite_pipelines.end()) return found->second;
    id<MTLFunction> vertex =
        [ctx.library newFunctionWithName:@"roe_composite_vertex"];
    id<MTLFunction> fragment =
        [ctx.library newFunctionWithName:@"roe_composite_fragment"];
    if (vertex == nil || fragment == nil) {
        error = "Metal composite shader functions not found";
        return nil;
    }
    MTLRenderPipelineDescriptor* desc =
        [[MTLRenderPipelineDescriptor alloc] init];
    desc.vertexFunction = vertex;
    desc.fragmentFunction = fragment;
    desc.rasterSampleCount = 1;
    desc.depthAttachmentPixelFormat = MTLPixelFormatInvalid;
    desc.colorAttachments[0].pixelFormat = format;
    NSError* ns_error = nil;
    id<MTLRenderPipelineState> pipeline =
        [ctx.device newRenderPipelineStateWithDescriptor:desc error:&ns_error];
    if (pipeline == nil) {
        error = ErrorText(ns_error, "Metal composite pipeline failed");
        return nil;
    }
    ctx.composite_pipelines[key] = pipeline;
    return pipeline;
}

std::array<float, 16> Multiply(const std::array<float, 16>& a,
                               const std::array<float, 16>& b) {
    std::array<float, 16> r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row)
            for (int k = 0; k < 4; ++k)
                r[c * 4 + row] += a[k * 4 + row] * b[c * 4 + k];
    return r;
}

bool EncodeScene(Context& ctx, id<MTLRenderCommandEncoder> encoder,
                 MTLPixelFormat format, std::uint32_t samples,
                 const MetalMeshDraw* draws, std::uint32_t draw_count,
                 const std::array<float, 16>& view_projection,
                 const std::array<float, 3>& camera_position,
                 const MetalQualitySettings& quality, std::string& error,
                 int phase = 0) {
    // phase: 0 = every draw, 1 = 3D only, 2 = 2D overlay only. The
    // bloom path renders 3D into an intermediate, composites, then
    // draws overlay on top untouched, like the Vulkan backend.
    // ROE camera matrices use the Vulkan clip convention (Y flipped for
    // Vulkan); Metal clip Y points up, so flip the Y row back.
    std::array<float, 16> vp = view_projection;
    vp[1] = -vp[1]; vp[5] = -vp[5]; vp[9] = -vp[9]; vp[13] = -vp[13];
    const PbrSettings light{};
    [encoder setCullMode:MTLCullModeNone];
    for (std::uint32_t i = 0; i < draw_count; ++i) {
        const MetalMeshDraw& draw = draws[i];
        if ((phase == 1 && draw.overlay2d) ||
            (phase == 2 && !draw.overlay2d)) {
            continue;
        }
        id<MTLRenderPipelineState> pipeline =
            PipelineFor(ctx, format, samples, draw.overlay2d, error);
        if (pipeline == nil) return false;
        id<MTLBuffer> vertices = [ctx.device
            newBufferWithBytes:draw.vertices
                        length:sizeof(MetalMeshVertex) * draw.vertex_count
                       options:MTLResourceStorageModeShared];
        if (vertices == nil) {
            error = "could not upload Metal vertices";
            return false;
        }
        Uniforms uniforms{};
        const auto mvp = Multiply(vp, draw.model);
        std::memcpy(uniforms.mvp, mvp.data(), sizeof(uniforms.mvp));
        std::memcpy(uniforms.model, draw.model.data(),
                    sizeof(uniforms.model));
        std::memcpy(uniforms.base_color, draw.base_color.data(),
                    sizeof(uniforms.base_color));
        uniforms.material[0] = draw.metallic;
        uniforms.material[1] = draw.roughness;
        uniforms.material[2] = draw.overlay2d ? 1.0f : 0.0f;
        uniforms.material[3] = quality.aces_tonemap ? 1.0f : 0.0f;
        uniforms.light[0] = light.light_direction[0];
        uniforms.light[1] = light.light_direction[1];
        uniforms.light[2] = light.light_direction[2];
        uniforms.light[3] = light.light_intensity;
        uniforms.camera_mode[0] = camera_position[0];
        uniforms.camera_mode[1] = camera_position[1];
        uniforms.camera_mode[2] = camera_position[2];
        uniforms.camera_mode[3] =
            static_cast<float>(static_cast<std::uint8_t>(quality.pbr_mode));
        uniforms.texture_params[0] = draw.texture_rgba != nullptr ? 1.0f : 0.0f;
        // Upload like the vertices (borrowed for this call). A cached
        // texture store is later work; correctness first.
        id<MTLTexture> texture = ctx.white;
        if (draw.texture_rgba != nullptr) {
            MTLTextureDescriptor* desc = [MTLTextureDescriptor
                texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                             width:draw.texture_width
                                            height:draw.texture_height
                                         mipmapped:NO];
            desc.usage = MTLTextureUsageShaderRead;
            desc.storageMode = MTLStorageModeShared;
            texture = [ctx.device newTextureWithDescriptor:desc];
            if (texture == nil) {
                error = "could not upload Metal texture";
                return false;
            }
            [texture replaceRegion:MTLRegionMake2D(0, 0, draw.texture_width,
                                                   draw.texture_height)
                       mipmapLevel:0
                         withBytes:draw.texture_rgba
                       bytesPerRow:static_cast<NSUInteger>(draw.texture_width) * 4];
        }
        [encoder setRenderPipelineState:pipeline];
        [encoder setDepthStencilState:draw.overlay2d ? ctx.depth_off
                                                     : ctx.depth_on];
        [encoder setVertexBuffer:vertices offset:0 atIndex:0];
        [encoder setVertexBytes:&uniforms length:sizeof(uniforms) atIndex:1];
        [encoder setFragmentBytes:&uniforms
                           length:sizeof(uniforms)
                          atIndex:0];
        [encoder setFragmentTexture:texture atIndex:0];
        [encoder setFragmentSamplerState:ctx.sampler atIndex:0];
        if (draw.index_count > 0) {
            id<MTLBuffer> indices = [ctx.device
                newBufferWithBytes:draw.indices
                            length:sizeof(std::uint32_t) * draw.index_count
                           options:MTLResourceStorageModeShared];
            if (indices == nil) {
                error = "could not upload Metal indices";
                return false;
            }
            [encoder drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                                indexCount:draw.index_count
                                 indexType:MTLIndexTypeUInt32
                               indexBuffer:indices
                         indexBufferOffset:0];
        } else {
            [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                        vertexStart:0
                        vertexCount:draw.vertex_count];
        }
    }
    return true;
}

id<MTLTexture> MakeTexture(id<MTLDevice> device, MTLPixelFormat format,
                           std::uint32_t width, std::uint32_t height,
                           std::uint32_t samples, MTLTextureUsage usage) {
    MTLTextureDescriptor* desc = [MTLTextureDescriptor
        texture2DDescriptorWithPixelFormat:format
                                     width:width
                                    height:height
                                 mipmapped:NO];
    desc.usage = usage;
    desc.storageMode = MTLStorageModePrivate;
    if (samples > 1) {
        desc.textureType = MTLTextureType2DMultisample;
        desc.sampleCount = samples;
    }
    return [device newTextureWithDescriptor:desc];
}

// Builds a render pass into `target`, with MSAA + depth when the tier
// asks for it. Returns false with a reason on allocation failure.
bool BeginPass(Context& ctx, id<MTLCommandBuffer> commands,
               id<MTLTexture> target, std::uint32_t width,
               std::uint32_t height, MetalColor clear,
               const MetalQualitySettings& quality,
               id<MTLRenderCommandEncoder>& encoder, std::uint32_t& samples,
               std::string& error, bool clear_color = true,
               bool with_depth = true,
               id<MTLTexture>* depth_out = nullptr) {
    samples = quality.sample_count;
    if (samples > 1 &&
        ![ctx.device supportsTextureSampleCount:samples]) {
        samples = 1;  // tier degrades, frame still renders honestly
    }
    MTLRenderPassDescriptor* pass =
        [MTLRenderPassDescriptor renderPassDescriptor];
    if (samples > 1) {
        id<MTLTexture> msaa = MakeTexture(ctx.device, target.pixelFormat,
                                          width, height, samples,
                                          MTLTextureUsageRenderTarget);
        if (msaa == nil) {
            error = "could not create Metal MSAA target";
            return false;
        }
        pass.colorAttachments[0].texture = msaa;
        pass.colorAttachments[0].resolveTexture = target;
        pass.colorAttachments[0].storeAction =
            MTLStoreActionMultisampleResolve;
    } else {
        pass.colorAttachments[0].texture = target;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    }
    pass.colorAttachments[0].loadAction =
        clear_color ? MTLLoadActionClear : MTLLoadActionLoad;
    pass.colorAttachments[0].clearColor =
        MTLClearColorMake(clear.r, clear.g, clear.b, clear.a);
    if (with_depth) {
        id<MTLTexture> depth = MakeTexture(
            ctx.device, MTLPixelFormatDepth32Float, width, height, samples,
            depth_out != nullptr
                ? (MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead)
                : MTLTextureUsageRenderTarget);
        if (depth == nil) {
            error = "could not create Metal depth target";
            return false;
        }
        if (depth_out != nullptr) *depth_out = depth;
        pass.depthAttachment.texture = depth;
        pass.depthAttachment.loadAction = MTLLoadActionClear;
        pass.depthAttachment.storeAction =
            depth_out != nullptr ? MTLStoreActionStore
                                 : MTLStoreActionDontCare;
        pass.depthAttachment.clearDepth = 1.0;
    }
    encoder = [commands renderCommandEncoderWithDescriptor:pass];
    if (encoder == nil) {
        error = "could not create Metal command encoder";
        return false;
    }
    return true;
}

// One frame into `target`. Post off: the original direct path, ACES
// per 3D draw, overlay exact. Contact/GTAO/fog/bloom on: 3D into an
// 8-bit intermediate (same storage limit as Vulkan today; half-float
// is future work) with ACES held back, composite contact shadow ->
// GTAO -> volumetric fog -> bloom -> ACES into the target (clear
// color fogged/tonemapped too, like Vulkan), then overlay draws
// after, untouched. Contact shadow, GTAO and fog share one stored
// depth target and one inverse view-projection, so MSAA is held at
// 1x while any of them is on (depth resolve is future work).
bool EncodeFrame(Context& ctx, id<MTLCommandBuffer> commands,
                 id<MTLTexture> target, MTLPixelFormat format,
                 std::uint32_t width, std::uint32_t height, MetalColor clear,
                 const MetalMeshDraw* draws, std::uint32_t draw_count,
                 const std::array<float, 16>& view_projection,
                 const std::array<float, 3>& camera_position,
                 const MetalQualitySettings& quality, std::string& error) {
    id<MTLRenderCommandEncoder> encoder = nil;
    std::uint32_t samples = 1;
    const bool fog_on = quality.volumetric_fog.enabled &&
                        quality.volumetric_fog.density > 0.0f &&
                        quality.volumetric_fog.intensity > 0.0f &&
                        quality.volumetric_fog.max_opacity > 0.0f;
    const bool bloom_on =
        quality.bloom.enabled && quality.bloom.intensity > 0.0f;
    const bool contact_on = quality.contact_shadow.enabled &&
                            quality.contact_shadow.strength > 0.0f &&
                            quality.contact_shadow.length > 0.0f;
    const bool gtao_on = quality.gtao.enabled &&
                         quality.gtao.intensity > 0.0f &&
                         quality.gtao.samples >= 1;
    const bool depth_on = fog_on || contact_on || gtao_on;
    std::array<float, 16> inverse_vp{};
    std::array<float, 16> flipped_vp{};
    if (depth_on) {
        // Inverse of the Y-flipped VP EncodeScene renders with. The
        // flipped VP itself goes to the composite too, so shadow
        // probes project with the exact matrix inverse_vp inverts.
        std::array<float, 16> vp = view_projection;
        vp[1] = -vp[1]; vp[5] = -vp[5]; vp[9] = -vp[9]; vp[13] = -vp[13];
        flipped_vp = vp;
        if (!InvertMatrix(vp, inverse_vp)) {
            error = "view-projection is not invertible for post depth";
            return false;
        }
    }
    if (!depth_on && !bloom_on) {
        if (!BeginPass(ctx, commands, target, width, height, clear, quality,
                       encoder, samples, error)) {
            return false;
        }
        const bool ok = EncodeScene(ctx, encoder, format, samples, draws,
                                    draw_count, view_projection,
                                    camera_position, quality, error);
        [encoder endEncoding];
        return ok;
    }
    id<MTLTexture> scene = MakeTexture(
        ctx.device, MTLPixelFormatRGBA8Unorm, width, height, 1,
        MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
    if (scene == nil) {
        error = "could not create Metal post scene target";
        return false;
    }
    MetalQualitySettings scene_quality = quality;
    scene_quality.aces_tonemap = false;  // ACES runs in the composite
    if (depth_on) scene_quality.sample_count = 1;  // stored depth, above
    id<MTLTexture> depth = nil;
    if (!BeginPass(ctx, commands, scene, width, height, clear, scene_quality,
                   encoder, samples, error, true, true,
                   depth_on ? &depth : nullptr)) {
        return false;
    }
    bool ok = EncodeScene(ctx, encoder, MTLPixelFormatRGBA8Unorm, samples,
                          draws, draw_count, view_projection, camera_position,
                          scene_quality, error, 1);
    [encoder endEncoding];
    if (!ok) return false;
    id<MTLRenderPipelineState> composite =
        CompositePipelineFor(ctx, format, error);
    if (composite == nil) return false;
    MetalQualitySettings flat = quality;
    flat.sample_count = 1;
    if (!BeginPass(ctx, commands, target, width, height, clear, flat,
                   encoder, samples, error, false, false)) {
        return false;
    }
    CompositeUniforms uniforms{};
    uniforms.bloom[0] = quality.bloom.intensity;
    uniforms.bloom[1] = quality.bloom.threshold;
    uniforms.bloom[2] = quality.bloom.radius;
    uniforms.bloom[3] = bloom_on ? 1.0f : 0.0f;
    uniforms.tonemap[0] = 1.0f;  // exposure, matching the Vulkan default
    uniforms.tonemap[1] = quality.aces_tonemap ? 1.0f : 0.0f;
    const ContactShadowSettings& contact = quality.contact_shadow;
    uniforms.contact[0] = contact.strength;
    uniforms.contact[1] = contact.length;
    uniforms.contact[2] = contact.thickness;
    uniforms.contact[3] = contact_on ? 1.0f : 0.0f;
    uniforms.contact_light[0] = contact.direction[0];
    uniforms.contact_light[1] = contact.direction[1];
    uniforms.contact_light[2] = contact.direction[2];
    uniforms.contact_light[3] = contact.bias;
    const GtaoSettings& gtao = quality.gtao;
    uniforms.gtao[0] = gtao.radius;
    uniforms.gtao[1] = gtao.intensity;
    uniforms.gtao[2] = gtao.bias;
    uniforms.gtao[3] = gtao_on ? static_cast<float>(gtao.samples) : 0.0f;
    const VolumetricFogSettings& fog = quality.volumetric_fog;
    uniforms.fog_color[0] = fog.color[0];
    uniforms.fog_color[1] = fog.color[1];
    uniforms.fog_color[2] = fog.color[2];
    uniforms.fog_color[3] = fog_on ? 1.0f : 0.0f;
    uniforms.fog_params[0] = fog.density;
    uniforms.fog_params[1] = fog.height_falloff;
    uniforms.fog_params[2] = fog.base_height;
    uniforms.fog_params[3] = fog.anisotropy;
    uniforms.fog_range[0] = fog.intensity;
    uniforms.fog_range[1] = fog.start_distance;
    uniforms.fog_range[2] = fog.max_distance;
    uniforms.fog_range[3] = fog.max_opacity;
    uniforms.fog_light[0] = fog.light_direction[0];
    uniforms.fog_light[1] = fog.light_direction[1];
    uniforms.fog_light[2] = fog.light_direction[2];
    uniforms.fog_light[3] = static_cast<float>(fog.steps);
    // Shadow occlusion rides on fog: off with fog (Fast Test forces
    // fog off, so shafts and their shadows stay off together).
    uniforms.fog_shadow[0] = fog_on ? fog.shadow_strength : 0.0f;
    uniforms.fog_shadow[1] = fog.shadow_length;
    uniforms.fog_shadow[2] = static_cast<float>(fog.shadow_steps);
    uniforms.fog_shadow[3] = fog.shadow_bias;
    uniforms.camera[0] = camera_position[0];
    uniforms.camera[1] = camera_position[1];
    uniforms.camera[2] = camera_position[2];
    std::memcpy(uniforms.inverse_vp, inverse_vp.data(),
                sizeof(uniforms.inverse_vp));
    std::memcpy(uniforms.view_projection, flipped_vp.data(),
                sizeof(uniforms.view_projection));
    [encoder setRenderPipelineState:composite];
    [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
    [encoder setFragmentTexture:scene atIndex:0];
    // Depth is always bound (white stand-in when contact/GTAO/fog are
    // off, never read then).
    [encoder setFragmentTexture:depth_on ? depth : ctx.depth_white
                        atIndex:1];
    [encoder setFragmentSamplerState:ctx.clamp_sampler atIndex:0];
    [encoder setFragmentSamplerState:ctx.nearest_clamp_sampler atIndex:1];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle
                vertexStart:0
                vertexCount:3];
    [encoder endEncoding];
    bool has_overlay = false;
    for (std::uint32_t i = 0; i < draw_count; ++i)
        has_overlay = has_overlay || draws[i].overlay2d;
    if (!has_overlay) return true;
    if (!BeginPass(ctx, commands, target, width, height, clear, flat,
                   encoder, samples, error, false, true)) {
        return false;
    }
    ok = EncodeScene(ctx, encoder, format, 1, draws, draw_count,
                     view_projection, camera_position, quality, error, 2);
    [encoder endEncoding];
    return ok;
}

} // namespace

MetalFrame RenderMetalFirstFrame(std::uint32_t width, std::uint32_t height,
                                 MetalColor clear, MetalColor triangle) {
    MetalMeshVertex vertices[3] = {
        {-0.5f, -0.5f, 0.0f, triangle.r, triangle.g, triangle.b},
        {0.5f, -0.5f, 0.0f, triangle.r, triangle.g, triangle.b},
        {0.0f, 0.5f, 0.0f, triangle.r, triangle.g, triangle.b},
    };
    MetalMeshDraw draw{};
    draw.vertices = vertices;
    draw.vertex_count = 3;
    draw.base_color = {1.0f, 1.0f, 1.0f, triangle.a};
    draw.overlay2d = true;  // exact color, no shading: the first frame
    std::array<float, 16> identity{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    // Vulkan-convention identity flips Y in EncodeScene; pre-flip so the
    // triangle keeps its authored orientation.
    identity[5] = -1.0f;
    if (!IsValidMetalFrameRequest(width, height, clear, triangle)) {
        MetalFrame frame{};
        frame.width = width;
        frame.height = height;
        frame.error = "invalid Metal frame request";
        return frame;
    }
    return RenderMetalScene(width, height, clear, &draw, 1, identity,
                            {0.0f, 0.0f, 5.0f}, RuntimeProfile::FastTest);
}

MetalFrame RenderMetalScene(std::uint32_t width, std::uint32_t height,
                            MetalColor clear, const MetalMeshDraw* draws,
                            std::uint32_t draw_count,
                            const std::array<float, 16>& view_projection,
                            const std::array<float, 3>& camera_position,
                            RuntimeProfile profile) {
    return RenderMetalScene(width, height, clear, draws, draw_count,
                            view_projection, camera_position,
                            ResolveMetalQuality(profile));
}

MetalFrame RenderMetalScene(std::uint32_t width, std::uint32_t height,
                            MetalColor clear, const MetalMeshDraw* draws,
                            std::uint32_t draw_count,
                            const std::array<float, 16>& view_projection,
                            const std::array<float, 3>& camera_position,
                            const MetalQualitySettings& quality) {
    MetalFrame frame{};
    frame.width = width;
    frame.height = height;
    if (!IsValidMetalSceneRequest(width, height, clear, draws, draw_count,
                                  view_projection, camera_position,
                                  quality)) {
        frame.error = "invalid Metal scene request";
        return frame;
    }
    @autoreleasepool {
        Context ctx;
        if (!MakeContext(ctx, frame.error)) return frame;
        id<MTLTexture> target = MakeTexture(
            ctx.device, MTLPixelFormatRGBA8Unorm, width, height, 1,
            MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
        MTLTextureDescriptor* staging_desc = [MTLTextureDescriptor
            texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                         width:width
                                        height:height
                                     mipmapped:NO];
        staging_desc.usage = MTLTextureUsageShaderRead;
        staging_desc.storageMode = MTLStorageModeShared;
        id<MTLTexture> staging =
            [ctx.device newTextureWithDescriptor:staging_desc];
        if (target == nil || staging == nil) {
            frame.error = "could not create Metal frame textures";
            return frame;
        }
        id<MTLCommandBuffer> commands = [ctx.queue commandBuffer];
        if (commands == nil) {
            frame.error = "could not create Metal command buffer";
            return frame;
        }
        if (!EncodeFrame(ctx, commands, target, MTLPixelFormatRGBA8Unorm,
                         width, height, clear, draws, draw_count,
                         view_projection, camera_position, quality,
                         frame.error)) {
            return frame;
        }
        id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
        if (blit == nil) {
            frame.error = "could not create Metal blit encoder";
            return frame;
        }
        [blit copyFromTexture:target
                  sourceSlice:0
                  sourceLevel:0
                 sourceOrigin:MTLOriginMake(0, 0, 0)
                   sourceSize:MTLSizeMake(width, height, 1)
                    toTexture:staging
             destinationSlice:0
             destinationLevel:0
            destinationOrigin:MTLOriginMake(0, 0, 0)];
        [blit endEncoding];
        [commands commit];
        [commands waitUntilCompleted];
        if ([commands status] != MTLCommandBufferStatusCompleted) {
            frame.error =
                ErrorText([commands error], "Metal command buffer failed");
            return frame;
        }
        frame.rgba.resize(static_cast<std::size_t>(width) * height * 4);
        [staging getBytes:frame.rgba.data()
              bytesPerRow:static_cast<NSUInteger>(width) * 4
               fromRegion:MTLRegionMake2D(0, 0, width, height)
              mipmapLevel:0];
        frame.rendered = true;
        frame.draw_count = draw_count;
        return frame;
    }
}

struct MetalPresenter::Impl {
    Context ctx;
    CAMetalLayer* layer = nil;  // borrowed from the caller
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

MetalPresenter::MetalPresenter() : impl_(new Impl{}) {}
MetalPresenter::~MetalPresenter() { delete impl_; }

bool MetalPresenter::Attach(void* ca_metal_layer, std::uint32_t width,
                            std::uint32_t height, std::string* error) {
    auto fail = [error](const char* reason) {
        if (error) *error = reason;
        return false;
    };
    if (ca_metal_layer == nullptr || width == 0 || height == 0 ||
        width > 4096 || height > 4096) {
        return fail("invalid Metal layer or size");
    }
    @autoreleasepool {
        id layer = (__bridge id)ca_metal_layer;
        if (![layer isKindOfClass:[CAMetalLayer class]]) {
            return fail("handle is not a CAMetalLayer");
        }
        std::string reason;
        if (impl_->ctx.device == nil && !MakeContext(impl_->ctx, reason)) {
            if (error) *error = reason;
            return false;
        }
        CAMetalLayer* metal_layer = (CAMetalLayer*)layer;
        metal_layer.device = impl_->ctx.device;
        metal_layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        // NO: bloom composite/overlay passes load the drawable.
        metal_layer.framebufferOnly = NO;
        metal_layer.drawableSize = CGSizeMake(width, height);
        impl_->layer = metal_layer;
        impl_->width = width;
        impl_->height = height;
        return true;
    }
}

void MetalPresenter::Detach() noexcept {
    impl_->layer = nil;
    impl_->width = 0;
    impl_->height = 0;
}

bool MetalPresenter::IsAttached() const noexcept {
    return impl_->layer != nil;
}

void MetalPresenter::Resize(std::uint32_t width,
                            std::uint32_t height) noexcept {
    impl_->width = width;
    impl_->height = height;
    if (impl_->layer != nil && width > 0 && height > 0) {
        impl_->layer.drawableSize = CGSizeMake(width, height);
    }
}

std::uint32_t MetalPresenter::Width() const noexcept { return impl_->width; }
std::uint32_t MetalPresenter::Height() const noexcept { return impl_->height; }

bool MetalPresenter::PresentScene(MetalColor clear,
                                  const MetalMeshDraw* draws,
                                  std::uint32_t draw_count,
                                  const std::array<float, 16>& view_projection,
                                  const std::array<float, 3>& camera_position,
                                  RuntimeProfile profile,
                                  std::string* error) {
    auto fail = [error](const std::string& reason) {
        if (error) *error = reason;
        return false;
    };
    if (!IsAttached()) return fail("Metal presenter is not attached");
    if (impl_->width == 0 || impl_->height == 0) {
        return fail("Metal presentation paused (zero size)");
    }
    const MetalQualitySettings quality = ResolveMetalQuality(profile);
    if (!IsValidMetalSceneRequest(impl_->width, impl_->height, clear, draws,
                                  draw_count, view_projection,
                                  camera_position, quality)) {
        return fail("invalid Metal scene request");
    }
    @autoreleasepool {
        id<CAMetalDrawable> drawable = [impl_->layer nextDrawable];
        if (drawable == nil) {
            return fail("no Metal drawable available this frame");
        }
        id<MTLCommandBuffer> commands = [impl_->ctx.queue commandBuffer];
        std::string reason;
        if (commands == nil) {
            return fail("could not create Metal command buffer");
        }
        if (!EncodeFrame(impl_->ctx, commands, drawable.texture,
                         MTLPixelFormatBGRA8Unorm, impl_->width,
                         impl_->height, clear, draws, draw_count,
                         view_projection, camera_position, quality, reason)) {
            return fail(reason);
        }
        [commands presentDrawable:drawable];
        [commands commit];
        return true;
    }
}

} // namespace roe
