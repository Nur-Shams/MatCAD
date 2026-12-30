#pragma once

#include "matcad/rhi_backend.hpp"

#include <filesystem>
#include <memory>

namespace matcad {

/// Native Vulkan 1.3 viewport backend (HDR R16G16B16A16F + Depth Prepass + Instanced PBR/Clay + Wireframe + Grid + ACES Tonemap).
class VulkanBackend final : public IViewportBackend {
public:
    VulkanBackend(uint32_t width, uint32_t height, const std::filesystem::path& shader_dir);
    ~VulkanBackend() override;

    VulkanBackend(const VulkanBackend&) = delete;
    VulkanBackend& operator=(const VulkanBackend&) = delete;

    static bool is_available();

    BackendInfo info() const override;
    uint32_t width() const override;
    uint32_t height() const override;
    void resize(uint32_t width, uint32_t height) override;
    void clear_scene_cache() override;
    void set_selection_overlay(
        const std::vector<OverlayVertex>& triangles,
        const std::vector<OverlayVertex>& lines) override;
    void sync_scene(Scene& scene, const FalloffCallback& falloff_fn) override;
    RenderStats render_scene(
        const Scene& scene,
        std::optional<InstanceId> selected_instance,
        const RenderGraphConfig& cfg) override;
    const uint8_t* readback_rgba() const override;
    bool attach_native_surface(int pane_id, uint64_t native_handle, uint32_t w, uint32_t h) override;
    void detach_native_surface(int pane_id) override;
    bool has_native_surface(int pane_id) const override;
    RenderStats render_scene_to_surface(
        int pane_id,
        const Scene& scene,
        std::optional<InstanceId> selected_instance,
        const RenderGraphConfig& cfg) override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace matcad
