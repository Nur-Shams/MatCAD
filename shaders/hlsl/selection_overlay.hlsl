cbuffer FrameUniforms : register(b0) {
    float4x4 view_proj;
    float4 camera_pos_exposure;
    float4 key_light_dir_intensity;
    float4 key_light_color_mode;
};

struct VSInput {
    float3 position : POSITION;
    float4 color    : COLOR0;
};

struct PSInput {
    float4 clip_pos : SV_POSITION;
    float4 color    : COLOR0;
};

PSInput VSMain(VSInput input) {
    float4 clip = mul(view_proj, float4(input.position, 1.0));
    clip.z -= 0.000018 * clip.w;
    PSInput o;
    o.clip_pos = clip;
    o.color = input.color;
    return o;
}

float4 PSMain(PSInput input) : SV_TARGET {
    return input.color;
}
