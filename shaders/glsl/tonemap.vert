#version 450

layout(location = 0) out vec2 out_uv;

const vec2 kPositions[3] = vec2[3](
    vec2(-1.0, -3.0),
    vec2(-1.0,  1.0),
    vec2( 3.0,  1.0)
);

void main() {
    vec2 p = kPositions[gl_VertexIndex];
    gl_Position = vec4(p, 0.0, 1.0);
    out_uv = vec2(p.x * 0.5 + 0.5, p.y * 0.5 + 0.5);
}
