// MatCAD DirectX 12 Forward PBR + Clay + Falloff Heatmap Shader (HLSL 5.1)

cbuffer FrameUniforms : register(b0) {
    float4x4 view_proj;
    float4 camera_pos_exposure;
    float4 key_light_dir_intensity;
    float4 key_light_color_mode;
    float4 grid_params_0;
    float4 grid_params_1;
    float4 shading_color_override;
    float4 wire_sel_color;
    float4 selection_color;
    float4 lighting_params; // x=ambient, y=specular, z=ao, w=reserved
};

cbuffer MaterialUniforms : register(b1) {
    float4 base_color;
    float4 params;
    float4 emissive;
};

struct VSInput {
    float3 position       : POSITION;
    float3 normal         : NORMAL;
    float2 uv             : TEXCOORD0;
    float  falloff_weight : TEXCOORD1;
    float4 model_0        : INSTANCE0;
    float4 model_1        : INSTANCE1;
    float4 model_2        : INSTANCE2;
    float4 model_3        : INSTANCE3;
    float4 inst_meta      : INSTANCE4;
};

struct PSInput {
    float4 clip_pos       : SV_POSITION;
    float3 world_pos      : TEXCOORD0;
    float3 world_normal   : TEXCOORD1;
    float  falloff_weight : TEXCOORD2;
    float  inst_selected  : TEXCOORD3;
    float  show_heatmap   : TEXCOORD4;
};

static const float PI = 3.14159265359;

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

float3 fresnel_schlick(float cos_theta, float3 f0) {
    return f0 + (1.0 - f0) * pow(saturate(1.0 - cos_theta), 5.0);
}

PSInput VSMain(VSInput input) {
    float4x4 model = float4x4(
        float4(input.model_0.x, input.model_1.x, input.model_2.x, input.model_3.x),
        float4(input.model_0.y, input.model_1.y, input.model_2.y, input.model_3.y),
        float4(input.model_0.z, input.model_1.z, input.model_2.z, input.model_3.z),
        float4(input.model_0.w, input.model_1.w, input.model_2.w, input.model_3.w)
    );
    float4 world_p = mul(model, float4(input.position, 1.0));

    float3 c0 = cross(input.model_1.xyz, input.model_2.xyz);
    float3 c1 = cross(input.model_2.xyz, input.model_0.xyz);
    float3 c2 = cross(input.model_0.xyz, input.model_1.xyz);
    float3 n_raw = c0 * input.normal.x + c1 * input.normal.y + c2 * input.normal.z;
    float n_len = length(n_raw);

    PSInput o;
    o.world_pos = world_p.xyz;
    o.world_normal = (n_len > 1e-6) ? (n_raw / n_len) : float3(0.0, 1.0, 0.0);
    o.clip_pos = mul(view_proj, world_p);
    o.falloff_weight = input.falloff_weight;
    o.inst_selected = input.inst_meta.x;
    o.show_heatmap = input.inst_meta.y;
    return o;
}

