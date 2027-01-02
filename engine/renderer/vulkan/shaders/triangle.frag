#version 450
layout(location = 0) in vec3 color;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 worldPosition;
layout(location = 3) in float viewDistance;
layout(set = 0, binding = 0) uniform sampler2D baseColorTexture;

layout(push_constant) uniform DrawConstants {
    mat4 mvp;
    vec4 baseColor;
    vec4 tonemapParams; // x: exposure, y: mode (0 = off, 1 = ACES)
    float fogScale;
    // PBR (v0.8): 7 floats fill the push block to the 128B guaranteed
    // limit exactly. pbrMode: 0 = off (flat albedo), 1 = cheap, 2 = GGX.
    float pbrMetallic;
    float pbrRoughness;
    float pbrMode;
    float pbrLightIntensity;
    float pbrLightDirX; // direction TO the light, world space, normalized
    float pbrLightDirY;
    float pbrLightDirZ;
} drawData;

layout(set = 1, binding = 0) uniform PostProcessUniforms {
    mat4 invViewProjection;
    vec4 fogColorDensity;
    vec4 fogParams;
} post;

layout(location = 0) out vec4 outColor;
// Material albedo for the Omni-GI composite (second attachment of
// the scene render pass; discarded in passes without it). Alpha 1
// marks a drawn surface; cleared sky keeps alpha 0 so the
// composite knows to fall back to its albedo estimate.
layout(location = 1) out vec4 outAlbedo;

// ACES filmic approximation (Narkowicz fit). Must match the CPU reference
// in engine/renderer/include/roe_tonemap.h, which the tests pin down.
vec3 acesFilm(vec3 x) {
    x = max(x, vec3(0.0));
    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14),
                 0.0, 1.0);
}

vec3 unproject(vec3 ndc) {
    vec4 world = post.invViewProjection * vec4(ndc, 1.0);
    return world.xyz / world.w;
}

// Direction from the surface to the camera. The push block has no room for
// a camera position, so recover it from the inverse view-projection: the
// near->far rays through opposite frustum corners intersect at the camera
// (perspective) or are parallel (orthographic, constant view direction).
vec3 viewDirection(vec3 surface) {
    vec3 a = unproject(vec3(-1.0, -1.0, 0.0));
    vec3 b = unproject(vec3(-1.0, -1.0, 1.0));
    vec3 c = unproject(vec3(1.0, 1.0, 0.0));
    vec3 d = unproject(vec3(1.0, 1.0, 1.0));
    vec3 r1 = b - a;
    vec3 r2 = d - c;
    float a11 = dot(r1, r1);
    float a12 = dot(r1, r2);
    float a22 = dot(r2, r2);
    float det = a11 * a22 - a12 * a12;
    if (abs(det) < 1e-6 * max(a11 * a22, 1e-12)) {
        return normalize(a - b); // orthographic: toward the camera
    }
    vec3 w = a - c;
    float b1 = dot(r1, w);
    float b2 = dot(r2, w);
    float t = (a12 * b2 - a22 * b1) / det;
    vec3 camera = a + r1 * t;
    vec3 to_camera = camera - surface;
    float len = length(to_camera);
    return len > 1e-6 ? to_camera / len : normalize(a - b);
}

// Metallic/roughness PBR. Must match the CPU reference in
// engine/renderer/include/roe_pbr.h, which the tests pin down. The normal
// is the world-space face normal from screen-space derivatives: the vertex
// format has no normals yet, so shading is flat per face (smooth imported
// normals are future work). Double-sided: the normal flips toward the
// camera because the pipeline does not cull.
vec3 shadePbr(vec3 albedo) {
    vec3 v = viewDirection(worldPosition);
    vec3 n = normalize(cross(dFdx(worldPosition), dFdy(worldPosition)));
    if (dot(n, v) < 0.0) n = -n;
    vec3 l = normalize(vec3(drawData.pbrLightDirX, drawData.pbrLightDirY,
                            drawData.pbrLightDirZ));
    float metallic = clamp(drawData.pbrMetallic, 0.0, 1.0);
    float roughness = clamp(drawData.pbrRoughness, 0.04, 1.0);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    // Constant ambient, split dielectric/metal like the CPU reference.
    vec3 result = 0.2 * (albedo * (1.0 - metallic) + f0 * metallic);
    float n_dot_l = dot(n, l);
    if (n_dot_l <= 0.0) return result;
    vec3 h = normalize(v + l);
    float n_dot_v = max(dot(n, v), 0.0);
    float n_dot_h = max(dot(n, h), 0.0);
    float v_dot_h = max(dot(v, h), 0.0);
    vec3 fresnel = f0 + (1.0 - f0) * pow(1.0 - v_dot_h, 5.0);
    const float pi = 3.14159265358979323846;
    vec3 specular;
    if (drawData.pbrMode < 1.5) {
        // Cheap (Fast Test): Blinn-Phong lobe, roughness-scaled peak.
        float exponent = max(2.0 / (roughness * roughness) - 2.0, 0.0);
        float lobe = pow(n_dot_h, exponent);
        float scale = 1.0 / (pi * (roughness * roughness + 0.02));
        specular = fresnel * lobe * scale;
    } else {
        // GGX distribution + Schlick-GGX geometry.
        float alpha = roughness * roughness;
        float alpha2 = alpha * alpha;
        float denom = n_dot_h * n_dot_h * (alpha2 - 1.0) + 1.0;
        float distribution = alpha2 / (pi * denom * denom);
        float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
        float geometry = (n_dot_v / (n_dot_v * (1.0 - k) + k)) *
                         (n_dot_l / (n_dot_l * (1.0 - k) + k));
        specular = distribution * geometry * fresnel /
                   (4.0 * n_dot_v * n_dot_l + 0.0001);
    }
    vec3 kd = (1.0 - fresnel) * (1.0 - metallic);
    vec3 diffuse = kd * albedo / pi;
    result += (diffuse + specular) * drawData.pbrLightIntensity * n_dot_l;
    return result;
}

void main() {
    vec4 texel = texture(baseColorTexture, uv);
    vec3 albedo = color * drawData.baseColor.rgb * texel.rgb;
    // PBR shading first; fog and ACES keep their order after it
    // (shading -> fog -> bloom -> ACES). Mode 0 is the exact flat albedo
    // passthrough; the backend forces it for 2D overlay draws.
    vec3 shaded = drawData.pbrMode > 0.5 ? shadePbr(albedo) : albedo;
    float density = post.fogColorDensity.a * drawData.fogScale;
    if (density > 0.0) {
        // Height fog: density drops exponentially above fogParams.y.
        float above_base = max(worldPosition.y - post.fogParams.y, 0.0);
        float density_at_height = density * exp(-post.fogParams.x * above_base);
        float distance = max(viewDistance - post.fogParams.z, 0.0);
        float fog = 1.0 - exp(-density_at_height * distance);
        fog = clamp(fog, 0.0, post.fogParams.w);
        shaded = mix(shaded, post.fogColorDensity.rgb, fog);
    }
    // Final output stage when bloom is off: ACES after fog. When bloom is on
    // the backend sends mode 0 here and ACES runs in the composite pass, so
    // the order stays fog -> bloom -> ACES with no double crush. Mode 0
    // (Fast Test / 2D overlay draws) is an exact passthrough.
    if (drawData.tonemapParams.y > 0.5) {
        shaded = acesFilm(shaded * drawData.tonemapParams.x);
    }
    outColor = vec4(shaded, drawData.baseColor.a * texel.a);
    outAlbedo = vec4(clamp(albedo, vec3(0.0), vec3(1.0)), 1.0);
}
