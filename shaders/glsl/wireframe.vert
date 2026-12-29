#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
} frame;

layout(location = 0) in vec3 in_position;
layout(location = 4) in vec4 in_model_0;
layout(location = 5) in vec4 in_model_1;
layout(location = 6) in vec4 in_model_2;
layout(location = 7) in vec4 in_model_3;
layout(location = 8) in vec4 in_inst_meta;

layout(location = 0) out float out_selected;

void main() {
    mat4 model = mat4(in_model_0, in_model_1, in_model_2, in_model_3);
    vec4 clip = frame.view_proj * (model * vec4(in_position, 1.0));
    clip.z -= 0.000022 * clip.w;
    gl_Position = clip;
    out_selected = in_inst_meta.x;
}
