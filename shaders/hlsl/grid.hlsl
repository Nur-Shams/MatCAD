cbuffer FrameUniforms : register(b0) {
    float4x4 view_proj;
    float4 camera_pos_exposure;
    float4 key_light_dir_intensity;
    float4 key_light_color_mode;
};

struct PSInput {
    float4 clip_pos : SV_POSITION;
    float2 world_xz : TEXCOORD0;
};

static const float2 kCorners[6] = {
    float2(-400.0, -400.0),
    float2( 400.0, -400.0),
    float2( 400.0,  400.0),
    float2(-400.0, -400.0),
    float2( 400.0,  400.0),
    float2(-400.0,  400.0),
};

PSInput VSMain(uint vid : SV_VertexID) {
    float2 xz = kCorners[vid];
    PSInput o;
    o.world_xz = xz;
    o.clip_pos = mul(view_proj, float4(xz.x, 0.0, xz.y, 1.0));
    return o;
}

float grid_line(float2 coord, float spacing) {
    float2 scaled = coord / spacing;
    float2 deriv = fwidth(scaled);
    float2 grid = abs(frac(scaled - 0.5) - 0.5) / max(deriv, float2(1e-4, 1e-4));
    float line_v = min(grid.x, grid.y);
    return 1.0 - min(line_v, 1.0);
}

float4 PSMain(PSInput input) : SV_TARGET {
    float minor = grid_line(input.world_xz, 0.25) * 0.20;
    float major = grid_line(input.world_xz, 1.0) * 0.42;
    float macro_l = grid_line(input.world_xz, 10.0) * 0.58;
    float alpha_grid = max(max(minor, major), macro_l);

    float dist = length(input.world_xz - camera_pos_exposure.xz);
    float fade = saturate(1.0 - dist / 140.0);
    float fade_smooth = fade * fade;

    float3 color = float3(0.34, 0.37, 0.42);
    float x_axis = 1.0 - min(abs(input.world_xz.y) / max(fwidth(input.world_xz.y) * 1.35, 1e-4), 1.0);
    float z_axis = 1.0 - min(abs(input.world_xz.x) / max(fwidth(input.world_xz.x) * 1.35, 1e-4), 1.0);

    color = lerp(color, float3(0.88, 0.24, 0.22), x_axis);
    color = lerp(color, float3(0.22, 0.50, 0.90), z_axis);

    float final_alpha = max(alpha_grid, max(x_axis, z_axis) * 0.90) * fade_smooth;
    if (final_alpha < 0.01) discard;
    return float4(color, final_alpha);
}
