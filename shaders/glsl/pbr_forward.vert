#version 450

layout(set = 0, binding = 0) uniform FrameUniforms {
    mat4 view_proj;
    vec4 camera_pos_exposure;
    vec4 key_light_dir_intensity;
    vec4 key_light_color_mode;
} frame;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in float in_falloff_weight;

layout(location = 4) in vec4 in_model_0;
layout(location = 5) in vec4 in_model_1;
layout(location = 6) in vec4 in_model_2;
layout(location = 7) in vec4 in_model_3;
layout(location = 8) in vec4 in_inst_meta;

layout(location = 0) out vec3 out_world_pos;
layout(location = 1) out vec3 out_world_normal;
layout(location = 2) out float out_falloff_weight;
layout(location = 3) out float out_inst_selected;
layout(location = 4) out float out_show_heatmap;

void main() {
    mat4 model = mat4(in_model_0, in_model_1, in_model_2, in_model_3);
    vec4 world_p = model * vec4(in_position, 1.0);

    vec3 c0 = cross(in_model_1.xyz, in_model_2.xyz);
    vec3 c1 = cross(in_model_2.xyz, in_model_0.xyz);
    vec3 c2 = cross(in_model_0.xyz, in_model_1.xyz);
    mat3 n_mat = mat3(c0, c1, c2);
    vec3 n_raw = n_mat * in_normal;
    float n_len = length(n_raw);

    out_world_pos = world_p.xyz;
    out_world_normal = (n_len > 1e-6) ? (n_raw / n_len) : vec3(0.0, 1.0, 0.0);
    out_falloff_weight = in_falloff_weight;
    out_inst_selected = in_inst_meta.x;
    out_show_heatmap = in_inst_meta.y;

    gl_Position = frame.view_proj * world_p;
}
