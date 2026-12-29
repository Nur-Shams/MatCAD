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

    float minor_m = grid_line(in_world_xz, minor_sp);
    float major_m = grid_line(in_world_xz, major_sp);
    float macro_m = grid_line(in_world_xz, macro_sp);

    float fade_smooth = 1.0;
    float border_m = 0.0;
    if (is_infinite) {
        float dist = length(in_world_xz - frame.camera_pos_exposure.xz);
        float fade = clamp(1.0 - dist / fade_dist, 0.0, 1.0);
        fade_smooth = fade * fade;
    } else {
        // Crisp outer boundary frame for finite Maya/Modo grid
        vec2 edge_d = abs(abs(in_world_xz) - vec2(extent));
        vec2 fw = max(fwidth(in_world_xz), vec2(1e-4));
        float bx = 1.0 - min(edge_d.x / (fw.x * 1.45), 1.0);
        float bz = 1.0 - min(edge_d.y / (fw.y * 1.45), 1.0);
        border_m = max(bx, bz);
    }

    // Strict 3-tier hierarchy: primary axes > faded secondary square boundaries > subtle minor lines
    vec3 color = vec3(0.055, 0.060, 0.068);
    float alpha_grid = minor_m * 0.19;

    float major_a = major_m * 0.36;
    color = mix(color, vec3(0.135, 0.145, 0.162), major_m);
    alpha_grid = max(alpha_grid, major_a);

    float bound_m = max(macro_m, border_m);
    float bound_a = max(macro_m * 0.46, border_m * 0.54);
    color = mix(color, vec3(0.185, 0.200, 0.220), bound_m);
    alpha_grid = max(alpha_grid, bound_a);

    float axis_alpha = 0.0;
    if (show_axes) {
        float x_axis = 1.0 - min(abs(in_world_xz.y) / max(fwidth(in_world_xz.y) * 1.35, 1e-4), 1.0);
        float z_axis = 1.0 - min(abs(in_world_xz.x) / max(fwidth(in_world_xz.x) * 1.35, 1e-4), 1.0);
        color = mix(color, vec3(0.76, 0.035, 0.035), x_axis);
        color = mix(color, vec3(0.14, 0.62, 0.030), z_axis);
        axis_alpha = max(x_axis, z_axis) * 0.96;
    }

    float final_alpha = max(alpha_grid, axis_alpha) * fade_smooth * opacity;
    if (final_alpha < 0.01) discard;
    out_color = vec4(color, final_alpha);
}
