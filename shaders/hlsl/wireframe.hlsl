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
};

struct VSInput {
    float3 position  : POSITION;
    float4 model_0   : INSTANCE0;
    float4 model_1   : INSTANCE1;
    float4 model_2   : INSTANCE2;
    float4 model_3   : INSTANCE3;
    float4 inst_meta : INSTANCE4;
};

struct PSInput {
    float4 clip_pos : SV_POSITION;
    float  selected : TEXCOORD0;
};

PSInput VSMain(VSInput input) {
    float4x4 model = float4x4(
        float4(input.model_0.x, input.model_1.x, input.model_2.x, input.model_3.x),
        float4(input.model_0.y, input.model_1.y, input.model_2.y, input.model_3.y),
        float4(input.model_0.z, input.model_1.z, input.model_2.z, input.model_3.z),
        float4(input.model_0.w, input.model_1.w, input.model_2.w, input.model_3.w)
    );
    float4 clip = mul(view_proj, mul(model, float4(input.position, 1.0)));
    clip.z -= 0.000022 * clip.w;
    PSInput o;
    o.clip_pos = clip;
    o.selected = input.inst_meta.x;
    return o;
}

float4 PSMain(PSInput input) : SV_TARGET {
    float mode = key_light_color_mode.w;
    bool is_pure_wire = (mode > 2.5 && mode < 3.5);
    bool is_solid_edges = (mode > 3.5);
    float3 base_wire = is_pure_wire
        ? max(wire_sel_color.rgb, float3(0.45, 0.50, 0.58))
        : (is_solid_edges ? float3(0.005, 0.006, 0.008) : wire_sel_color.rgb);
    float sel_mix = is_solid_edges
        ? ((selection_color.w > 0.5) ? saturate(input.selected) : 0.0)
        : saturate(input.selected);
    float3 sel_wire = selection_color.rgb;
    float3 col = lerp(base_wire, sel_wire, sel_mix);
    float alpha = (is_pure_wire || sel_mix > 0.5) ? 0.94 : (is_solid_edges ? 0.92 : 0.65);
    return float4(col, alpha);
}
