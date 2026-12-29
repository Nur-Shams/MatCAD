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

float4 VSMain(VSInput input) : SV_POSITION {
    float4x4 model = float4x4(
        float4(input.model_0.x, input.model_1.x, input.model_2.x, input.model_3.x),
        float4(input.model_0.y, input.model_1.y, input.model_2.y, input.model_3.y),
        float4(input.model_0.z, input.model_1.z, input.model_2.z, input.model_3.z),
        float4(input.model_0.w, input.model_1.w, input.model_2.w, input.model_3.w)
    );
    return mul(view_proj, mul(model, float4(input.position, 1.0)));
}
