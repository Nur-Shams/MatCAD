#include "matcad/bvh.hpp"
#include "matcad/io.hpp"
#include "matcad/math.hpp"
#include "matcad/mesh.hpp"
#include "matcad/ops.hpp"
#include "matcad/scene.hpp"
#include "matcad/viewport_renderer.hpp"

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

namespace py = pybind11;
using namespace matcad;

namespace {

GraphicsBackend parse_backend(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "vulkan" || lower == "vk") return GraphicsBackend::Vulkan;
    if (lower == "dx12" || lower == "directx" || lower == "directx12" || lower == "d3d12") {
        return GraphicsBackend::DirectX12;
    }
    return GraphicsBackend::Auto;
}

ScenePreset parse_preset(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "cube" || lower == "starter") return ScenePreset::StarterCube;
    if (lower == "100x" || lower == "100") return ScenePreset::InstancedGrid100;
    if (lower == "1m") return ScenePreset::StressTest1M;
    if (lower == "10m") return ScenePreset::StressTest10M;
    return ScenePreset::StudioShowcase;
}

ShadingMode parse_shading(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "clay") return ShadingMode::Clay;
    if (lower == "shaded_wire" || lower == "shaded+wire" || lower == "shaded_wireframe") {
        return ShadingMode::ShadedWireframe;
    }
    if (lower == "wire" || lower == "wireframe") return ShadingMode::Wireframe;
    return ShadingMode::Pbr;
}

std::string shading_to_str(ShadingMode m) {
    switch (m) {
        case ShadingMode::Pbr: return "pbr";
        case ShadingMode::Clay: return "clay";
        case ShadingMode::ShadedWireframe: return "shaded_wire";
        case ShadingMode::Wireframe: return "wireframe";
    }
    return "pbr";
}

SelectionMode parse_sel_mode(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "vertex" || lower == "vert") return SelectionMode::Vertex;
    if (lower == "edge") return SelectionMode::Edge;
    if (lower == "item" || lower == "object") return SelectionMode::Item;
    return SelectionMode::Polygon;
}

ActionCenter parse_action_center(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "selection") return ActionCenter::Selection;
    if (lower == "element") return ActionCenter::Element;
    if (lower == "origin") return ActionCenter::Origin;
    if (lower == "local") return ActionCenter::Local;
    if (lower == "pivot") return ActionCenter::Pivot;
    if (lower == "screen") return ActionCenter::Screen;
    return ActionCenter::Automatic;
}

FalloffKind parse_falloff_kind(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "linear") return FalloffKind::Linear;
    if (lower == "radial") return FalloffKind::Radial;
    return FalloffKind::None;
}

CameraViewType parse_view_type(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "top") return CameraViewType::Top;
    if (lower == "bottom") return CameraViewType::Bottom;
    if (lower == "front") return CameraViewType::Front;
    if (lower == "back") return CameraViewType::Back;
    if (lower == "right") return CameraViewType::Right;
    if (lower == "left") return CameraViewType::Left;
    return CameraViewType::Perspective;
}

std::string view_type_to_str(CameraViewType t) {
    switch (t) {
        case CameraViewType::Perspective: return "perspective";
        case CameraViewType::Top: return "top";
        case CameraViewType::Bottom: return "bottom";
        case CameraViewType::Front: return "front";
        case CameraViewType::Back: return "back";
        case CameraViewType::Right: return "right";
        case CameraViewType::Left: return "left";
    }
    return "perspective";
}

struct ViewportPaneState {
    OrbitCamera camera;
    ShadingMode shading = ShadingMode::Pbr;
    bool show_grid = true;
};

py::dict stats_to_dict(const RenderStats& s) {
    py::dict d;
    d["triangles_total"] = s.triangles_total;
    d["triangles"] = s.triangles;
    d["total_instances"] = s.total_instances;
    d["visible_instances"] = s.visible_instances;
    d["culled_instances"] = s.culled_instances;
    d["draw_calls"] = s.draw_calls;
    d["full_uploads"] = s.full_uploads;
    d["partial_uploads"] = s.partial_uploads;
    d["dirty_chunks_uploaded"] = s.dirty_chunks_uploaded;
    d["dirty_bytes_uploaded"] = s.dirty_bytes_uploaded;
    d["shading_mode"] = shading_to_str(s.shading_mode);
    d["cpu_prep_ms"] = s.cpu_prep_ms;
    d["frame_time_ms"] = s.frame_time_ms;
    return d;
}

class EngineSession {
public:
    EngineSession(uint32_t width, uint32_t height,
                  const std::string& backend = "vulkan",
                  const std::string& shader_dir = "")
        : renderer_(width, height, parse_backend(backend), shader_dir) {
        load_preset("studio");
    }

    py::dict backend_info() const {
        auto bi = renderer_.info();
        py::dict d;
        d["backend"] = (bi.backend == GraphicsBackend::DirectX12) ? "dx12" : "vulkan";
        d["backend_name"] = bi.backend_name;
        d["adapter_name"] = bi.adapter_name;
        d["api_version"] = bi.api_version;
        d["is_software"] = bi.is_software;
        d["device_local_vram"] = bi.device_local_vram;
        return d;
    }

