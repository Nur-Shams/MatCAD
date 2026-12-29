#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
} frame;

layout(location = 0) in vec2 in_world_xz;
layout(location = 0) out vec4 out_color;

float grid_line(vec2 coord, float spacing) {
    vec2 scaled = coord / spacing;
    vec2 deriv = fwidth(scaled);
    vec2 grid = abs(fract(scaled - 0.5) - 0.5) / max(deriv, vec2(1e-4));
    float line = min(grid.x, grid.y);
    return 1.0 - min(line, 1.0);
}

void main() {
    float minor = grid_line(in_world_xz, 0.25) * 0.20;
    float major = grid_line(in_world_xz, 1.0) * 0.42;
    float macro_line = grid_line(in_world_xz, 10.0) * 0.58;
    float alpha_grid = max(max(minor, major), macro_line);

    float dist = length(in_world_xz - frame.camera_pos_exposure.xz);
    float fade = clamp(1.0 - dist / 140.0, 0.0, 1.0);
    float fade_smooth = fade * fade;

    vec3 color = vec3(0.34, 0.37, 0.42);
    float x_axis = 1.0 - min(abs(in_world_xz.y) / max(fwidth(in_world_xz.y) * 1.35, 1e-4), 1.0);
    float z_axis = 1.0 - min(abs(in_world_xz.x) / max(fwidth(in_world_xz.x) * 1.35, 1e-4), 1.0);

    color = mix(color, vec3(0.88, 0.24, 0.22), x_axis);
    color = mix(color, vec3(0.22, 0.50, 0.90), z_axis);

    float final_alpha = max(alpha_grid, max(x_axis, z_axis) * 0.90) * fade_smooth;
    if (final_alpha < 0.01) discard;
    out_color = vec4(color, final_alpha);
}
