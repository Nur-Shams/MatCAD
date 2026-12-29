#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
    vec4 grid_params_0;
    vec4 grid_params_1;
    vec4 shading_color_override;
    vec4 wire_sel_color;
    vec4 selection_color;
} frame;

layout(location = 0) in float in_selected;
layout(location = 0) out vec4 out_color;

void main() {
    float mode = frame.key_light_color_mode.w;
    bool is_pure_wire = (mode > 2.5 && mode < 3.5);
    bool is_solid_edges = (mode > 3.5);
    vec3 base_wire = is_pure_wire
        ? max(frame.wire_sel_color.rgb, vec3(0.45, 0.50, 0.58))
        : (is_solid_edges ? vec3(0.005, 0.006, 0.008) : frame.wire_sel_color.rgb);
    float sel_mix = is_solid_edges
        ? ((frame.selection_color.w > 0.5) ? clamp(in_selected, 0.0, 1.0) : 0.0)
        : clamp(in_selected, 0.0, 1.0);
    vec3 sel_wire = frame.selection_color.rgb;
    vec3 col = mix(base_wire, sel_wire, sel_mix);
    float alpha = (is_pure_wire || sel_mix > 0.5) ? 0.94 : (is_solid_edges ? 0.92 : 0.65);
    out_color = vec4(col, alpha);
}