    static std::vector<std::string> available_backends() {
        std::vector<std::string> out;
        for (auto b : ViewportRenderer::available_backends()) {
            out.push_back(b == GraphicsBackend::DirectX12 ? "dx12" : "vulkan");
        }
        return out;
    }

    void switch_backend(const std::string& name) {
        renderer_.switch_backend(parse_backend(name));
        falloff_dirty_ = true;
        overlay_dirty_ = true;
    }

    void resize(uint32_t w, uint32_t h) {
        renderer_.resize(w, h);
    }

    void load_preset(const std::string& name) {
        preset_ = parse_preset(name);
        scene_ = Scene::from_preset(preset_);
        auto inst_keys = scene_.instances.keys();
        selected_instance_ = inst_keys.empty() ? std::nullopt : std::optional<InstanceId>(inst_keys[0]);
        mesh_selection_.clear();
        undo_stack_.clear();
        blas_cache_.clear();
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        renderer_.clear_scene_cache();
        reset_panes();
    }

    uint64_t add_primitive(const std::string& kind) {
        std::string lower = kind;
        std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
        HalfEdgeMesh mesh;
        std::string label;
        PbrMaterial mat;
        Transform xform = Transform::identity();

        float offset_x = static_cast<float>((scene_.instances.size() % 5) * 1.4f - 2.0f);
        if (lower == "sphere") {
            mesh = HalfEdgeMesh::uv_sphere(0.6f, 32, 20);
            label = "UV Sphere";
            mat.base_color = {0.74f, 0.78f, 0.84f, 1.0f};
            mat.metallic = 0.75f;
            mat.roughness = 0.25f;
            xform.translation = {offset_x, 0.6f, 0.0f};
        } else if (lower == "torus") {
            mesh = HalfEdgeMesh::torus(0.6f, 0.2f, 32, 18);
            label = "Torus";
            mat.base_color = {0.88f, 0.46f, 0.16f, 1.0f};
            mat.metallic = 0.15f;
            mat.roughness = 0.34f;
            xform.translation = {offset_x, 0.6f, 0.0f};
        } else if (lower == "cylinder") {
            mesh = HalfEdgeMesh::cylinder(0.45f, 1.1f, 24);
            label = "N-gon Cylinder";
            mat.base_color = {0.18f, 0.56f, 0.68f, 1.0f};
            mat.metallic = 0.35f;
            mat.roughness = 0.30f;
            xform.translation = {offset_x, 0.55f, 0.0f};
        } else if (lower == "plane") {
            mesh = HalfEdgeMesh::plane_grid(3.0f, 8, 8);
            label = "Quad Plane";
            mat.base_color = {0.55f, 0.58f, 0.62f, 1.0f};
            mat.metallic = 0.0f;
            mat.roughness = 0.60f;
            xform.translation = {offset_x, 0.02f, 0.0f};
        } else {
            mesh = HalfEdgeMesh::unit_cube(0.5f);
            label = "Cube";
            mat.base_color = {0.62f, 0.66f, 0.72f, 1.0f};
            mat.metallic = 0.08f;
            mat.roughness = 0.45f;
            xform.translation = {offset_x, 0.5f, 0.0f};
        }

        InstanceId id = scene_.add_primitive(label + "_" + std::to_string(scene_.instances.size() + 1),
                                             std::move(mesh), mat, xform);
        selected_instance_ = id;
        mesh_selection_.clear();
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        return id.raw();
    }

    py::list list_items() const {
        py::list out;
        scene_.instances.for_each([&](InstanceId id, const SceneInstance& inst) {
            py::dict d;
            d["id"] = id.raw();
            d["name"] = inst.name;
            d["visible"] = inst.visible;
            d["selected"] = selected_instance_.has_value() && (*selected_instance_ == id);
            if (const HalfEdgeMesh* m = scene_.meshes.get(inst.mesh)) {
                d["verts"] = m->vertices.size();
                d["edges"] = m->edges.size();
                d["faces"] = m->faces.size();
                d["tris"] = m->triangle_count();
            } else {
                d["verts"] = 0; d["edges"] = 0; d["faces"] = 0; d["tris"] = 0;
            }
            d["position"] = inst.transform.translation.to_array();
            d["scale"] = inst.transform.scale.to_array();
            if (const PbrMaterial* mat = scene_.materials.get(inst.material)) {
                d["base_color"] = mat->base_color;
                d["metallic"] = mat->metallic;
                d["roughness"] = mat->roughness;
            }
            out.append(std::move(d));
        });
        return out;
    }

    std::optional<uint64_t> selected_item_id() const {
        if (selected_instance_) return selected_instance_->raw();
        return std::nullopt;
    }

    void select_item(uint64_t raw_id) {
        InstanceId id = InstanceId::from_raw(raw_id);
        if (scene_.instances.contains(id)) {
            if (!selected_instance_ || *selected_instance_ != id) {
                selected_instance_ = id;
                mesh_selection_.clear();
                falloff_dirty_ = true;
                overlay_dirty_ = true;
            }
        }
    }

