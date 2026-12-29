#version 450

layout(set = 0, binding = 0) uniform sampler2D hdr_tex;
layout(push_constant) uniform TonemapPush {
    float encode_srgb;
    float aa_enabled;
    float inv_width;
    float inv_height;
} params;

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

vec3 aces_filmic(vec3 x) {
    float a = 2.51;
    float b = 0.03;
    float c = 2.43;
    float d = 0.59;
    float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), vec3(0.0), vec3(1.0));
}

vec3 linear_to_srgb(vec3 c) {
    vec3 lo = c * 12.92;
    vec3 hi = 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055;
    return mix(hi, lo, lessThanEqual(c, vec3(0.0031308)));
}

vec3 sample_tm(vec2 uv) {
    vec3 hdr = texture(hdr_tex, clamp(uv, vec2(0.0), vec2(1.0))).rgb;
    vec3 mapped = aces_filmic(max(hdr, vec3(0.0)));
    if (params.encode_srgb > 0.5) {
        mapped = linear_to_srgb(mapped);
    }
    return mapped;
}

float luma(vec3 rgb) {
    return dot(rgb, vec3(0.299, 0.587, 0.114));
}

void main() {
    vec3 rgbM = sample_tm(in_uv);
    if (params.aa_enabled < 0.5) {
        out_color = vec4(rgbM, 1.0);
        return;
    }

    vec2 rcp = vec2(params.inv_width, params.inv_height);
    vec3 rgbNW = sample_tm(in_uv + vec2(-1.0, -1.0) * rcp);
    vec3 rgbNE = sample_tm(in_uv + vec2( 1.0, -1.0) * rcp);
    vec3 rgbSW = sample_tm(in_uv + vec2(-1.0,  1.0) * rcp);
    vec3 rgbSE = sample_tm(in_uv + vec2( 1.0,  1.0) * rcp);

    float lumaM  = luma(rgbM);
    float lumaNW = luma(rgbNW);
    float lumaNE = luma(rgbNE);
    float lumaSW = luma(rgbSW);
    float lumaSE = luma(rgbSE);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));
    float lumaRange = lumaMax - lumaMin;
    if (lumaRange < max(0.0312, lumaMax * 0.125)) {
        out_color = vec4(rgbM, 1.0);
        return;
    }

    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * 0.125), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, vec2(-8.0), vec2(8.0)) * rcp;

    vec3 rgbA = 0.5 * (
        sample_tm(in_uv + dir * (1.0 / 3.0 - 0.5)) +
        sample_tm(in_uv + dir * (2.0 / 3.0 - 0.5)));
    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        sample_tm(in_uv + dir * -0.5) +
        sample_tm(in_uv + dir *  0.5));

    float lumaB = luma(rgbB);
    vec3 final_rgb = (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;
    out_color = vec4(final_rgb, 1.0);
}
