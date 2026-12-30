#pragma once

#include "matcad/scene.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace matcad {

enum class GraphicsBackend : uint32_t {
    Auto = 0,
    Vulkan = 1,
    DirectX12 = 2,
};

const char* graphics_backend_name(GraphicsBackend backend);

struct alignas(16) FrameUniforms {
    std::array<std::array<float, 4>, 4> view_proj{};
    std::array<float, 4> camera_pos_exposure{};
    std::array<float, 4> key_light_dir_intensity{};
    std::array<float, 4> key_light_color_mode{};
    // Grid parameters: (minor_spacing, major_spacing, macro_spacing, finite_half_extent)
    std::array<float, 4> grid_params_0{0.25f, 1.0f, 10.0f, 10.0f};
    // Grid parameters: (infinite_flag, fade_distance, opacity, show_axes)
    std::array<float, 4> grid_params_1{0.0f, 140.0f, 0.90f, 1.0f};
    // Shading color RGB + override strength (1.0 when overriding PBR albedo)
    std::array<float, 4> shading_color_override{0.54f, 0.51f, 0.48f, 0.0f};
    // Wireframe color RGB + selection tint boost
    std::array<float, 4> wire_sel_color{0.10f, 0.12f, 0.16f, 1.0f};
    // Selection highlight color RGB + item-mode rim factor
    std::array<float, 4> selection_color{0.36f, 0.72f, 1.0f, 1.0f};
    // Lighting parameters: (ambient_strength, specular_strength, ao_strength, reserved)
    std::array<float, 4> lighting_params{0.45f, 0.35f, 0.20f, 1.0f};
};

struct alignas(16) MaterialUniforms {
    std::array<float, 4> base_color{0.62f, 0.65f, 0.70f, 1.0f};
    std::array<float, 4> params{0.05f, 0.42f, 0.0f, 0.0f};
    std::array<float, 4> emissive{0.0f, 0.0f, 0.0f, 0.0f};
};

struct alignas(16) TonemapParams {
    float encode_srgb = 1.0f;
    float aa_enabled = 1.0f;
    float inv_width = 1.0f / 1280.0f;
    float inv_height = 1.0f / 720.0f;
};

struct ViewportDisplaySettings {
    float vertex_point_size = 6.0f;
    float edge_thickness = 1.6f;
    bool edge_antialiasing = true;
    bool override_shading_color = false;
    std::array<float, 3> shading_color{0.54f, 0.51f, 0.48f};
    std::array<float, 3> wire_color{0.10f, 0.12f, 0.16f};
    std::array<float, 3> vertex_color{0.36f, 0.41f, 0.47f};
    std::array<float, 3> selection_color{0.36f, 0.72f, 1.00f};
    bool show_selection_box = true;
    std::array<float, 3> selection_box_color{0.36f, 0.72f, 1.00f};
};

struct ViewportLightingSettings {
    float key_intensity = 1.85f;
    float ambient_strength = 0.45f;
    float specular_strength = 0.35f;
    float ao_strength = 0.20f;
    float light_azimuth_deg = 42.0f;
    float light_elevation_deg = 52.0f;
    std::array<float, 3> key_color{1.0f, 0.99f, 0.97f};
};

struct GpuVertex {
    float position[3];
    float normal[3];
    float uv[2];
    float falloff_weight;
};
static_assert(sizeof(GpuVertex) == 36, "GpuVertex must be tightly packed 36 bytes");

struct alignas(16) GpuInstance {
    std::array<std::array<float, 4>, 4> model{};
    std::array<float, 4> meta{};
};
static_assert(sizeof(GpuInstance) == 80, "GpuInstance must be 80 bytes (16-byte aligned)");

struct OverlayVertex {
    float position[3];
    float color[4];
};
static_assert(sizeof(OverlayVertex) == 28, "OverlayVertex must be tightly packed 28 bytes");

struct GridSettings {
    bool infinite = false;        // False = Finite Maya/Modo grid; True = Infinite horizon grid
    float extent = 10.0f;         // Half-size in meters when finite (e.g., 10m -> 20m x 20m grid)
    float minor_spacing = 0.25f;  // Minor subdivision spacing (m)
    float major_spacing = 1.0f;   // Major line spacing (m)
    float macro_spacing = 10.0f;  // Macro block spacing (m)
    float fade_distance = 140.0f; // Distance fade for infinite grid (m)
    float opacity = 0.90f;        // Overall grid line opacity
    bool show_axes = true;        // Highlight X (red) and Z (blue) origin axes
};

struct RenderStats {
    uint64_t triangles_total = 0;
    uint64_t triangles = 0;
    uint32_t total_instances = 0;
    uint32_t visible_instances = 0;
    uint32_t culled_instances = 0;
    uint32_t draw_calls = 0;
    uint32_t full_uploads = 0;
    uint32_t partial_uploads = 0;
    uint32_t dirty_chunks_uploaded = 0;
    uint64_t dirty_bytes_uploaded = 0;
    ShadingMode shading_mode = ShadingMode::Pbr;
    float cpu_prep_ms = 0.0f;
    float frame_time_ms = 0.0f;
};

struct RenderGraphConfig {
    bool hdr_tonemap = true;
    bool depth_prepass = true;
    bool frustum_culling = true;
    bool show_grid = true;
    bool shadows_enabled = false;
    bool ibl_enabled = false;
    bool gtao_enabled = false;
    bool ssr_enabled = false;
    bool show_falloff_heatmap = false;
    float exposure = 1.0f;
    GridSettings grid{};
    ViewportDisplaySettings display{};
    ViewportLightingSettings lighting{};
    bool render_preview_mode = false;
    std::vector<InstanceId> selected_instances;
    bool item_mode_active = true;
    // Linear HDR viewport background clear color (driven by Viewport Theme in Preferences)
    std::array<float, 4> bg_color{0.032f, 0.036f, 0.044f, 1.0f};
};

struct BackendInfo {
    GraphicsBackend backend = GraphicsBackend::Vulkan;
    std::string backend_name;
    std::string adapter_name;
    std::string api_version;
    bool is_software = false;
    bool device_local_vram = true;
};

} // namespace matcad