    void set_item_visible(uint64_t raw_id, bool visible) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            inst->visible = visible;
            tlas_dirty_ = true;
        }
    }

    void set_item_position(uint64_t raw_id, float x, float y, float z) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            inst->transform.translation = {x, y, z};
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
        }
    }

    void set_item_scale(uint64_t raw_id, float sx, float sy, float sz) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            inst->transform.scale = {std::max(sx, 0.01f), std::max(sy, 0.01f), std::max(sz, 0.01f)};
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
        }
    }

    void set_item_material(uint64_t raw_id, float r, float g, float b, float metallic, float roughness) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            if (PbrMaterial* mat = scene_.materials.get(inst->material)) {
                mat->base_color = {r, g, b, 1.0f};
                mat->metallic = std::clamp(metallic, 0.0f, 1.0f);
                mat->roughness = std::clamp(roughness, 0.04f, 1.0f);
            }
        }
    }

    ViewportPaneState& pane_ref(int pane_id) {
        size_t idx = static_cast<size_t>(std::clamp(pane_id, 0, 3));
        return panes_[idx];
    }

    const ViewportPaneState& pane_ref(int pane_id) const {
        size_t idx = static_cast<size_t>(std::clamp(pane_id, 0, 3));
        return panes_[idx];
    }

    void camera_orbit(float dx, float dy) { pane_camera_orbit(0, dx, dy); }
    void camera_pan(float dx, float dy) { pane_camera_pan(0, dx, dy); }
    void camera_zoom(float delta) { pane_camera_zoom(0, delta); }

    void pane_camera_orbit(int pane_id, float dx, float dy) {
        auto& p = pane_ref(pane_id);
        p.camera.orbit(dx, dy);
        if (pane_id == 0) scene_.camera = p.camera;
    }
    void pane_camera_pan(int pane_id, float dx, float dy) {
        auto& p = pane_ref(pane_id);
        p.camera.pan(dx, dy);
        if (pane_id == 0) scene_.camera = p.camera;
    }
    void pane_camera_zoom(int pane_id, float delta) {
        auto& p = pane_ref(pane_id);
        p.camera.zoom(delta);
        if (pane_id == 0) scene_.camera = p.camera;
    }

    void set_pane_view(int pane_id, const std::string& view_name) {
        auto& p = pane_ref(pane_id);
        p.camera.set_view_type(parse_view_type(view_name));
        if (pane_id == 0) scene_.camera = p.camera;
    }

    std::string get_pane_view(int pane_id) const {
        return view_type_to_str(pane_ref(pane_id).camera.view_type);
    }

    void set_pane_shading(int pane_id, const std::string& mode) {
        auto& p = pane_ref(pane_id);
        p.shading = parse_shading(mode);
        if (pane_id == 0) scene_.shading_mode = p.shading;
    }

    std::string get_pane_shading(int pane_id) const {
        return shading_to_str(pane_ref(pane_id).shading);
    }

    void set_pane_grid(int pane_id, bool show) {
        pane_ref(pane_id).show_grid = show;
        if (pane_id == 0) render_cfg_.show_grid = show;
    }

    bool get_pane_grid(int pane_id) const {
        return pane_ref(pane_id).show_grid;
    }

    void frame_scene() { pane_frame_scene(0); }

    void pane_frame_scene(int pane_id) {
        Aabb b = scene_.visible_bounds();
        if (!b.is_empty()) {
            auto& p = pane_ref(pane_id);
            p.camera.frame_bounds(b);
            if (pane_id == 0) scene_.camera = p.camera;
        }
    }

    void frame_selected() { pane_frame_selected(0); }

    void pane_frame_selected(int pane_id) {
        if (selected_instance_) {
            if (const SceneInstance* inst = scene_.instances.get(*selected_instance_)) {
                if (const HalfEdgeMesh* m = scene_.meshes.get(inst->mesh)) {
                    auto& p = pane_ref(pane_id);
                    p.camera.frame_bounds(m->bounds().transform(inst->transform.to_matrix()));
                    if (pane_id == 0) scene_.camera = p.camera;
                    return;
                }
            }
        }
        pane_frame_scene(pane_id);
    }

    void set_shading_mode(const std::string& mode) { set_pane_shading(0, mode); }
    std::string get_shading_mode() const { return get_pane_shading(0); }

    void set_render_flags(bool show_grid, bool depth_prepass, bool frustum_culling,
                          bool show_heatmap, float exposure) {
        bool heat_changed = (render_cfg_.show_falloff_heatmap != show_heatmap);
        render_cfg_.show_grid = show_grid;
        panes_[0].show_grid = show_grid;
        render_cfg_.depth_prepass = depth_prepass;
        render_cfg_.frustum_culling = frustum_culling;
        render_cfg_.show_falloff_heatmap = show_heatmap;
        render_cfg_.exposure = std::clamp(exposure, 0.1f, 4.0f);
        if (heat_changed) falloff_dirty_ = true;
    }

    py::dict get_render_flags() const {
        py::dict d;
        d["show_grid"] = render_cfg_.show_grid;
        d["depth_prepass"] = render_cfg_.depth_prepass;
        d["frustum_culling"] = render_cfg_.frustum_culling;
        d["show_heatmap"] = render_cfg_.show_falloff_heatmap;
        d["exposure"] = render_cfg_.exposure;
        d["hdr_tonemap"] = render_cfg_.hdr_tonemap;
        return d;
    }

    void set_hdr_tonemap(bool enabled) { render_cfg_.hdr_tonemap = enabled; }
    bool get_hdr_tonemap() const { return render_cfg_.hdr_tonemap; }

    void set_grid_settings(bool infinite, float extent, float minor_spacing,
                           float major_spacing, float macro_spacing,
                           float fade_distance, float opacity, bool show_axes) {
        render_cfg_.grid.infinite = infinite;
        render_cfg_.grid.extent = std::clamp(extent, 1.0f, 500.0f);
        render_cfg_.grid.minor_spacing = std::clamp(minor_spacing, 0.01f, 100.0f);
        render_cfg_.grid.major_spacing = std::clamp(major_spacing, 0.05f, 500.0f);
        render_cfg_.grid.macro_spacing = std::clamp(macro_spacing, 0.5f, 1000.0f);
        render_cfg_.grid.fade_distance = std::clamp(fade_distance, 5.0f, 2000.0f);
        render_cfg_.grid.opacity = std::clamp(opacity, 0.05f, 1.0f);
        render_cfg_.grid.show_axes = show_axes;
    }

    py::dict get_grid_settings() const {
        py::dict d;
        d["infinite"] = render_cfg_.grid.infinite;
        d["extent"] = render_cfg_.grid.extent;
        d["minor_spacing"] = render_cfg_.grid.minor_spacing;
        d["major_spacing"] = render_cfg_.grid.major_spacing;
        d["macro_spacing"] = render_cfg_.grid.macro_spacing;
        d["fade_distance"] = render_cfg_.grid.fade_distance;
        d["opacity"] = render_cfg_.grid.opacity;
        d["show_axes"] = render_cfg_.grid.show_axes;
        return d;
    }

    void set_viewport_bg(float r, float g, float b) {
        render_cfg_.bg_color = {
            std::clamp(r, 0.0f, 1.0f),
            std::clamp(g, 0.0f, 1.0f),
            std::clamp(b, 0.0f, 1.0f),
            1.0f,
        };
    }

    std::array<float, 3> get_viewport_bg() const {
        return {render_cfg_.bg_color[0], render_cfg_.bg_color[1], render_cfg_.bg_color[2]};
    }

    void set_selection_mode(const std::string& mode) {
        tool_pipe_.selection_mode = parse_sel_mode(mode);
        overlay_dirty_ = true;
    }

    void set_action_center(const std::string& center) {
        tool_pipe_.action_center = parse_action_center(center);
    }

    void set_falloff(const std::string& kind, float radius) {
        falloff_kind_ = parse_falloff_kind(kind);
        radial_radius_ = std::clamp(radius, 0.1f, 10.0f);
        falloff_dirty_ = true;
    }

    void clear_component_selection() {
        mesh_selection_.clear();
        overlay_dirty_ = true;
    }

    py::dict selection_counts() const {
        py::dict d;
        d["vertices"] = mesh_selection_.vertices.size();
        d["edges"] = mesh_selection_.edges.size();
        d["faces"] = mesh_selection_.faces.size();
        return d;
    }

    py::dict pick_at(float ndc_x, float ndc_y, bool additive) {
        float aspect = static_cast<float>(renderer_.width()) / static_cast<float>(std::max(renderer_.height(), 1u));
        return pane_pick_at(0, ndc_x, ndc_y, aspect, additive);
    }

    py::dict pane_pick_at(int pane_id, float ndc_x, float ndc_y, float aspect, bool additive) {
        auto t0 = std::chrono::steady_clock::now();
        ensure_tlas();
        float safe_aspect = std::max(aspect, 0.05f);
        auto ray = pane_ref(pane_id).camera.screen_ray(ndc_x, ndc_y, safe_aspect);
        py::dict out;
        out["hit"] = false;
        out["pick_ms"] = 0.0f;
        out["item_name"] = "";

        if (!ray) return out;

        std::vector<RayHit> cands;
        tlas_.intersect_ray_candidates(*ray, 4000.0f, cands);

        float closest = 4000.0f;
        std::optional<PickHit> best;
        for (const auto& c : cands) {
            if (c.t >= closest) break;
            if (c.prim_id >= tlas_ids_.size()) continue;
            InstanceId inst_id = tlas_ids_[c.prim_id];
            const SceneInstance* inst = scene_.instances.get(inst_id);
            if (!inst) continue;
            const HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
            if (!mesh) continue;

            auto& [gen, blas, tri_faces] = ensure_blas(inst->mesh, *mesh);
            (void)gen;
            if (auto h = pick_instance_blas(*ray, inst_id, inst->mesh, *mesh,
                                            inst->transform.to_matrix(), blas, tri_faces, closest)) {
                closest = h->t;
                best = h;
            }
        }

        auto t1 = std::chrono::steady_clock::now();
        float pick_ms = std::chrono::duration<float, std::milli>(t1 - t0).count();
        out["pick_ms"] = pick_ms;

        if (!best) {
            if (!additive) {
                mesh_selection_.clear();
                overlay_dirty_ = true;
            }
            out["vertices"] = mesh_selection_.vertices.size();
            out["edges"] = mesh_selection_.edges.size();
            out["faces"] = mesh_selection_.faces.size();
            return out;
        }

        bool switched_item = !selected_instance_ || (*selected_instance_ != best->instance_id);
        selected_instance_ = best->instance_id;
        if (switched_item || !additive) {
            mesh_selection_.clear();
        }

        switch (tool_pipe_.selection_mode) {
            case SelectionMode::Vertex:
                if (best->vertex_id) mesh_selection_.vertices.insert(*best->vertex_id);
                break;
            case SelectionMode::Edge:
                if (best->edge_id) mesh_selection_.edges.insert(*best->edge_id);
                break;
            case SelectionMode::Polygon:
                if (best->face_id) mesh_selection_.faces.insert(*best->face_id);
                break;
            case SelectionMode::Item:
                break;
        }

        falloff_dirty_ = true;
        overlay_dirty_ = true;

        out["hit"] = true;
        out["item_id"] = best->instance_id.raw();
        if (const SceneInstance* inst = scene_.instances.get(best->instance_id)) {
            out["item_name"] = inst->name;
        }
        out["vertices"] = mesh_selection_.vertices.size();
        out["edges"] = mesh_selection_.edges.size();
        out["faces"] = mesh_selection_.faces.size();
        return out;
    }

    bool nudge_selection(float dx, float dy, float dz) {
        if (!selected_instance_) return false;
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return false;
        HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
        if (!mesh) return false;

        MeshSelection active_sel = mesh_selection_;
        if (active_sel.vertices.empty() && active_sel.edges.empty() && active_sel.faces.empty()) {
            for (VertexId v : mesh->vertices.keys()) active_sel.vertices.insert(v);
        }

        ToolPipe pipe = tool_pipe_;
        pipe.falloff = current_falloff_for_active();

        auto delta = translate_selection(*mesh, active_sel, pipe, {dx, dy, dz});
        if (!delta) return false;
        undo_stack_.push_applied(std::move(*delta));
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        return true;
    }

    bool undo() {
        if (!selected_instance_) return false;
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return false;
        HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
        if (!mesh) return false;
        if (undo_stack_.undo(*mesh)) {
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
            return true;
        }
        return false;
    }

    bool redo() {
        if (!selected_instance_) return false;
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return false;
        HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
        if (!mesh) return false;
        if (undo_stack_.redo(*mesh)) {
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
            return true;
        }
        return false;
    }

    size_t undo_depth() const { return undo_stack_.undo_depth(); }
    size_t redo_depth() const { return undo_stack_.redo_depth(); }

    uint64_t enqueue_import(const std::string& path) {
        return io_loader_.enqueue_import(path);
    }

    uint64_t enqueue_export_selected(const std::string& path) {
        if (!selected_instance_) throw std::runtime_error("No selected item to export");
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) throw std::runtime_error("Invalid selected item");
        const HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
        if (!mesh) throw std::runtime_error("Selected item has no mesh");
        return io_loader_.enqueue_export(path, *mesh);
    }

    size_t pending_io_count() const { return io_loader_.pending_count(); }

    py::list poll_io_events() {
        py::list out;
        for (auto& ev : io_loader_.poll_imports()) {
            py::dict d;
            d["kind"] = "import";
            d["path"] = ev.path.string();
            if (ev.mesh) {
                std::string name = ev.path.stem().string();
                size_t verts = ev.mesh->vertices.size();
                size_t faces = ev.mesh->faces.size();
                InstanceId id = scene_.add_imported_mesh(name, std::move(*ev.mesh));
                selected_instance_ = id;
                mesh_selection_.clear();
                tlas_dirty_ = true;
                falloff_dirty_ = true;
                overlay_dirty_ = true;
                frame_selected();
                d["ok"] = true;
                d["item_name"] = name;
                d["message"] = "Imported '" + name + "' (" + std::to_string(verts) + "v, " +
                               std::to_string(faces) + "f)";
            } else {
                d["ok"] = false;
                d["item_name"] = "";
                d["message"] = "Import failed: " + ev.error;
            }
            out.append(std::move(d));
        }
        for (auto& ev : io_loader_.poll_exports()) {
            py::dict d;
            d["kind"] = "export";
            d["path"] = ev.path.string();
            d["ok"] = ev.ok;
            d["item_name"] = "";
            d["message"] = ev.ok ? ("Exported " + ev.path.filename().string())
                                 : ("Export failed: " + ev.error);
            out.append(std::move(d));
        }
        return out;
    }

    py::tuple render_frame() {
        return render_pane(0, renderer_.width(), renderer_.height());
    }

    py::tuple render_pane(int pane_id, uint32_t width, uint32_t height) {
        uint32_t w = std::max(width, 1u);
        uint32_t h = std::max(height, 1u);
        if (renderer_.width() != w || renderer_.height() != h) {
            renderer_.resize(w, h);
        }

        auto& pane = pane_ref(pane_id);
        OrbitCamera prev_cam = scene_.camera;
        ShadingMode prev_shading = scene_.shading_mode;
        bool prev_grid = render_cfg_.show_grid;

        scene_.camera = pane.camera;
        scene_.shading_mode = pane.shading;
        render_cfg_.show_grid = pane.show_grid;

        if (overlay_dirty_ || !mesh_selection_.vertices.empty()) {
            overlay_dirty_ = false;
            rebuild_selection_overlay();
        }

        Mat4 active_world = Mat4::identity();
        if (selected_instance_) {
            if (const SceneInstance* inst = scene_.instances.get(*selected_instance_)) {
                active_world = inst->transform.to_matrix();
            }
        }
        ToolPipe snap = tool_pipe_;
        snap.falloff = current_falloff_for_active();
        bool do_falloff = falloff_dirty_;
        falloff_dirty_ = false;

        renderer_.sync_scene(scene_, [&](MeshId, const std::vector<std::array<float, 3>>& pos)
            -> std::optional<std::vector<float>> {
            if (!do_falloff) return std::nullopt;
            return compute_corner_falloff(pos, snap, active_world);
        });

        RenderStats stats = renderer_.render_scene(scene_, selected_instance_, render_cfg_);

        // Restore canonical primary-pane state on scene_
        if (pane_id != 0) {
            scene_.camera = prev_cam;
            scene_.shading_mode = prev_shading;
            render_cfg_.show_grid = prev_grid;
        }

        uint32_t rw = renderer_.width();
        uint32_t rh = renderer_.height();
        const uint8_t* ptr = renderer_.readback_rgba();
        py::memoryview mv = py::memoryview::from_memory(
            const_cast<uint8_t*>(ptr),
            static_cast<py::ssize_t>(rw) * static_cast<py::ssize_t>(rh) * 4,
            /*readonly=*/true);
        return py::make_tuple(std::move(mv), rw, rh, stats_to_dict(stats));
    }

    void save_screenshot_ppm(const std::string& path) const {
        renderer_.save_ppm(path);
    }

