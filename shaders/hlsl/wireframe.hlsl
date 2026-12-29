cbuffer FrameUniforms : register(b0) {
    float4x4 view_proj;
    float4 camera_pos_exposure;
    float4 key_light_dir_intensity;
    float4 key_light_color_mode;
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
    clip.z -= 0.00018 * clip.w;
    PSInput o;
    o.clip_pos = clip;
    o.selected = input.inst_meta.x;
    return o;
}

float4 PSMain(PSInput input) : SV_TARGET {
    bool is_pure_wire = key_light_color_mode.w > 2.5;
    float3 base_wire = is_pure_wire ? float3(0.62, 0.68, 0.78) : float3(0.04, 0.05, 0.07);
    float3 sel_wire = float3(1.0, 0.56, 0.14);
    float3 col = lerp(base_wire, sel_wire, saturate(input.selected));
    float alpha = (is_pure_wire || input.selected > 0.5) ? 0.92 : 0.55;
    return float4(col, alpha);
}
