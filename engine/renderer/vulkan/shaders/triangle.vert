#version 450
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec2 inUv;
layout(location = 0) out vec3 color;
layout(location = 1) out vec2 uv;
layout(location = 2) out vec3 worldPosition;
layout(location = 3) out float viewDistance;

layout(push_constant) uniform DrawConstants {
    mat4 mvp;
    vec4 baseColor;
    vec4 tonemapParams; // x: exposure, y: mode (0 = off, 1 = ACES)
    float fogScale;
    // PBR fields (see triangle.frag); declared here so both stages share
    // one push-constant layout, unused in the vertex stage.
    float pbrMetallic;
    float pbrRoughness;
    float pbrMode;
    float pbrLightIntensity;
    float pbrLightDirX;
    float pbrLightDirY;
    float pbrLightDirZ;
} drawData;

layout(set = 1, binding = 0) uniform PostProcessUniforms {
    mat4 invViewProjection;
    vec4 fogColorDensity;
    vec4 fogParams;
} post;

void main() {
    vec4 clip = drawData.mvp * vec4(inPosition, 1.0);
    gl_Position = clip;
    color = inColor;
    uv = inUv;
    vec4 world = post.invViewProjection * clip;
    worldPosition = world.xyz / max(abs(world.w), 1e-6);
    viewDistance = clip.w;
}
