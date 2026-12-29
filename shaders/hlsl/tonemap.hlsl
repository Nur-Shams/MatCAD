Texture2D hdr_tex : register(t0);
SamplerState hdr_sampler : register(s0);

cbuffer TonemapParams : register(b0) {
    float encode_srgb;
    float aa_enabled;
    float inv_width;
    float inv_height;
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

float3 sample_tm(float2 uv) {
    float3 hdr = hdr_tex.Sample(hdr_sampler, saturate(uv)).rgb;
    float3 mapped = aces_filmic(max(hdr, 0.0));
    if (encode_srgb > 0.5) {
        mapped = linear_to_srgb(mapped);
    }
    return mapped;
}

float luma(float3 rgb) {
    return dot(rgb, float3(0.299, 0.587, 0.114));
}

float4 PSMain(PSInput input) : SV_TARGET {
    float3 rgbM = sample_tm(input.uv);
    if (aa_enabled < 0.5) {
        return float4(rgbM, 1.0);
    }

    float2 rcp = float2(inv_width, inv_height);
    float3 rgbNW = sample_tm(input.uv + float2(-1.0, -1.0) * rcp);
    float3 rgbNE = sample_tm(input.uv + float2( 1.0, -1.0) * rcp);
    float3 rgbSW = sample_tm(input.uv + float2(-1.0,  1.0) * rcp);
    float3 rgbSE = sample_tm(input.uv + float2( 1.0,  1.0) * rcp);

    float lumaM  = luma(rgbM);
    float lumaNW = luma(rgbNW);
    float lumaNE = luma(rgbNE);
    float lumaSW = luma(rgbSW);
    float lumaSE = luma(rgbSE);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    float lumaRange = lumaMax - lumaMin;
    if (lumaRange < max(0.0312, lumaMax * 0.125)) {
        return float4(rgbM, 1.0);
    }

    float2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * 0.125), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, float2(-8.0, -8.0), float2(8.0, 8.0)) * rcp;

    float3 rgbA = 0.5 * (
        sample_tm(input.uv + dir * (1.0 / 3.0 - 0.5)) +
        sample_tm(input.uv + dir * (2.0 / 3.0 - 0.5)));
    float3 rgbB = rgbA * 0.5 + 0.25 * (
        sample_tm(input.uv + dir * -0.5) +
        sample_tm(input.uv + dir *  0.5));

    float lumaB = luma(rgbB);
    float3 final_rgb = (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
    return float4(final_rgb, 1.0);
}
