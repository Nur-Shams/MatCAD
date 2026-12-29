#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
} frame;

layout(location = 0) in float in_selected;
layout(location = 0) out vec4 out_color;

void main() {
    bool is_pure_wire = frame.key_light_color_mode.w > 2.5;
    vec3 base_wire = is_pure_wire ? vec3(0.62, 0.68, 0.78) : vec3(0.04, 0.05, 0.07);
    vec3 sel_wire = vec3(1.0, 0.56, 0.14);
    vec3 col = mix(base_wire, sel_wire, clamp(in_selected, 0.0, 1.0));
    float alpha = (is_pure_wire || in_selected > 0.5) ? 0.92 : 0.55;
    out_color = vec4(col, alpha);
}
