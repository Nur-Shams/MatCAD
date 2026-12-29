#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
} frame;

layout(location = 0) out vec2 out_world_xz;

const vec2 kCorners[6] = vec2[6](
    vec2(-400.0, -400.0),
    vec2( 400.0, -400.0),
    vec2( 400.0,  400.0),
    vec2(-400.0, -400.0),
    vec2( 400.0,  400.0),
    vec2(-400.0,  400.0)
);

void main() {
    vec2 xz = kCorners[gl_VertexIndex];
    out_world_xz = xz;
    gl_Position = frame.view_proj * vec4(xz.x, 0.0, xz.y, 1.0);
}