private:
    struct BlasEntry {
        uint64_t gen = 0;
        LinearBvh blas;
        std::vector<FaceId> tri_faces;
    };

    void reset_panes() {
        Aabb b = scene_.visible_bounds();
        panes_[0].camera = scene_.camera;
        panes_[0].shading = scene_.shading_mode;
        panes_[0].show_grid = render_cfg_.show_grid;

        const CameraViewType defaults[3] = {CameraViewType::Top, CameraViewType::Front, CameraViewType::Right};
        for (int i = 0; i < 3; ++i) {
            auto& p = panes_[static_cast<size_t>(i + 1)];
            p.camera = scene_.camera;
            p.camera.set_view_type(defaults[i]);
            if (!b.is_empty()) p.camera.frame_bounds(b);
            p.shading = ShadingMode::ShadedWireframe;
            p.show_grid = true;
        }
    }

    void ensure_tlas() {
        if (!tlas_dirty_) return;
        auto [t, ids] = scene_.build_tlas();
        tlas_ = std::move(t);
        tlas_ids_ = std::move(ids);
        tlas_dirty_ = false;
    }

    BlasEntry& ensure_blas(MeshId id, const HalfEdgeMesh& mesh) {
        auto it = blas_cache_.find(id);
        if (it != blas_cache_.end() && it->second.gen == mesh.generation) {
            return it->second;
        }
        RenderMeshData data = mesh.triangulate();
        BlasEntry entry;
        entry.gen = mesh.generation;
        entry.blas = LinearBvh::from_indexed(data.positions, data.indices);
        entry.tri_faces = std::move(data.triangle_faces);
        auto [ins, _] = blas_cache_.insert_or_assign(id, std::move(entry));
        return ins->second;
    }

    Falloff current_falloff_for_active() const {
        if (falloff_kind_ == FalloffKind::None) return Falloff::none();
        Vec3 center = Vec3::zero();
        if (selected_instance_) {
            if (const SceneInstance* inst = scene_.instances.get(*selected_instance_)) {
                if (const HalfEdgeMesh* m = scene_.meshes.get(inst->mesh)) {
                    center = m->bounds().transform(inst->transform.to_matrix()).center();
                }
            }
        }
        if (falloff_kind_ == FalloffKind::Linear) {
            return Falloff::linear(center + Vec3{0.0f, radial_radius_ * 0.5f, 0.0f},
                                   center - Vec3{0.0f, radial_radius_ * 0.5f, 0.0f});
        }
        return Falloff::radial(center, radial_radius_);
    }

    void rebuild_selection_overlay() {
        std::vector<OverlayVertex> tris;
        std::vector<OverlayVertex> lines;
        if (!selected_instance_) {
            renderer_.set_selection_overlay(tris, lines);
            return;
        }
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) {
            renderer_.set_selection_overlay(tris, lines);
            return;
        }
        const HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
        if (!mesh) {
            renderer_.set_selection_overlay(tris, lines);
            return;
        }
        Mat4 world = inst->transform.to_matrix();

        // Selected faces (Modo amber translucent fill + outline)
        const std::array<float, 4> face_col = {1.0f, 0.56f, 0.12f, 0.42f};
        const std::array<float, 4> edge_col = {1.0f, 0.68f, 0.16f, 0.96f};
        for (FaceId fid : mesh_selection_.faces) {
            auto verts = mesh->face_vertices(fid);
            if (verts.size() < 3) continue;
            Vec3 p0 = world.transform_point3(mesh->vertices[verts[0]].position);
            for (size_t i = 1; i + 1 < verts.size(); ++i) {
                Vec3 p1 = world.transform_point3(mesh->vertices[verts[i]].position);
                Vec3 p2 = world.transform_point3(mesh->vertices[verts[i + 1]].position);
                tris.push_back({{p0.x, p0.y, p0.z}, {face_col[0], face_col[1], face_col[2], face_col[3]}});
                tris.push_back({{p1.x, p1.y, p1.z}, {face_col[0], face_col[1], face_col[2], face_col[3]}});
                tris.push_back({{p2.x, p2.y, p2.z}, {face_col[0], face_col[1], face_col[2], face_col[3]}});
            }
            for (size_t i = 0; i < verts.size(); ++i) {
                Vec3 a = world.transform_point3(mesh->vertices[verts[i]].position);
                Vec3 b = world.transform_point3(mesh->vertices[verts[(i + 1) % verts.size()]].position);
                lines.push_back({{a.x, a.y, a.z}, {edge_col[0], edge_col[1], edge_col[2], edge_col[3]}});
                lines.push_back({{b.x, b.y, b.z}, {edge_col[0], edge_col[1], edge_col[2], edge_col[3]}});
            }
        }

        // Selected edges (bright cyan)
        const std::array<float, 4> sel_edge_col = {0.20f, 0.85f, 1.0f, 1.0f};
        for (EdgeId eid : mesh_selection_.edges) {
            if (auto pair = mesh->edge_vertices(eid)) {
                Vec3 a = world.transform_point3(mesh->vertices[pair->first].position);
                Vec3 b = world.transform_point3(mesh->vertices[pair->second].position);
                lines.push_back({{a.x, a.y, a.z}, {sel_edge_col[0], sel_edge_col[1], sel_edge_col[2], sel_edge_col[3]}});
                lines.push_back({{b.x, b.y, b.z}, {sel_edge_col[0], sel_edge_col[1], sel_edge_col[2], sel_edge_col[3]}});
            }
        }

        // Selected vertices (camera-facing diamond markers)
        const std::array<float, 4> vert_col = {1.0f, 0.85f, 0.18f, 1.0f};
        Vec3 cam_eye = scene_.camera.eye();
        Vec3 fwd = (scene_.camera.target - cam_eye).normalize_or_zero();
        Vec3 right = fwd.cross(scene_.camera.up_vector()).normalize_or_zero();
        Vec3 up = right.cross(fwd).normalize_or_zero();
        for (VertexId vid : mesh_selection_.vertices) {
            const Vertex* v = mesh->vertices.get(vid);
            if (!v) continue;
            Vec3 p = world.transform_point3(v->position);
            float sz = std::max(p.distance(cam_eye) * 0.012f, 0.015f);
            Vec3 a = p - right * sz;
            Vec3 b = p + up * sz;
            Vec3 c = p + right * sz;
            Vec3 d = p - up * sz;
            tris.push_back({{a.x, a.y, a.z}, {vert_col[0], vert_col[1], vert_col[2], vert_col[3]}});
            tris.push_back({{b.x, b.y, b.z}, {vert_col[0], vert_col[1], vert_col[2], vert_col[3]}});
            tris.push_back({{c.x, c.y, c.z}, {vert_col[0], vert_col[1], vert_col[2], vert_col[3]}});
            tris.push_back({{a.x, a.y, a.z}, {vert_col[0], vert_col[1], vert_col[2], vert_col[3]}});
            tris.push_back({{c.x, c.y, c.z}, {vert_col[0], vert_col[1], vert_col[2], vert_col[3]}});
            tris.push_back({{d.x, d.y, d.z}, {vert_col[0], vert_col[1], vert_col[2], vert_col[3]}});
        }

        renderer_.set_selection_overlay(tris, lines);
    }

    ViewportRenderer renderer_;
    Scene scene_;
    std::array<ViewportPaneState, 4> panes_{};
    ScenePreset preset_ = ScenePreset::StudioShowcase;
    RenderGraphConfig render_cfg_{};
    ToolPipe tool_pipe_{};
    FalloffKind falloff_kind_ = FalloffKind::Radial;
    float radial_radius_ = 1.4f;
    bool falloff_dirty_ = true;

    std::optional<InstanceId> selected_instance_;
    MeshSelection mesh_selection_;
    bool overlay_dirty_ = true;
    UndoStack undo_stack_;

    std::unordered_map<MeshId, BlasEntry> blas_cache_;
    Tlas tlas_;
    std::vector<InstanceId> tlas_ids_;
    bool tlas_dirty_ = true;

    AsyncMeshLoader io_loader_;
};

} // namespace

