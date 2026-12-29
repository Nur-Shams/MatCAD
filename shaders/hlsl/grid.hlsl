cbuffer FrameUniforms : register(b0) {
    float4x4 view_proj;
    float4 camera_pos_exposure;
    float4 key_light_dir_intensity;
    float4 key_light_color_mode;
    float4 grid_params_0; // minor, major, macro, finite_extent
    float4 grid_params_1; // infinite_flag, fade_dist, opacity, show_axes
};

struct PSInput {
    float4 clip_pos : SV_POSITION;
    float2 world_xz : TEXCOORD0;
};

static const float2 kUnitCorners[6] = {
    float2(-1.0, -1.0),
    float2( 1.0, -1.0),
    float2( 1.0,  1.0),
    float2(-1.0, -1.0),
    float2( 1.0,  1.0),
    float2(-1.0,  1.0),
};

PSInput VSMain(uint vid : SV_VertexID) {
    float extent = (grid_params_1.x > 0.5) ? 400.0 : max(grid_params_0.w, 1.0);
    float2 xz = kUnitCorners[vid] * extent;
    PSInput o;
    o.world_xz = xz;
    o.clip_pos = mul(view_proj, float4(xz.x, 0.0, xz.y, 1.0));
    return o;
}

float grid_line(float2 coord, float spacing) {
    float s = max(spacing, 1e-4);
    float2 scaled = coord / s;
    float2 deriv = fwidth(scaled);
    float2 grid = abs(frac(scaled - 0.5) - 0.5) / max(deriv, float2(1e-4, 1e-4));
    float line_v = min(grid.x, grid.y);
    return 1.0 - min(line_v, 1.0);
}

float4 PSMain(PSInput input) : SV_TARGET {
    float minor_sp = grid_params_0.x;
    float major_sp = grid_params_0.y;
    float macro_sp = grid_params_0.z;
    float extent = max(grid_params_0.w, 1.0);
    bool is_infinite = grid_params_1.x > 0.5;
    float fade_dist = max(grid_params_1.y, 5.0);
    float opacity = clamp(grid_params_1.z, 0.05, 1.0);
    bool show_axes = grid_params_1.w > 0.5;

    float minor = grid_line(input.world_xz, minor_sp) * 0.22;
    float major = grid_line(input.world_xz, major_sp) * 0.46;
    float macro_l = grid_line(input.world_xz, macro_sp) * 0.62;
    float alpha_grid = max(max(minor, major), macro_l);

    float fade_smooth = 1.0;
    if (is_infinite) {
        float dist = length(input.world_xz - camera_pos_exposure.xz);
        float fade = saturate(1.0 - dist / fade_dist);
        fade_smooth = fade * fade;
    } else {
        float2 edge_d = abs(abs(input.world_xz) - float2(extent, extent));
        float2 fw = max(fwidth(input.world_xz), float2(1e-4, 1e-4));
        float bx = 1.0 - min(edge_d.x / (fw.x * 1.4), 1.0);
        float bz = 1.0 - min(edge_d.y / (fw.y * 1.4), 1.0);
        alpha_grid = max(alpha_grid, max(bx, bz) * 0.72);
    }

    float3 color = float3(0.36, 0.40, 0.46);
    float axis_alpha = 0.0;
    if (show_axes) {
        float x_axis = 1.0 - min(abs(input.world_xz.y) / max(fwidth(input.world_xz.y) * 1.35, 1e-4), 1.0);
        float z_axis = 1.0 - min(abs(input.world_xz.x) / max(fwidth(input.world_xz.x) * 1.35, 1e-4), 1.0);
        color = lerp(color, float3(0.88, 0.24, 0.22), x_axis);
        color = lerp(color, float3(0.22, 0.50, 0.90), z_axis);
        axis_alpha = max(x_axis, z_axis) * 0.92;
    }

    float final_alpha = max(alpha_grid, axis_alpha) * fade_smooth * opacity;
    if (final_alpha < 0.01) discard;
    return float4(color, final_alpha);
}
