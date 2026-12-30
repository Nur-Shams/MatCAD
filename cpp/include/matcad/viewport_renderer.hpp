#pragma once

#include "matcad/d3d12_backend.hpp"
#include "matcad/rhi_backend.hpp"
#include "matcad/vulkan_backend.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace matcad {

/// Unified ViewportRenderer facade managing Vulkan 1.3 (primary) and DirectX 12 (Windows option)
/// with live runtime backend switching and PPM/PNG screenshot export.
class ViewportRenderer {
public:
    ViewportRenderer(
        uint32_t width,
        uint32_t height,
        GraphicsBackend requested = GraphicsBackend::Vulkan,
        const std::filesystem::path& shader_dir = {});

    static std::vector<GraphicsBackend> available_backends();
    static bool is_backend_available(GraphicsBackend backend);

    void switch_backend(GraphicsBackend requested);

    BackendInfo info() const { return backend_->info(); }
    uint32_t width() const { return backend_->width(); }
    uint32_t height() const { return backend_->height(); }
    void resize(uint32_t w, uint32_t h) { backend_->resize(w, h); }
    void clear_scene_cache() { backend_->clear_scene_cache(); }

    void set_selection_overlay(
        const std::vector<OverlayVertex>& triangles,
        const std::vector<OverlayVertex>& lines) {
        backend_->set_selection_overlay(triangles, lines);
    }

    void sync_scene(Scene& scene, const FalloffCallback& falloff_fn = {}) {
        backend_->sync_scene(scene, falloff_fn);
    }

    RenderStats render_scene(
        const Scene& scene,
        std::optional<InstanceId> selected_instance,
        const RenderGraphConfig& cfg) {
        return backend_->render_scene(scene, selected_instance, cfg);
    }

    const uint8_t* readback_rgba() const { return backend_->readback_rgba(); }
    bool attach_native_surface(int pane_id, uint64_t native_handle, uint32_t w, uint32_t h) {
        return backend_->attach_native_surface(pane_id, native_handle, w, h);
    }
    void detach_native_surface(int pane_id) { backend_->detach_native_surface(pane_id); }
    bool has_native_surface(int pane_id) const { return backend_->has_native_surface(pane_id); }
    RenderStats render_scene_to_surface(
        int pane_id,
        const Scene& scene,
        std::optional<InstanceId> selected_instance,
        const RenderGraphConfig& cfg) {
        return backend_->render_scene_to_surface(pane_id, scene, selected_instance, cfg);
    }
    void save_ppm(const std::filesystem::path& path) const;

private:
    std::unique_ptr<IViewportBackend> create_backend(
        GraphicsBackend requested, uint32_t width, uint32_t height) const;

    std::filesystem::path shader_dir_;
    std::unique_ptr<IViewportBackend> backend_;
};

} // namespace matcad
