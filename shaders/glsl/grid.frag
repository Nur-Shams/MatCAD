#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
    vec4 grid_params_0; // minor, major, macro, finite_extent
    vec4 grid_params_1; // infinite_flag, fade_dist, opacity, show_axes
} frame;

layout(location = 0) in vec2 in_world_xz;
layout(location = 0) out vec4 out_color;

float grid_line(vec2 coord, float spacing) {
    float s = max(spacing, 1e-4);
    vec2 scaled = coord / s;
    vec2 deriv = fwidth(scaled);
    vec2 grid = abs(fract(scaled - 0.5) - 0.5) / max(deriv, vec2(1e-4));
    float line = min(grid.x, grid.y);
    return 1.0 - min(line, 1.0);
}

void main() {
    float minor_sp = frame.grid_params_0.x;
    float major_sp = frame.grid_params_0.y;
    float macro_sp = frame.grid_params_0.z;
    float extent = max(frame.grid_params_0.w, 1.0);
    bool is_infinite = frame.grid_params_1.x > 0.5;
    float fade_dist = max(frame.grid_params_1.y, 5.0);
    float opacity = clamp(frame.grid_params_1.z, 0.05, 1.0);
    bool show_axes = frame.grid_params_1.w > 0.5;

    float minor = grid_line(in_world_xz, minor_sp) * 0.22;
    float major = grid_line(in_world_xz, major_sp) * 0.46;
    float macro_l = grid_line(in_world_xz, macro_sp) * 0.62;
    float alpha_grid = max(max(minor, major), macro_l);

    float fade_smooth = 1.0;
    if (is_infinite) {
        float dist = length(in_world_xz - frame.camera_pos_exposure.xz);
        float fade = clamp(1.0 - dist / fade_dist, 0.0, 1.0);
        fade_smooth = fade * fade;
    } else {
        // Crisp outer boundary frame for finite Maya/Modo grid
        vec2 edge_d = abs(abs(in_world_xz) - vec2(extent));
        vec2 fw = max(fwidth(in_world_xz), vec2(1e-4));
        float bx = 1.0 - min(edge_d.x / (fw.x * 1.4), 1.0);
        float bz = 1.0 - min(edge_d.y / (fw.y * 1.4), 1.0);
        alpha_grid = max(alpha_grid, max(bx, bz) * 0.72);
    }

    vec3 color = vec3(0.36, 0.40, 0.46);
    float axis_alpha = 0.0;
    if (show_axes) {
        float x_axis = 1.0 - min(abs(in_world_xz.y) / max(fwidth(in_world_xz.y) * 1.35, 1e-4), 1.0);
        float z_axis = 1.0 - min(abs(in_world_xz.x) / max(fwidth(in_world_xz.x) * 1.35, 1e-4), 1.0);
        color = mix(color, vec3(0.88, 0.24, 0.22), x_axis);
        color = mix(color, vec3(0.22, 0.50, 0.90), z_axis);
        axis_alpha = max(x_axis, z_axis) * 0.92;
    }

    float final_alpha = max(alpha_grid, axis_alpha) * fade_smooth * opacity;
    if (final_alpha < 0.01) discard;
    out_color = vec4(color, final_alpha);
}
