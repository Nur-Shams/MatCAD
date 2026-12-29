#version 450

layout(set = 0, binding = 0) uniform sampler2D hdr_tex;
layout(push_constant) uniform TonemapPush {
    float encode_srgb;
    float pad0;
    float pad1;
    float pad2;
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

void main() {
    vec3 hdr = texture(hdr_tex, in_uv).rgb;
    vec3 mapped = aces_filmic(max(hdr, vec3(0.0)));
    if (params.encode_srgb > 0.5) {
        mapped = linear_to_srgb(mapped);
    }
    out_color = vec4(mapped, 1.0);
}
