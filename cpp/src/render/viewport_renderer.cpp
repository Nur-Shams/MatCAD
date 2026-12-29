#include "matcad/viewport_renderer.hpp"

#include <fstream>
#include <stdexcept>

namespace matcad {

const char* graphics_backend_name(GraphicsBackend backend) {
    switch (backend) {
        case GraphicsBackend::Auto: return "Auto";
        case GraphicsBackend::Vulkan: return "Vulkan";
        case GraphicsBackend::DirectX12: return "DirectX 12";
    }
    return "Vulkan";
}

namespace {

std::filesystem::path resolve_shader_root(const std::filesystem::path& explicit_dir) {
    if (!explicit_dir.empty() && std::filesystem::exists(explicit_dir)) {
        return explicit_dir;
    }
    std::vector<std::filesystem::path> candidates = {
        std::filesystem::current_path() / "build" / "shaders",
        std::filesystem::current_path() / "shaders",
#ifdef MATCAD_SHADER_DIR
        std::filesystem::path(MATCAD_SHADER_DIR),
#endif
    };
    for (const auto& c : candidates) {
        if (std::filesystem::exists(c)) return c;
    }
    return explicit_dir;
}

} // namespace

ViewportRenderer::ViewportRenderer(
    uint32_t width,
    uint32_t height,
    GraphicsBackend requested,
    const std::filesystem::path& shader_dir)
    : shader_dir_(resolve_shader_root(shader_dir)) {
    backend_ = create_backend(requested, width, height);
}

std::vector<GraphicsBackend> ViewportRenderer::available_backends() {
    std::vector<GraphicsBackend> out;
    if (VulkanBackend::is_available()) out.push_back(GraphicsBackend::Vulkan);
    if (D3D12Backend::is_available()) out.push_back(GraphicsBackend::DirectX12);
    return out;
}

bool ViewportRenderer::is_backend_available(GraphicsBackend backend) {
    switch (backend) {
        case GraphicsBackend::Vulkan: return VulkanBackend::is_available();
        case GraphicsBackend::DirectX12: return D3D12Backend::is_available();
        case GraphicsBackend::Auto: return VulkanBackend::is_available() || D3D12Backend::is_available();
    }
    return false;
}

std::unique_ptr<IViewportBackend> ViewportRenderer::create_backend(
    GraphicsBackend requested, uint32_t width, uint32_t height) const {
    auto spv_dir = shader_dir_ / "spv";
    if (!std::filesystem::exists(spv_dir)) spv_dir = shader_dir_;

    auto hlsl_dir = shader_dir_ / "hlsl";
    if (!std::filesystem::exists(hlsl_dir)) {
        auto parent_hlsl = shader_dir_.parent_path() / "shaders" / "hlsl";
        if (std::filesystem::exists(parent_hlsl)) hlsl_dir = parent_hlsl;
    }

    if (requested == GraphicsBackend::Vulkan) {
        return std::make_unique<VulkanBackend>(width, height, spv_dir);
    }
    if (requested == GraphicsBackend::DirectX12) {
        return std::make_unique<D3D12Backend>(width, height, hlsl_dir);
    }

    // Auto: prefer Vulkan (primary cross-platform backend), fall back to DirectX 12 on Windows.
    if (VulkanBackend::is_available()) {
        return std::make_unique<VulkanBackend>(width, height, spv_dir);
    }
    if (D3D12Backend::is_available()) {
        return std::make_unique<D3D12Backend>(width, height, hlsl_dir);
    }
    throw std::runtime_error("No supported Vulkan or DirectX 12 GPU backend available");
}

void ViewportRenderer::switch_backend(GraphicsBackend requested) {
    uint32_t w = backend_ ? backend_->width() : 1280;
    uint32_t h = backend_ ? backend_->height() : 720;
    auto next = create_backend(requested, w, h);
    backend_ = std::move(next);
}

void ViewportRenderer::save_ppm(const std::filesystem::path& path) const {
    const uint8_t* rgba = readback_rgba();
    if (!rgba) throw std::runtime_error("No rendered framebuffer available to save");
    uint32_t w = width();
    uint32_t h = height();
    std::ofstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Failed to open PPM file for writing: " + path.string());
    f << "P6\n" << w << ' ' << h << "\n255\n";
    std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        rgb[i * 3 + 0] = rgba[i * 4 + 0];
        rgb[i * 3 + 1] = rgba[i * 4 + 1];
        rgb[i * 3 + 2] = rgba[i * 4 + 2];
    }
    f.write(reinterpret_cast<const char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
}

} // namespace matcad
