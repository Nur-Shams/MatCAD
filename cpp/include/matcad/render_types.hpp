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
};

struct alignas(16) MaterialUniforms {
    std::array<float, 4> base_color{0.62f, 0.65f, 0.70f, 1.0f};
    std::array<float, 4> params{0.05f, 0.42f, 0.0f, 0.0f};
    std::array<float, 4> emissive{0.0f, 0.0f, 0.0f, 0.0f};
};

struct alignas(16) TonemapParams {
    float encode_srgb = 1.0f;
    float pad[3] = {0.0f, 0.0f, 0.0f};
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
};

struct BackendInfo {
    GraphicsBackend backend = GraphicsBackend::Vulkan;
    std::string backend_name;
    std::string adapter_name;
    std::string api_version;
    bool is_software = false;
};

} // namespace matcad
