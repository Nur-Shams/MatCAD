Texture2D hdr_tex : register(t0);
SamplerState hdr_sampler : register(s0);

cbuffer TonemapParams : register(b0) {
    float encode_srgb;
    float pad0;
    float pad1;
    float pad2;
};

struct PSInput {
    float4 clip_pos : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

static const float2 kPositions[3] = {
    float2(-1.0, -3.0),
    float2(-1.0,  1.0),
    float2( 3.0,  1.0),
};

PSInput VSMain(uint vid : SV_VertexID) {
    float2 p = kPositions[vid];
    PSInput o;
    o.clip_pos = float4(p, 0.0, 1.0);
    o.uv = float2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5);
    return o;
}

float3 aces_filmic(float3 x) {
    float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return saturate((x * (a * x + b)) / (x * (c * x + d) + e));
}

float3 linear_to_srgb(float3 c) {
    float3 lo = c * 12.92;
    float3 hi = 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055;
    return (c <= 0.0031308) ? lo : hi;
}

float4 PSMain(PSInput input) : SV_TARGET {
    float3 hdr = hdr_tex.Sample(hdr_sampler, input.uv).rgb;
    float3 mapped = aces_filmic(max(hdr, 0.0));
    if (encode_srgb > 0.5) {
        mapped = linear_to_srgb(mapped);
    }
    return float4(mapped, 1.0);
}
