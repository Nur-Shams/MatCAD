#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
} frame;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec4 in_color;

layout(location = 0) out vec4 out_color;

void main() {
    vec4 clip = frame.view_proj * vec4(in_position, 1.0);
    clip.z -= 0.000018 * clip.w;
    gl_Position = clip;
    out_color = in_color;
}