PYBIND11_MODULE(_matcad_core, m) {
    m.doc() = "MatCAD C++20 Core Engine (HalfEdgeMesh, LinearBVH, ToolPipe, OBJ/STL/glTF I/O, Vulkan 1.3 & DirectX 12 Renderer)";

    m.def("available_backends", &EngineSession::available_backends,
          "Returns list of available GPU graphics backends ('vulkan', 'dx12').");

    py::class_<EngineSession>(m, "EngineSession")
        .def(py::init<uint32_t, uint32_t, const std::string&, const std::string&>(),
             py::arg("width") = 1280,
             py::arg("height") = 720,
             py::arg("backend") = "vulkan",
             py::arg("shader_dir") = "")
        .def("backend_info", &EngineSession::backend_info)
        .def("switch_backend", &EngineSession::switch_backend)
        .def("resize", &EngineSession::resize)
        .def("load_preset", &EngineSession::load_preset)
        .def("add_primitive", &EngineSession::add_primitive)
        .def("list_items", &EngineSession::list_items)
        .def("selected_item_id", &EngineSession::selected_item_id)
        .def("select_item", &EngineSession::select_item)
        .def("set_item_visible", &EngineSession::set_item_visible)
        .def("set_item_position", &EngineSession::set_item_position)
        .def("set_item_scale", &EngineSession::set_item_scale)
        .def("set_item_material", &EngineSession::set_item_material)
        .def("camera_orbit", &EngineSession::camera_orbit)
        .def("camera_pan", &EngineSession::camera_pan)
        .def("camera_zoom", &EngineSession::camera_zoom)
        .def("frame_scene", &EngineSession::frame_scene)
        .def("frame_selected", &EngineSession::frame_selected)
        .def("pane_camera_orbit", &EngineSession::pane_camera_orbit)
        .def("pane_camera_pan", &EngineSession::pane_camera_pan)
        .def("pane_camera_zoom", &EngineSession::pane_camera_zoom)
        .def("pane_frame_scene", &EngineSession::pane_frame_scene)
        .def("pane_frame_selected", &EngineSession::pane_frame_selected)
        .def("set_pane_view", &EngineSession::set_pane_view)
        .def("get_pane_view", &EngineSession::get_pane_view)
        .def("set_pane_shading", &EngineSession::set_pane_shading)
        .def("get_pane_shading", &EngineSession::get_pane_shading)
        .def("set_pane_grid", &EngineSession::set_pane_grid)
        .def("get_pane_grid", &EngineSession::get_pane_grid)
        .def("set_shading_mode", &EngineSession::set_shading_mode)
        .def("get_shading_mode", &EngineSession::get_shading_mode)
        .def("set_render_flags", &EngineSession::set_render_flags)
        .def("get_render_flags", &EngineSession::get_render_flags)
        .def("set_hdr_tonemap", &EngineSession::set_hdr_tonemap)
        .def("get_hdr_tonemap", &EngineSession::get_hdr_tonemap)
        .def("set_grid_settings", &EngineSession::set_grid_settings)
        .def("get_grid_settings", &EngineSession::get_grid_settings)
        .def("set_viewport_bg", &EngineSession::set_viewport_bg)
        .def("get_viewport_bg", &EngineSession::get_viewport_bg)
        .def("set_selection_mode", &EngineSession::set_selection_mode)
        .def("set_action_center", &EngineSession::set_action_center)
        .def("set_falloff", &EngineSession::set_falloff)
        .def("clear_component_selection", &EngineSession::clear_component_selection)
        .def("selection_counts", &EngineSession::selection_counts)
        .def("pick_at", &EngineSession::pick_at,
             py::arg("ndc_x"), py::arg("ndc_y"), py::arg("additive") = false)
        .def("pane_pick_at", &EngineSession::pane_pick_at,
             py::arg("pane_id"), py::arg("ndc_x"), py::arg("ndc_y"),
             py::arg("aspect"), py::arg("additive") = false)
        .def("nudge_selection", &EngineSession::nudge_selection)
        .def("undo", &EngineSession::undo)
        .def("redo", &EngineSession::redo)
        .def("undo_depth", &EngineSession::undo_depth)
        .def("redo_depth", &EngineSession::redo_depth)
        .def("enqueue_import", &EngineSession::enqueue_import)
        .def("enqueue_export_selected", &EngineSession::enqueue_export_selected)
        .def("pending_io_count", &EngineSession::pending_io_count)
        .def("poll_io_events", &EngineSession::poll_io_events)
        .def("render_frame", &EngineSession::render_frame)
        .def("render_pane", &EngineSession::render_pane)
        .def("save_screenshot_ppm", &EngineSession::save_screenshot_ppm);
}
