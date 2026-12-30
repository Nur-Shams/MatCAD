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
    vec4 lighting_params; // x=ambient, y=specular, z=ao, w=reserved
} frame;

layout(push_constant) uniform MaterialPush {
    vec4 base_color;
    vec4 params;   // x=metallic, y=roughness, z=clearcoat, w=unused
    vec4 emissive;
} material;

layout(location = 0) in vec3 in_world_pos;
layout(location = 1) in vec3 in_world_normal;
layout(location = 2) in float in_falloff_weight;
layout(location = 3) in float in_inst_selected;
layout(location = 4) in float in_show_heatmap;

layout(location = 0) out vec4 out_color;

const float PI = 3.14159265359;

float distribution_ggx(float n_dot_h, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float denom = n_dot_h * n_dot_h * (a2 - 1.0) + 1.0;
    return a2 / max(PI * denom * denom, 1e-5);
}

float geometry_schlick_ggx(float n_dot_x, float roughness) {
    float r = roughness + 1.0;
    float k = (r * r) / 8.0;
    return n_dot_x / max(n_dot_x * (1.0 - k) + k, 1e-5);
}

vec3 fresnel_schlick(float cos_theta, vec3 f0) {
    return f0 + (vec3(1.0) - f0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

void main() {
    vec3 n = normalize(in_world_normal);
    vec3 v = normalize(frame.camera_pos_exposure.xyz - in_world_pos);
    vec3 l = normalize(-frame.key_light_dir_intensity.xyz);
    vec3 h = normalize(v + l);

    float n_dot_l = max(dot(n, l), 0.0);
    float n_dot_v = max(dot(n, v), 0.0);
    float n_dot_h = max(dot(n, h), 0.0);
    float mode = frame.key_light_color_mode.w;
    float amb_s = clamp(frame.lighting_params.x, 0.0, 2.5);
    float spec_s = clamp(frame.lighting_params.y, 0.0, 2.5);
    float ao_s = clamp(frame.lighting_params.z, 0.0, 2.5);
    float key_s = clamp(frame.key_light_dir_intensity.w / 1.85, 0.0, 4.0);
    float edge_ao = clamp(length(fwidth(n)) * 0.35, 0.0, 1.0);

    vec3 color = vec3(0.0);

    if (mode > 3.5) {
        // Blender-style Solid viewport shader (camera-attached studio lighting + subtle edge/silhouette shading)
        vec3 cam_up_ref = (abs(v.y) > 0.98) ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
        vec3 cam_right = normalize(cross(cam_up_ref, v));
        vec3 cam_up = normalize(cross(v, cam_right));
        vec3 nv = vec3(dot(n, cam_right), dot(n, cam_up), dot(n, v));

        vec3 key_v = normalize(vec3(-0.38, 0.78, 0.50));
        vec3 fill_v = normalize(vec3(0.65, 0.18, 0.74));
        float d_key = max(dot(nv, key_v), 0.0);
        float d_fill = max(dot(nv, fill_v), 0.0);
        float amb_gain = 0.45 + 1.15 * amb_s;
        float hemi = mix(0.26, 0.46, nv.y * 0.5 + 0.5) * amb_gain;
        float spec = pow(max(dot(nv, normalize(key_v + vec3(0.0, 0.0, 1.0))), 0.0), 22.0) * 0.045 * spec_s;

        vec3 base_solid = (frame.shading_color_override.w > 0.5)
            ? pow(clamp(frame.shading_color_override.rgb, vec3(0.0), vec3(1.0)), vec3(2.2)) * 0.55
            : vec3(0.180, 0.183, 0.188);
        vec3 lit = vec3(hemi) + vec3(0.56, 0.56, 0.55) * d_key * key_s + vec3(0.22, 0.23, 0.25) * d_fill * amb_gain;
        float sil = pow(clamp(1.0 - n_dot_v, 0.0, 1.0), 4.0);
        float ao_factor = 1.0 - clamp((0.55 * sil + 0.55 * edge_ao) * ao_s, 0.0, 0.85);
        color = base_solid * lit * ao_factor + vec3(spec);
    } else if (mode > 0.5 && mode < 1.5) {
        vec3 fill_dir = normalize(vec3(0.6, 0.35, -0.7));
        float amb_gain = 0.35 + 1.35 * amb_s;
        float wrap_key = clamp((dot(n, l) + 0.35) / 1.35, 0.0, 1.0) * key_s;
        float wrap_fill = max(dot(n, fill_dir), 0.0) * 0.24 * amb_gain;
        float rim = pow(1.0 - n_dot_v, 3.0) * 0.18 * (0.35 + 0.9 * amb_s);
        float spec = pow(n_dot_h, 36.0) * 0.22 * spec_s;
        vec3 clay = frame.shading_color_override.rgb;
        vec3 hemi = mix(vec3(0.06, 0.07, 0.09), vec3(0.22, 0.23, 0.26), n.y * 0.5 + 0.5) * amb_gain;
        float ao_factor = 1.0 - clamp((0.35 * pow(1.0 - n_dot_v, 3.0) + 0.65 * edge_ao) * ao_s, 0.0, 0.78);
        color = clay * (hemi + vec3(1.02, 0.98, 0.94) * wrap_key + vec3(0.70, 0.80, 0.98) * wrap_fill) * ao_factor
            + vec3(spec + rim);
    } else {
        vec3 albedo = material.base_color.rgb;
        if (frame.shading_color_override.w > 0.5) {
            albedo = mix(albedo, frame.shading_color_override.rgb, 0.65);
        }
        float metallic = clamp(material.params.x, 0.0, 1.0);
        float roughness = clamp(material.params.y, 0.04, 1.0);
        vec3 f0 = mix(vec3(0.04), albedo, metallic);

        float ndf = distribution_ggx(n_dot_h, roughness);
        float g = geometry_schlick_ggx(n_dot_v, roughness) * geometry_schlick_ggx(n_dot_l, roughness);
        vec3 f = fresnel_schlick(max(dot(h, v), 0.0), f0);

        vec3 spec = (ndf * g * f) / max(4.0 * n_dot_v * n_dot_l, 1e-4) * (spec_s * 1.45);
        vec3 k_d = (vec3(1.0) - f) * (1.0 - metallic);
        vec3 radiance = frame.key_light_color_mode.xyz * frame.key_light_dir_intensity.w;

        vec3 rim_dir = normalize(vec3(0.75, 0.45, -0.55));
        float rim_l = max(dot(n, rim_dir), 0.0);
        vec3 sky_col = mix(vec3(0.05, 0.06, 0.08), vec3(0.32, 0.38, 0.48), n.y * 0.5 + 0.5);
        vec3 refl_dir = reflect(-v, n);
        vec3 refl_env = mix(
            vec3(0.05, 0.06, 0.08),
            vec3(0.52, 0.58, 0.68),
            clamp(refl_dir.y * 0.5 + 0.5, 0.0, 1.0)
        );
        vec3 env_spec = refl_env * fresnel_schlick(n_dot_v, f0) * (1.0 - roughness * 0.75) * (spec_s * 1.45);
        float ao_factor = 1.0 - clamp((0.35 * pow(1.0 - n_dot_v, 3.0) + 0.65 * edge_ao) * ao_s, 0.0, 0.75);

        color = (k_d * albedo / PI + spec) * radiance * n_dot_l
            + albedo * (1.0 - metallic) * sky_col * (amb_s * 1.15) * ao_factor
            + env_spec
            + vec3(0.20, 0.25, 0.32) * rim_l * (0.20 + 0.30 * metallic) * (amb_s * 1.15)
            + material.emissive.rgb;
    }

    if (in_show_heatmap > 0.5) {
        float w = clamp(in_falloff_weight, 0.0, 1.0);
        vec3 cold = vec3(0.08, 0.16, 0.82);
        vec3 mid = vec3(0.98, 0.72, 0.08);
        vec3 hot = vec3(1.0, 0.18, 0.04);
        vec3 heat = (w > 0.5) ? mix(mid, hot, (w - 0.5) * 2.0) : mix(cold, mid, w * 2.0);
        color = mix(color, heat, clamp(w * 0.65 + 0.08, 0.0, 0.75));
    }

    if (in_inst_selected > 0.5) {
        float rim = pow(1.0 - n_dot_v, 2.2);
        vec3 sel_col = frame.selection_color.rgb;
        if (frame.selection_color.w > 0.5) {
            color = mix(color, sel_col, clamp(0.14 + 0.52 * rim, 0.0, 0.72));
        } else if (mode < 3.5) {
            color = mix(color, sel_col, clamp(0.05 + 0.18 * rim, 0.0, 0.28));
        }
    }

    float exposure = max(frame.camera_pos_exposure.w, 0.05);
    out_color = vec4(color * exposure, material.base_color.a);
}