float4 PSMain(PSInput input) : SV_TARGET {
    float3 n = normalize(input.world_normal);
    float3 v = normalize(camera_pos_exposure.xyz - input.world_pos);
    float3 l = normalize(-key_light_dir_intensity.xyz);
    float3 h = normalize(v + l);

    float n_dot_l = max(dot(n, l), 0.0);
    float n_dot_v = max(dot(n, v), 0.0);
    float n_dot_h = max(dot(n, h), 0.0);
    float mode = key_light_color_mode.w;
    float amb_s = clamp(lighting_params.x, 0.0, 2.5);
    float spec_s = clamp(lighting_params.y, 0.0, 2.5);
    float ao_s = clamp(lighting_params.z, 0.0, 2.5);
    float key_s = clamp(key_light_dir_intensity.w / 1.85, 0.0, 4.0);
    float edge_ao = saturate(length(fwidth(n)) * 0.35);

    float3 color = float3(0.0, 0.0, 0.0);

    if (mode > 3.5) {
        // Blender-style Solid viewport shader (camera-attached studio lighting + subtle edge/silhouette shading)
        float3 cam_up_ref = (abs(v.y) > 0.98) ? float3(0.0, 0.0, 1.0) : float3(0.0, 1.0, 0.0);
        float3 cam_right = normalize(cross(cam_up_ref, v));
        float3 cam_up = normalize(cross(v, cam_right));
        float3 nv = float3(dot(n, cam_right), dot(n, cam_up), dot(n, v));

        float3 key_v = normalize(float3(-0.38, 0.78, 0.50));
        float3 fill_v = normalize(float3(0.65, 0.18, 0.74));
        float d_key = max(dot(nv, key_v), 0.0);
        float d_fill = max(dot(nv, fill_v), 0.0);
        float amb_gain = 0.45 + 1.15 * amb_s;
        float hemi = lerp(0.26, 0.46, nv.y * 0.5 + 0.5) * amb_gain;
        float spec = pow(max(dot(nv, normalize(key_v + float3(0.0, 0.0, 1.0))), 0.0), 22.0) * 0.045 * spec_s;

        float3 base_solid = (shading_color_override.w > 0.5)
            ? pow(saturate(shading_color_override.rgb), float3(2.2, 2.2, 2.2)) * 0.55
            : float3(0.180, 0.183, 0.188);
        float3 lit = float3(hemi, hemi, hemi) + float3(0.56, 0.56, 0.55) * d_key * key_s + float3(0.22, 0.23, 0.25) * d_fill * amb_gain;
        float sil = pow(saturate(1.0 - n_dot_v), 4.0);
        float ao_factor = 1.0 - clamp((0.55 * sil + 0.55 * edge_ao) * ao_s, 0.0, 0.85);
        color = base_solid * lit * ao_factor + float3(spec, spec, spec);
    } else if (mode > 0.5 && mode < 1.5) {
        float3 fill_dir = normalize(float3(0.6, 0.35, -0.7));
        float amb_gain = 0.35 + 1.35 * amb_s;
        float wrap_key = saturate((dot(n, l) + 0.35) / 1.35) * key_s;
        float wrap_fill = max(dot(n, fill_dir), 0.0) * 0.24 * amb_gain;
        float rim = pow(1.0 - n_dot_v, 3.0) * 0.18 * (0.35 + 0.9 * amb_s);
        float spec = pow(n_dot_h, 36.0) * 0.22 * spec_s;
        float3 clay = shading_color_override.rgb;
        float3 hemi = lerp(float3(0.06, 0.07, 0.09), float3(0.22, 0.23, 0.26), n.y * 0.5 + 0.5) * amb_gain;
        float ao_factor = 1.0 - clamp((0.35 * pow(1.0 - n_dot_v, 3.0) + 0.65 * edge_ao) * ao_s, 0.0, 0.78);
        color = clay * (hemi + float3(1.02, 0.98, 0.94) * wrap_key + float3(0.70, 0.80, 0.98) * wrap_fill) * ao_factor
            + (spec + rim);
    } else {
        float3 albedo = base_color.rgb;
        if (shading_color_override.w > 0.5) {
            albedo = lerp(albedo, shading_color_override.rgb, 0.65);
        }
        float metallic = saturate(params.x);
        float roughness = clamp(params.y, 0.04, 1.0);
        float3 f0 = lerp(float3(0.04, 0.04, 0.04), albedo, metallic);

        float ndf = distribution_ggx(n_dot_h, roughness);
        float g = geometry_schlick_ggx(n_dot_v, roughness) * geometry_schlick_ggx(n_dot_l, roughness);
        float3 f = fresnel_schlick(max(dot(h, v), 0.0), f0);

        float3 spec = (ndf * g * f) / max(4.0 * n_dot_v * n_dot_l, 1e-4) * (spec_s * 1.45);
        float3 k_d = (1.0 - f) * (1.0 - metallic);
        float3 radiance = key_light_color_mode.xyz * key_light_dir_intensity.w;

        float3 rim_dir = normalize(float3(0.75, 0.45, -0.55));
        float rim_l = max(dot(n, rim_dir), 0.0);
        float3 sky_col = lerp(float3(0.05, 0.06, 0.08), float3(0.32, 0.38, 0.48), n.y * 0.5 + 0.5);
        float3 refl_dir = reflect(-v, n);
        float3 refl_env = lerp(float3(0.05, 0.06, 0.08), float3(0.52, 0.58, 0.68), saturate(refl_dir.y * 0.5 + 0.5));
        float3 env_spec = refl_env * fresnel_schlick(n_dot_v, f0) * (1.0 - roughness * 0.75) * (spec_s * 1.45);
        float ao_factor = 1.0 - clamp((0.35 * pow(1.0 - n_dot_v, 3.0) + 0.65 * edge_ao) * ao_s, 0.0, 0.75);

        color = (k_d * albedo / PI + spec) * radiance * n_dot_l
            + albedo * (1.0 - metallic) * sky_col * (amb_s * 1.15) * ao_factor
            + env_spec
            + float3(0.20, 0.25, 0.32) * rim_l * (0.20 + 0.30 * metallic) * (amb_s * 1.15)
            + emissive.rgb;
    }

    if (input.show_heatmap > 0.5) {
        float w = saturate(input.falloff_weight);
        float3 cold = float3(0.08, 0.16, 0.82);
        float3 mid = float3(0.98, 0.72, 0.08);
        float3 hot = float3(1.0, 0.18, 0.04);
        float3 heat = (w > 0.5) ? lerp(mid, hot, (w - 0.5) * 2.0) : lerp(cold, mid, w * 2.0);
        color = lerp(color, heat, clamp(w * 0.65 + 0.08, 0.0, 0.75));
    }

    if (input.inst_selected > 0.5) {
        float rim = pow(1.0 - n_dot_v, 2.2);
        float3 sel_col = selection_color.rgb;
        if (selection_color.w > 0.5) {
            color = lerp(color, sel_col, clamp(0.14 + 0.52 * rim, 0.0, 0.72));
        } else if (mode < 3.5) {
            color = lerp(color, sel_col, clamp(0.05 + 0.18 * rim, 0.0, 0.28));
        }
    }

    float exposure = max(camera_pos_exposure.w, 0.05);
    return float4(color * exposure, base_color.a);
}
