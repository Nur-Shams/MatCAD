#pragma once

#include "matcad/render_types.hpp"
#include "matcad/scene.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace matcad {

using FalloffCallback = std::function<std::optional<std::vector<float>>(
    MeshId, const std::vector<std::array<float, 3>>&)>;

/// Abstract GPU viewport backend implemented by Vulkan 1.3 (primary) and DirectX 12 (Windows option).
class IViewportBackend {
public:
    virtual ~IViewportBackend() = default;

    virtual BackendInfo info() const = 0;
    virtual uint32_t width() const = 0;
    virtual uint32_t height() const = 0;
    virtual void resize(uint32_t width, uint32_t height) = 0;
    virtual void clear_scene_cache() = 0;

    virtual void set_selection_overlay(
        const std::vector<OverlayVertex>& triangles,
        const std::vector<OverlayVertex>& lines) = 0;

    virtual void sync_scene(Scene& scene, const FalloffCallback& falloff_fn) = 0;

    virtual RenderStats render_scene(
        const Scene& scene,
        std::optional<InstanceId> selected_instance,
        const RenderGraphConfig& cfg) = 0;

    /// Returns pointer to tightly packed RGBA8 framebuffer (`width * height * 4` bytes) from the last render.
    virtual const uint8_t* readback_rgba() const = 0;

    /// Direct native window swapchain presentation (HWND on Windows). Eliminates CPU/PCIe readback.
    virtual bool attach_native_surface(int /*pane_id*/, uint64_t /*native_handle*/, uint32_t /*w*/, uint32_t /*h*/) {
        return false;
    }
    virtual void detach_native_surface(int /*pane_id*/) {}
    virtual bool has_native_surface(int /*pane_id*/) const { return false; }
    virtual RenderStats render_scene_to_surface(
        int /*pane_id*/,
        const Scene& scene,
        std::optional<InstanceId> selected_instance,
        const RenderGraphConfig& cfg) {
        return render_scene(scene, selected_instance, cfg);
    }
};

} // namespace matcad
