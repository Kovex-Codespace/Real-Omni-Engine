#version 450
layout(location = 0) out vec2 uv;

void main() {
    // Single full-screen triangle generated from the vertex index.
    vec2 pos = vec2(float((gl_VertexIndex << 1) & 2),
                    float(gl_VertexIndex & 2)) * 2.0 - 1.0;
    gl_Position = vec4(pos, 0.0, 1.0);
    uv = pos * 0.5 + 0.5;
}
