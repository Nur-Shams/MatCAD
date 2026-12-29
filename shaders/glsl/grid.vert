#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
    vec4 grid_params_0; // minor, major, macro, finite_extent
    vec4 grid_params_1; // infinite_flag, fade_dist, opacity, show_axes
} frame;

layout(location = 0) out vec2 out_world_xz;

const vec2 kUnitCorners[6] = vec2[6](
    vec2(-1.0, -1.0),
    vec2( 1.0, -1.0),
    vec2( 1.0,  1.0),
    vec2(-1.0, -1.0),
    vec2( 1.0,  1.0),
    vec2(-1.0,  1.0)
);

void main() {
    float extent = (frame.grid_params_1.x > 0.5) ? 400.0 : max(frame.grid_params_0.w, 1.0);
    vec2 xz = kUnitCorners[gl_VertexIndex] * extent;
    out_world_xz = xz;
    gl_Position = frame.view_proj * vec4(xz.x, 0.0, xz.y, 1.0);
}
