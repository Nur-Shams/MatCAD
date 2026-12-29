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

    float minor_m = grid_line(input.world_xz, minor_sp);
    float major_m = grid_line(input.world_xz, major_sp);
    float macro_m = grid_line(input.world_xz, macro_sp);

    float fade_smooth = 1.0;
    float border_m = 0.0;
    if (is_infinite) {
        float dist = length(input.world_xz - camera_pos_exposure.xz);
        float fade = saturate(1.0 - dist / fade_dist);
        fade_smooth = fade * fade;
    } else {
        float2 edge_d = abs(abs(input.world_xz) - float2(extent, extent));
        float2 fw = max(fwidth(input.world_xz), float2(1e-4, 1e-4));
        float bx = 1.0 - min(edge_d.x / (fw.x * 1.45), 1.0);
        float bz = 1.0 - min(edge_d.y / (fw.y * 1.45), 1.0);
        border_m = max(bx, bz);
    }

    // Strict 3-tier hierarchy: primary axes > faded secondary square boundaries > subtle minor lines
    float3 color = float3(0.055, 0.060, 0.068);
    float alpha_grid = minor_m * 0.19;

    float major_a = major_m * 0.36;
    color = lerp(color, float3(0.135, 0.145, 0.162), major_m);
    alpha_grid = max(alpha_grid, major_a);

    float bound_m = max(macro_m, border_m);
    float bound_a = max(macro_m * 0.46, border_m * 0.54);
    color = lerp(color, float3(0.185, 0.200, 0.220), bound_m);
    alpha_grid = max(alpha_grid, bound_a);

    float axis_alpha = 0.0;
    if (show_axes) {
        float x_axis = 1.0 - min(abs(input.world_xz.y) / max(fwidth(input.world_xz.y) * 1.35, 1e-4), 1.0);
        float z_axis = 1.0 - min(abs(input.world_xz.x) / max(fwidth(input.world_xz.x) * 1.35, 1e-4), 1.0);
        color = lerp(color, float3(0.76, 0.035, 0.035), x_axis);
        color = lerp(color, float3(0.14, 0.62, 0.030), z_axis);
        axis_alpha = max(x_axis, z_axis) * 0.96;
    }

    float final_alpha = max(alpha_grid, axis_alpha) * fade_smooth * opacity;
    if (final_alpha < 0.01) discard;
    return float4(color, final_alpha);
}
