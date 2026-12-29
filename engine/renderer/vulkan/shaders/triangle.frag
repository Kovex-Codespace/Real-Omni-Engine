#version 450
layout(location = 0) in vec3 color;
layout(location = 1) in vec2 uv;
layout(location = 2) in vec3 worldPosition;
layout(location = 3) in float viewDistance;
layout(set = 0, binding = 0) uniform sampler2D baseColorTexture;

layout(push_constant) uniform DrawConstants {
    mat4 mvp;
    vec4 baseColor;
    float fogScale;
} drawData;

layout(set = 1, binding = 0) uniform PostProcessUniforms {
    mat4 invViewProjection;
    vec4 fogColorDensity;
    vec4 fogParams;
} post;

layout(location = 0) out vec4 outColor;

void main() {
    vec4 texel = texture(baseColorTexture, uv);
    vec3 shaded = color * drawData.baseColor.rgb * texel.rgb;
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
    outColor = vec4(shaded, drawData.baseColor.a * texel.a);
}
