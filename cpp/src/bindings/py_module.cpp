#include "matcad/bvh.hpp"
#include "matcad/gpu_overlay.hpp"
#include "matcad/io.hpp"
#include "matcad/math.hpp"
#include "matcad/mesh.hpp"
#include "matcad/modeling.hpp"
#include "matcad/ops.hpp"
#include "matcad/scene.hpp"
#include "matcad/viewport_renderer.hpp"

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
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
    if (lower == "solid" || lower == "blender_solid") return ShadingMode::Solid;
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
        case ShadingMode::Solid: return "solid";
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

std::string sel_mode_to_str(SelectionMode m) {
    switch (m) {
        case SelectionMode::Vertex: return "vertex";
        case SelectionMode::Edge: return "edge";
        case SelectionMode::Polygon: return "polygon";
        case SelectionMode::Item: return "item";
    }
    return "polygon";
}

SelectionOp parse_sel_op(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "add" || lower == "shift") return SelectionOp::Add;
    if (lower == "subtract" || lower == "sub" || lower == "ctrl") return SelectionOp::Subtract;
    return SelectionOp::Replace;
}

TransformToolMode parse_transform_tool(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "move" || lower == "translate") return TransformToolMode::Move;
    if (lower == "rotate") return TransformToolMode::Rotate;
    if (lower == "scale") return TransformToolMode::Scale;
    if (lower == "combined" || lower == "transform") return TransformToolMode::Combined;
    if (lower == "element_move" || lower == "element") return TransformToolMode::ElementMove;
    return TransformToolMode::None;
}

std::string transform_tool_to_str(TransformToolMode t) {
    switch (t) {
        case TransformToolMode::Move: return "move";
        case TransformToolMode::Rotate: return "rotate";
        case TransformToolMode::Scale: return "scale";
        case TransformToolMode::Combined: return "combined";
        case TransformToolMode::ElementMove: return "element_move";
        case TransformToolMode::None: return "none";
    }
    return "none";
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
    if (lower == "cylindrical") return FalloffKind::Cylindrical;
    if (lower == "soft" || lower == "soft_select") return FalloffKind::SoftSelect;
    return FalloffKind::None;
}

SymmetryAxis parse_symmetry(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "x") return SymmetryAxis::X;
    if (lower == "y") return SymmetryAxis::Y;
    if (lower == "z") return SymmetryAxis::Z;
    return SymmetryAxis::None;
}

SnapMode parse_snap(const std::string& name) {
    std::string lower = name;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
    if (lower == "grid") return SnapMode::Grid;
    if (lower == "vertex" || lower == "vert") return SnapMode::Vertex;
    if (lower == "midpoint" || lower == "mid") return SnapMode::Midpoint;
    return SnapMode::None;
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

// Project a 3D world point to screen pixels [0..w] x [0..h] (top-left origin, Qt convention).
std::optional<std::array<float, 2>> project_to_screen(
    const Vec3& p, const Mat4& vp, float width, float height) {
    Vec4 clip = vp * Vec4{p.x, p.y, p.z, 1.0f};
    if (clip.w <= 1.0e-5f) return std::nullopt;
    float nx = clip.x / clip.w;
    float ny = clip.y / clip.w;
    float sx = (nx * 0.5f + 0.5f) * width;
    float sy = (0.5f - ny * 0.5f) * height;
    return std::array<float, 2>{sx, sy};
}

// Closest parameter t on line (origin + t * dir) to a camera ray.
float ray_closest_param_on_axis(const Ray& ray, const Vec3& axis_origin, const Vec3& axis_dir) {
    Vec3 u = axis_dir.normalized();
    Vec3 v = ray.direction.normalized();
    Vec3 w0 = axis_origin - ray.origin;
    float a = u.dot(u);
    float b = u.dot(v);
    float c = v.dot(v);
    float d = u.dot(w0);
    float e = v.dot(w0);
    float denom = a * c - b * b;
    if (std::abs(denom) < 1.0e-6f) return 0.0f;
    return (b * e - c * d) / denom;
}

float param_float(const py::dict& d, const char* key, float def) {
    if (!d.contains(key)) return def;
    try { return py::cast<float>(d[key]); } catch (...) { return def; }
}

int param_int(const py::dict& d, const char* key, int def) {
    if (!d.contains(key)) return def;
    try { return py::cast<int>(d[key]); } catch (...) { return def; }
}

bool param_bool(const py::dict& d, const char* key, bool def) {
    if (!d.contains(key)) return def;
    try { return py::cast<bool>(d[key]); } catch (...) { return def; }
}

struct ViewportPaneState {
    OrbitCamera camera;
    ShadingMode shading = ShadingMode::Pbr;
    bool show_grid = true;
    bool use_local_bg = false;
    std::array<float, 3> local_bg_color{0.032f, 0.036f, 0.044f};
    bool use_local_grid = false;
    GridSettings local_grid{};
    bool use_local_display = false;
    ViewportDisplaySettings local_display{};
    bool use_local_exposure = false;
    float local_exposure = 1.0f;
    bool use_local_lighting = false;
    ViewportLightingSettings local_lighting{};
    bool render_preview_mode = false;
    PaneOverlayUiState overlay_ui{};
};

struct ActiveGizmoDrag {
    bool active = false;
    bool is_item_mode = false;
    std::string axis_name;
    GizmoFrame start_frame{};
    Vec3 drag_axis_vec = Vec3::unit_x();
    Plane drag_plane = Plane::world_xz();
    float start_axis_t = 0.0f;
    Vec3 start_plane_hit = Vec3::zero();
    float start_angle = 0.0f;
    Vec3 start_vec = Vec3::unit_x();
    float start_ndc_x = 0.0f;
    float start_ndc_y = 0.0f;

    // Snapshots for drift-free drag & clean 1-step Undo / Esc cancel
    MeshId mesh_id{};
    Mat4 mesh_world = Mat4::identity();
    Mat4 mesh_inv_world = Mat4::identity();
    std::vector<std::pair<VertexId, Vec3>> base_vertices;
    std::vector<std::pair<InstanceId, Transform>> base_instances;
    std::string last_readout;
};

struct ActiveInteractiveTool {
    bool active = false;
    std::string tool_id;
    std::string primary_key;
    std::string secondary_key;
    std::string wheel_key;
    float primary_scale = 1.0f;
    float secondary_scale = 1.0f;
    std::unordered_map<std::string, float> params;
    std::unordered_map<std::string, bool> bool_params;

    // Base snapshots (drift-free live evaluation & Esc cancel)
    bool is_primitive = false;
    bool is_duplicate_op = false;
    InstanceId target_instance{};
    MeshId target_mesh{};
    HalfEdgeMesh base_mesh;
    MeshSelection base_selection;
    std::vector<InstanceId> spawned_instances;
    std::vector<MeshId> spawned_meshes;

    // 3D Handle Anchor (world space)
    Vec3 handle_origin = Vec3::zero();
    Vec3 handle_normal = Vec3::unit_y();
    Vec3 handle_tangent = Vec3::unit_x();
    Vec3 handle_bitangent = Vec3::unit_z();
    bool has_angle_ring = false;

    // Drag state
    bool dragging = false;
    std::string drag_part; // "primary" | "secondary" | "haul"
    float start_ndc_x = 0.0f;
    float start_ndc_y = 0.0f;
    float start_axis_t = 0.0f;
    float start_primary_val = 0.0f;
    float start_secondary_val = 0.0f;
    std::string readout;
    std::string last_summary;
};

std::array<float, 3> parse_rgb_dict_field(const py::dict& d, const char* key, const std::array<float, 3>& def) {
    if (!d.contains(key)) return def;
    try {
        auto seq = py::cast<std::vector<float>>(d[key]);
        if (seq.size() >= 3) {
            return {std::clamp(seq[0], 0.0f, 1.0f),
                    std::clamp(seq[1], 0.0f, 1.0f),
                    std::clamp(seq[2], 0.0f, 1.0f)};
        }
    } catch (...) {}
    return def;
}

void apply_display_dict(const py::dict& d, ViewportDisplaySettings& out) {
    if (d.contains("vertex_point_size")) {
        out.vertex_point_size = std::clamp(param_float(d, "vertex_point_size", out.vertex_point_size), 2.0f, 18.0f);
    }
    if (d.contains("edge_thickness")) {
        out.edge_thickness = std::clamp(param_float(d, "edge_thickness", out.edge_thickness), 0.5f, 6.0f);
    }
    if (d.contains("edge_antialiasing")) {
        out.edge_antialiasing = param_bool(d, "edge_antialiasing", out.edge_antialiasing);
    }
    if (d.contains("override_shading_color")) {
        out.override_shading_color = param_bool(d, "override_shading_color", out.override_shading_color);
    }
    if (d.contains("show_selection_box")) {
        out.show_selection_box = param_bool(d, "show_selection_box", out.show_selection_box);
    }
    out.shading_color = parse_rgb_dict_field(d, "shading_color", out.shading_color);
    out.wire_color = parse_rgb_dict_field(d, "wire_color", out.wire_color);
    out.vertex_color = parse_rgb_dict_field(d, "vertex_color", out.vertex_color);
    out.selection_color = parse_rgb_dict_field(d, "selection_color", out.selection_color);
    out.selection_box_color = parse_rgb_dict_field(d, "selection_box_color", out.selection_box_color);
}

py::dict display_to_dict(const ViewportDisplaySettings& ds) {
    py::dict d;
    d["vertex_point_size"] = ds.vertex_point_size;
    d["edge_thickness"] = ds.edge_thickness;
    d["edge_antialiasing"] = ds.edge_antialiasing;
    d["override_shading_color"] = ds.override_shading_color;
    d["shading_color"] = ds.shading_color;
    d["wire_color"] = ds.wire_color;
    d["vertex_color"] = ds.vertex_color;
    d["selection_color"] = ds.selection_color;
    d["show_selection_box"] = ds.show_selection_box;
    d["selection_box_color"] = ds.selection_box_color;
    return d;
}

void apply_lighting_dict(const py::dict& d, ViewportLightingSettings& out) {
    if (d.contains("key_intensity")) {
        out.key_intensity = std::clamp(param_float(d, "key_intensity", out.key_intensity), 0.0f, 8.0f);
    }
    if (d.contains("ambient_strength")) {
        out.ambient_strength = std::clamp(param_float(d, "ambient_strength", out.ambient_strength), 0.0f, 2.5f);
    }
    if (d.contains("specular_strength")) {
        out.specular_strength = std::clamp(param_float(d, "specular_strength", out.specular_strength), 0.0f, 2.5f);
    }
    if (d.contains("ao_strength")) {
        out.ao_strength = std::clamp(param_float(d, "ao_strength", out.ao_strength), 0.0f, 2.5f);
    }
    if (d.contains("light_azimuth_deg")) {
        out.light_azimuth_deg = std::clamp(param_float(d, "light_azimuth_deg", out.light_azimuth_deg), -180.0f, 180.0f);
    }
    if (d.contains("light_elevation_deg")) {
        out.light_elevation_deg = std::clamp(param_float(d, "light_elevation_deg", out.light_elevation_deg), 5.0f, 89.0f);
    }
    out.key_color = parse_rgb_dict_field(d, "key_color", out.key_color);
}

py::dict lighting_to_dict(const ViewportLightingSettings& ls) {
    py::dict d;
    d["key_intensity"] = ls.key_intensity;
    d["ambient_strength"] = ls.ambient_strength;
    d["specular_strength"] = ls.specular_strength;
    d["ao_strength"] = ls.ao_strength;
    d["light_azimuth_deg"] = ls.light_azimuth_deg;
    d["light_elevation_deg"] = ls.light_elevation_deg;
    d["key_color"] = ls.key_color;
    return d;
}

float point_segment_dist_2d(float px, float py, float ax, float ay, float bx, float by) {
    float dx = bx - ax, dy = by - ay;
    float l2 = dx * dx + dy * dy;
    if (l2 <= 1.0e-5f) return std::hypot(px - ax, py - ay);
    float t = std::clamp(((px - ax) * dx + (py - ay) * dy) / l2, 0.0f, 1.0f);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

float pixel_world_size_at(const Vec3& p, const OrbitCamera& cam, float vp_h) {
    float h = std::max(vp_h, 1.0f);
    if (cam.orthographic) {
        float half_h = std::max(cam.distance * std::tan(cam.fov_y * 0.5f), 0.05f);
        return (2.0f * half_h) / h;
    }
    float dist = std::max(cam.eye().distance(p), 0.08f);
    return (2.0f * dist * std::tan(cam.fov_y * 0.5f)) / h;
}

inline OverlayVertex make_ov(const Vec3& p, const std::array<float, 4>& c) {
    return OverlayVertex{{p.x, p.y, p.z}, {c[0], c[1], c[2], c[3]}};
}

void append_thick_line(
    std::vector<OverlayVertex>& tris,
    const Vec3& a, const Vec3& b,
    float width_px, const std::array<float, 4>& col,
    const OrbitCamera& cam, float vp_h, float depth_pull = 0.0f,
    float max_pull = 1.0e9f) {
    Vec3 eye = cam.eye();
    Vec3 dir = b - a;
    if (dir.length_squared() < 1.0e-9f) return;
    Vec3 mid = (a + b) * 0.5f;
    Vec3 view_dir = cam.orthographic
                        ? (cam.target - eye).normalized()
                        : (mid - eye).normalized();
    Vec3 side = dir.cross(view_dir);
    float slen = side.length();
    if (slen < 1.0e-6f) return;
    side = side / slen;
    float half_w = 0.5f * std::max(width_px, 0.6f) * pixel_world_size_at(mid, cam, vp_h);
    float eff_pull = std::min(depth_pull, max_pull);
    Vec3 pull = -view_dir * eff_pull;
    Vec3 p0 = a + pull - side * half_w;
    Vec3 p1 = a + pull + side * half_w;
    Vec3 p2 = b + pull + side * half_w;
    Vec3 p3 = b + pull - side * half_w;
    tris.push_back(make_ov(p0, col));
    tris.push_back(make_ov(p1, col));
    tris.push_back(make_ov(p2, col));
    tris.push_back(make_ov(p0, col));
    tris.push_back(make_ov(p2, col));
    tris.push_back(make_ov(p3, col));
}

void append_vertex_dot(
    std::vector<OverlayVertex>& tris,
    const Vec3& p, float size_px,
    const std::array<float, 4>& fill_col,
    const std::array<float, 4>& border_col,
    const OrbitCamera& cam, float vp_h,
    float max_pull = 1.0e9f,
    bool draw_border = true) {
    Vec3 eye = cam.eye();
    Vec3 fwd = (cam.target - eye).normalized();
    Vec3 right = fwd.cross(cam.up_vector()).normalized();
    if (right.length_squared() < 0.1f) right = Vec3::unit_x();
    Vec3 up = right.cross(fwd).normalized();
    float pws = pixel_world_size_at(p, cam, vp_h);
    float hr = 0.5f * std::max(size_px, 1.5f) * pws;
    float bo = hr + 1.15f * pws;
    float pull_b = std::min(std::max(0.004f, 1.4f * pws), max_pull);
    float pull_f = std::min(std::max(0.006f, 2.0f * pws), max_pull * 1.18f);
    Vec3 bp = p - fwd * pull_b;
    Vec3 fp = p - fwd * pull_f;

    auto push_quad = [&](const Vec3& c, float h, const std::array<float, 4>& col) {
        Vec3 q0 = c - right * h - up * h;
        Vec3 q1 = c + right * h - up * h;
        Vec3 q2 = c + right * h + up * h;
        Vec3 q3 = c - right * h + up * h;
        tris.push_back(make_ov(q0, col));
        tris.push_back(make_ov(q1, col));
        tris.push_back(make_ov(q2, col));
        tris.push_back(make_ov(q0, col));
        tris.push_back(make_ov(q2, col));
        tris.push_back(make_ov(q3, col));
    };
    if (draw_border) {
        push_quad(bp, bo, border_col);
    }
    push_quad(fp, hr, fill_col);
}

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
        selected_instances_.clear();
        selected_instance_ = inst_keys.empty() ? std::nullopt : std::optional<InstanceId>(inst_keys[0]);
        if (selected_instance_) selected_instances_.insert(*selected_instance_);
        mesh_selection_.clear();
        selection_sets_.clear();
        subd_cages_.clear();
        undo_stack_.clear();
        blas_cache_.clear();
        drag_.active = false;
        active_tool_.active = false;
        active_tool_.dragging = false;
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
        } else if (lower == "cone") {
            mesh = make_cone(0.5f, 1.1f, 24);
            label = "Cone";
            mat.base_color = {0.72f, 0.62f, 0.46f, 1.0f};
            mat.metallic = 0.15f;
            mat.roughness = 0.38f;
            xform.translation = {offset_x, 0.55f, 0.0f};
        } else if (lower == "capsule") {
            mesh = make_capsule(0.35f, 1.2f, 24, 8);
            label = "Capsule";
            mat.base_color = {0.42f, 0.66f, 0.58f, 1.0f};
            mat.metallic = 0.25f;
            mat.roughness = 0.32f;
            xform.translation = {offset_x, 0.6f, 0.0f};
        } else if (lower == "pen") {
            mesh = make_pen_quad_strip({{-0.8f, 0.05f, 0.0f}, {0.0f, 0.05f, 0.4f}, {0.8f, 0.05f, 0.0f}}, 0.45f);
            label = "Pen Strip";
            mat.base_color = {0.66f, 0.68f, 0.74f, 1.0f};
            mat.metallic = 0.05f;
            mat.roughness = 0.48f;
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
        selected_instances_.clear();
        selected_instances_.insert(id);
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
            d["render_enabled"] = inst.render_enabled;
            d["collection_id"] = inst.collection_id;
            d["effective_visible"] = scene_.is_instance_viewport_visible(inst);
            d["selected"] = selected_instances_.count(id) > 0;
            d["active"] = selected_instance_.has_value() && (*selected_instance_ == id);
            if (const HalfEdgeMesh* m = scene_.meshes.get(inst.mesh)) {
                d["verts"] = m->vertices.size();
                d["edges"] = m->edges.size();
                d["faces"] = m->faces.size();
                d["tris"] = m->triangle_count();
            } else {
                d["verts"] = 0; d["edges"] = 0; d["faces"] = 0; d["tris"] = 0;
            }
            d["position"] = inst.transform.translation.to_array();
            Vec3 eul = inst.transform.rotation.to_euler_xyz();
            d["rotation_deg"] = std::array<float, 3>{to_degrees(eul.x), to_degrees(eul.y), to_degrees(eul.z)};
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

    void select_item(uint64_t raw_id, bool additive = false) {
        InstanceId id = InstanceId::from_raw(raw_id);
        if (!scene_.instances.contains(id)) return;
        if (!additive) {
            selected_instances_.clear();
        }
        selected_instances_.insert(id);
        if (!selected_instance_ || *selected_instance_ != id) {
            selected_instance_ = id;
            mesh_selection_.clear();
            falloff_dirty_ = true;
        }
        overlay_dirty_ = true;
    }

    void clear_item_selection() {
        selected_instances_.clear();
        overlay_dirty_ = true;
    }

    py::dict delete_items(const std::vector<uint64_t>& raw_ids) {
        if (active_tool_.active) {
            cancel_interactive_tool();
        }
        std::vector<DeletedInstanceEntry> entries;
        std::unordered_set<InstanceId> seen;
        py::list names;
        for (uint64_t raw_id : raw_ids) {
            InstanceId id = InstanceId::from_raw(raw_id);
            if (!seen.insert(id).second) continue;
            if (const SceneInstance* inst = scene_.instances.get(id)) {
                entries.push_back(DeletedInstanceEntry{id, *inst});
                names.append(inst->name);
            }
        }
        py::dict out;
        if (entries.empty()) {
            out["ok"] = false;
            out["deleted_count"] = 0;
            out["deleted_names"] = names;
            return out;
        }
        for (const auto& entry : entries) {
            scene_.instances.erase(entry.id);
            selected_instances_.erase(entry.id);
        }
        int deleted_count = static_cast<int>(entries.size());
        undo_stack_.push_instance_delete(InstanceDeleteDelta{std::move(entries)});
        if (!selected_instance_ || !scene_.instances.contains(*selected_instance_)) {
            mesh_selection_.clear();
            if (!selected_instances_.empty()) {
                selected_instance_ = *selected_instances_.begin();
            } else {
                selected_instance_.reset();
            }
        }
        blas_cache_.clear();
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        out["ok"] = true;
        out["deleted_count"] = deleted_count;
        out["deleted_names"] = names;
        return out;
    }

    py::dict delete_item(uint64_t raw_id) {
        return delete_items({raw_id});
    }

    py::dict delete_selected_items() {
        std::vector<uint64_t> ids;
        ids.reserve(selected_instances_.size());
        for (InstanceId id : selected_instances_) {
            ids.push_back(id.raw());
        }
        return delete_items(ids);
    }

    void set_item_visible(uint64_t raw_id, bool visible) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            inst->visible = visible;
            tlas_dirty_ = true;
            overlay_dirty_ = true;
        }
    }

    void set_item_render_enabled(uint64_t raw_id, bool enabled) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            inst->render_enabled = enabled;
        }
    }

    void set_item_collection(uint64_t raw_id, uint32_t collection_id) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            if (scene_.find_collection(collection_id)) {
                inst->collection_id = collection_id;
                tlas_dirty_ = true;
                overlay_dirty_ = true;
            }
        }
    }

    py::list list_collections() const {
        py::list out;
        for (const auto& c : scene_.collections) {
            py::dict d;
            d["id"] = c.id;
            d["name"] = c.name;
            d["active"] = c.active;
            d["visible"] = c.visible;
            d["render_enabled"] = c.render_enabled;
            out.append(std::move(d));
        }
        return out;
    }

    uint32_t create_collection(const std::string& name) {
        uint32_t id = scene_.add_collection(name);
        scene_.active_collection_id = id;
        return id;
    }

    void set_collection_active(uint32_t id, bool active) {
        if (SceneCollection* c = scene_.find_collection(id)) {
            c->active = active;
            tlas_dirty_ = true;
            overlay_dirty_ = true;
        }
    }

    void set_collection_visible(uint32_t id, bool visible) {
        if (SceneCollection* c = scene_.find_collection(id)) {
            c->visible = visible;
            tlas_dirty_ = true;
            overlay_dirty_ = true;
        }
    }

    void set_collection_render_enabled(uint32_t id, bool enabled) {
        if (SceneCollection* c = scene_.find_collection(id)) {
            c->render_enabled = enabled;
        }
    }

    py::list list_lights() const {
        py::list out;
        scene_.lights.for_each([&](LightId id, const SceneLight& l) {
            py::dict d;
            d["id"] = id.raw();
            d["name"] = l.name;
            d["collection_id"] = l.collection_id;
            d["visible"] = l.visible;
            d["render_enabled"] = l.render_enabled;
            d["intensity"] = l.intensity;
            d["color"] = l.color;
            out.append(std::move(d));
        });
        return out;
    }

    void set_light_visible(uint64_t raw_id, bool visible) {
        if (SceneLight* l = scene_.lights.get(LightId::from_raw(raw_id))) {
            l->visible = visible;
        }
    }

    void set_light_render_enabled(uint64_t raw_id, bool enabled) {
        if (SceneLight* l = scene_.lights.get(LightId::from_raw(raw_id))) {
            l->render_enabled = enabled;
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

    void set_item_rotation(uint64_t raw_id, float rx_deg, float ry_deg, float rz_deg) {
        if (SceneInstance* inst = scene_.instances.get(InstanceId::from_raw(raw_id))) {
            inst->transform.rotation = Quat::from_euler_xyz(
                to_radians(rx_deg), to_radians(ry_deg), to_radians(rz_deg));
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

    // ------------------------------------------------------------------
    // Multi-Viewport Camera, Shading & Grid Controls
    // ------------------------------------------------------------------
    ViewportPaneState& pane_ref(int pane_id) {
        return panes_[static_cast<size_t>(std::clamp(pane_id, 0, 3))];
    }

    const ViewportPaneState& pane_ref(int pane_id) const {
        return panes_[static_cast<size_t>(std::clamp(pane_id, 0, 3))];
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

    void set_global_display_settings(const py::dict& d) {
        apply_display_dict(d, render_cfg_.display);
        overlay_dirty_ = true;
    }

    py::dict get_global_display_settings() const {
        return display_to_dict(render_cfg_.display);
    }

    void set_global_lighting_settings(const py::dict& d) {
        apply_lighting_dict(d, render_cfg_.lighting);
    }

    py::dict get_global_lighting_settings() const {
        return lighting_to_dict(render_cfg_.lighting);
    }

    void set_pane_settings(int pane_id, const py::dict& d) {
        auto& p = pane_ref(pane_id);
        if (d.contains("use_local_bg")) p.use_local_bg = param_bool(d, "use_local_bg", p.use_local_bg);
        if (d.contains("bg_color")) p.local_bg_color = parse_rgb_dict_field(d, "bg_color", p.local_bg_color);
        if (d.contains("use_local_grid")) p.use_local_grid = param_bool(d, "use_local_grid", p.use_local_grid);
        if (d.contains("show_grid")) p.show_grid = param_bool(d, "show_grid", p.show_grid);
        if (d.contains("grid_infinite")) p.local_grid.infinite = param_bool(d, "grid_infinite", p.local_grid.infinite);
        if (d.contains("grid_extent")) p.local_grid.extent = std::clamp(param_float(d, "grid_extent", p.local_grid.extent), 1.0f, 500.0f);
        if (d.contains("grid_opacity")) p.local_grid.opacity = std::clamp(param_float(d, "grid_opacity", p.local_grid.opacity), 0.05f, 1.0f);
        if (d.contains("grid_show_axes")) p.local_grid.show_axes = param_bool(d, "grid_show_axes", p.local_grid.show_axes);
        if (d.contains("use_local_display")) p.use_local_display = param_bool(d, "use_local_display", p.use_local_display);
        if (d.contains("display")) {
            apply_display_dict(py::cast<py::dict>(d["display"]), p.local_display);
        } else {
            apply_display_dict(d, p.local_display);
        }
        if (d.contains("use_local_lighting")) p.use_local_lighting = param_bool(d, "use_local_lighting", p.use_local_lighting);
        if (d.contains("lighting")) {
            apply_lighting_dict(py::cast<py::dict>(d["lighting"]), p.local_lighting);
        } else {
            apply_lighting_dict(d, p.local_lighting);
        }
        if (d.contains("render_preview_mode")) p.render_preview_mode = param_bool(d, "render_preview_mode", p.render_preview_mode);
        if (d.contains("use_local_exposure")) p.use_local_exposure = param_bool(d, "use_local_exposure", p.use_local_exposure);
        if (d.contains("exposure")) p.local_exposure = std::clamp(param_float(d, "exposure", p.local_exposure), 0.1f, 4.0f);
        overlay_dirty_ = true;
    }

    py::dict get_pane_settings(int pane_id) const {
        const auto& p = pane_ref(pane_id);
        py::dict d;
        d["use_local_bg"] = p.use_local_bg;
        d["bg_color"] = p.use_local_bg ? p.local_bg_color
                                       : std::array<float, 3>{render_cfg_.bg_color[0], render_cfg_.bg_color[1], render_cfg_.bg_color[2]};
        d["use_local_grid"] = p.use_local_grid;
        d["show_grid"] = p.show_grid;
        const GridSettings& g = p.use_local_grid ? p.local_grid : render_cfg_.grid;
        d["grid_infinite"] = g.infinite;
        d["grid_extent"] = g.extent;
        d["grid_opacity"] = g.opacity;
        d["grid_show_axes"] = g.show_axes;
        d["use_local_display"] = p.use_local_display;
        const ViewportDisplaySettings& ds = p.use_local_display ? p.local_display : render_cfg_.display;
        d["vertex_point_size"] = ds.vertex_point_size;
        d["edge_thickness"] = ds.edge_thickness;
        d["edge_antialiasing"] = ds.edge_antialiasing;
        d["override_shading_color"] = ds.override_shading_color;
        d["shading_color"] = ds.shading_color;
        d["wire_color"] = ds.wire_color;
        d["vertex_color"] = ds.vertex_color;
        d["selection_color"] = ds.selection_color;
        d["show_selection_box"] = ds.show_selection_box;
        d["selection_box_color"] = ds.selection_box_color;
        d["use_local_lighting"] = p.use_local_lighting;
        const ViewportLightingSettings& ls = p.use_local_lighting ? p.local_lighting : render_cfg_.lighting;
        d["key_intensity"] = ls.key_intensity;
        d["ambient_strength"] = ls.ambient_strength;
        d["specular_strength"] = ls.specular_strength;
        d["ao_strength"] = ls.ao_strength;
        d["light_azimuth_deg"] = ls.light_azimuth_deg;
        d["light_elevation_deg"] = ls.light_elevation_deg;
        d["key_color"] = ls.key_color;
        d["render_preview_mode"] = p.render_preview_mode;
        d["use_local_exposure"] = p.use_local_exposure;
        d["exposure"] = p.use_local_exposure ? p.local_exposure : render_cfg_.exposure;
        return d;
    }

    void reset_pane_settings(int pane_id) {
        auto& p = pane_ref(pane_id);
        p.use_local_bg = false;
        p.use_local_grid = false;
        p.use_local_display = false;
        p.use_local_lighting = false;
        p.use_local_exposure = false;
        p.show_grid = render_cfg_.show_grid;
        overlay_dirty_ = true;
    }

    // ------------------------------------------------------------------
    // Tool Pipe: Selection Mode, Transform Tool, Action Center, Falloff, Symmetry, Snap, Workplane
    // ------------------------------------------------------------------
    void set_selection_mode(const std::string& mode) {
        tool_pipe_.selection_mode = parse_sel_mode(mode);
        overlay_dirty_ = true;
    }

    std::string get_selection_mode() const {
        return sel_mode_to_str(tool_pipe_.selection_mode);
    }

    void set_transform_tool(const std::string& tool) {
        transform_tool_ = parse_transform_tool(tool);
    }

    std::string get_transform_tool() const {
        return transform_tool_to_str(transform_tool_);
    }

    void set_action_center(const std::string& center) {
        tool_pipe_.action_center = parse_action_center(center);
    }

    void set_falloff(const std::string& kind, float radius) {
        falloff_kind_ = parse_falloff_kind(kind);
        radial_radius_ = std::clamp(radius, 0.1f, 10.0f);
        falloff_dirty_ = true;
    }

    void set_symmetry(const std::string& axis) {
        tool_pipe_.symmetry_axis = parse_symmetry(axis);
        tool_pipe_.symmetry_x = (tool_pipe_.symmetry_axis == SymmetryAxis::X);
    }

    void set_snapping(const std::string& mode, float step = 0.25f) {
        tool_pipe_.snap_mode = parse_snap(mode);
        tool_pipe_.snap_step = std::clamp(step, 0.01f, 10.0f);
    }

    std::string align_workplane_to_selection() {
        GizmoFrame gf = compute_gizmo_frame(scene_, selected_instances_, selected_instance_, mesh_selection_, tool_pipe_);
        if (!gf.visible) return "No selection to align Workplane";
        Vec3 n = gf.axis_y;
        if (selected_instance_ && !mesh_selection_.faces.empty()) {
            if (const SceneInstance* inst = scene_.instances.get(*selected_instance_)) {
                if (const HalfEdgeMesh* m = scene_.meshes.get(inst->mesh)) {
                    Mat4 w = inst->transform.to_matrix();
                    Vec3 avg = Vec3::zero();
                    for (FaceId fid : mesh_selection_.faces) avg += w.transform_vector3(m->face_normal(fid)).normalized();
                    if (avg.length_squared() > 1.0e-4f) n = avg.normalized();
                }
            }
        }
        if (auto pl = Plane::from_origin_normal(gf.origin, n)) {
            tool_pipe_.workplane = *pl;
            scene_.workplane = *pl;
            return "Workplane aligned to selection";
        }
        return "Failed to align Workplane";
    }

    std::string align_workplane_to_view(int pane_id) {
        const auto& cam = pane_ref(pane_id).camera;
        Vec3 n = (cam.eye() - cam.target).normalized();
        if (auto pl = Plane::from_origin_normal(cam.target, n)) {
            tool_pipe_.workplane = *pl;
            scene_.workplane = *pl;
            return "Workplane aligned to viewport camera";
        }
        return "Failed to align Workplane";
    }

    void reset_workplane() {
        tool_pipe_.workplane = Plane::world_xz();
        scene_.workplane = Plane::world_xz();
    }

    void save_workplane(const std::string& name) {
        if (name.empty()) return;
        for (auto& [k, pl] : scene_.saved_workplanes) {
            if (k == name) { pl = tool_pipe_.workplane; return; }
        }
        scene_.saved_workplanes.emplace_back(name, tool_pipe_.workplane);
    }

    bool restore_workplane(const std::string& name) {
        for (const auto& [k, pl] : scene_.saved_workplanes) {
            if (k == name) {
                tool_pipe_.workplane = pl;
                scene_.workplane = pl;
                return true;
            }
        }
        return false;
    }

    py::list list_workplanes() const {
        py::list out;
        for (const auto& [k, _] : scene_.saved_workplanes) out.append(k);
        return out;
    }

    // ------------------------------------------------------------------
    // Phase 2 Selection Toolset (Pick, Box, All, Invert, Grow, Shrink, Loop, Ring, Path, Boundary, Convert, Sets)
    // ------------------------------------------------------------------
    void clear_component_selection() {
        mesh_selection_.clear();
        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            selected_instances_.clear();
        }
        overlay_dirty_ = true;
    }

    py::dict selection_counts() const {
        py::dict d;
        d["vertices"] = mesh_selection_.vertices.size();
        d["edges"] = mesh_selection_.edges.size();
        d["faces"] = mesh_selection_.faces.size();
        d["items"] = selected_instances_.size();
        return d;
    }

    py::dict select_all() {
        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            selected_instances_.clear();
            for (InstanceId id : scene_.instances.keys()) selected_instances_.insert(id);
            if (!selected_instances_.empty() && !selected_instance_) {
                selected_instance_ = *selected_instances_.begin();
            }
        } else if (const HalfEdgeMesh* m = active_mesh()) {
            select_all_components(*m, tool_pipe_.selection_mode, mesh_selection_);
        }
        overlay_dirty_ = true;
        return selection_counts();
    }

    py::dict invert_selection() {
        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            std::unordered_set<InstanceId> next;
            for (InstanceId id : scene_.instances.keys()) {
                if (!selected_instances_.count(id)) next.insert(id);
            }
            selected_instances_ = std::move(next);
            selected_instance_ = selected_instances_.empty() ? std::nullopt : std::optional<InstanceId>(*selected_instances_.begin());
        } else if (const HalfEdgeMesh* m = active_mesh()) {
            invert_component_selection(*m, tool_pipe_.selection_mode, mesh_selection_);
        }
        overlay_dirty_ = true;
        return selection_counts();
    }

    py::dict grow_selection() {
        if (const HalfEdgeMesh* m = active_mesh()) {
            grow_component_selection(*m, tool_pipe_.selection_mode, mesh_selection_);
            overlay_dirty_ = true;
        }
        return selection_counts();
    }

    py::dict shrink_selection() {
        if (const HalfEdgeMesh* m = active_mesh()) {
            shrink_component_selection(*m, tool_pipe_.selection_mode, mesh_selection_);
            overlay_dirty_ = true;
        }
        return selection_counts();
    }

    py::dict select_connected() {
        if (const HalfEdgeMesh* m = active_mesh()) {
            select_connected_components(*m, tool_pipe_.selection_mode, mesh_selection_);
            overlay_dirty_ = true;
        }
        return selection_counts();
    }

    py::dict select_loop() {
        if (const HalfEdgeMesh* m = active_mesh()) {
            select_component_loop(*m, tool_pipe_.selection_mode, mesh_selection_);
            overlay_dirty_ = true;
        }
        return selection_counts();
    }

    py::dict select_ring() {
        if (const HalfEdgeMesh* m = active_mesh()) {
            if (tool_pipe_.selection_mode != SelectionMode::Edge && !mesh_selection_.faces.empty()) {
                convert_component_selection(*m, tool_pipe_.selection_mode, SelectionMode::Edge, mesh_selection_);
                tool_pipe_.selection_mode = SelectionMode::Edge;
            }
            select_edge_ring(*m, mesh_selection_);
            overlay_dirty_ = true;
        }
        return selection_counts();
    }

    py::dict select_between() {
        if (const HalfEdgeMesh* m = active_mesh()) {
            select_shortest_path(*m, tool_pipe_.selection_mode, mesh_selection_);
            overlay_dirty_ = true;
        }
        return selection_counts();
    }

    py::dict select_boundary() {
        if (const HalfEdgeMesh* m = active_mesh()) {
            select_boundary_components(*m, tool_pipe_.selection_mode, mesh_selection_);
            overlay_dirty_ = true;
        }
        return selection_counts();
    }

    py::dict convert_selection(const std::string& target_mode) {
        SelectionMode dst = parse_sel_mode(target_mode);
        if (dst != SelectionMode::Item) {
            if (const HalfEdgeMesh* m = active_mesh()) {
                convert_component_selection(*m, tool_pipe_.selection_mode, dst, mesh_selection_);
            }
        }
        tool_pipe_.selection_mode = dst;
        overlay_dirty_ = true;
        return selection_counts();
    }

    void save_selection_set(const std::string& name) {
        if (name.empty()) return;
        selection_sets_[name] = {tool_pipe_.selection_mode, mesh_selection_};
    }

    bool restore_selection_set(const std::string& name) {
        auto it = selection_sets_.find(name);
        if (it == selection_sets_.end()) return false;
        tool_pipe_.selection_mode = it->second.first;
        mesh_selection_ = it->second.second;
        overlay_dirty_ = true;
        return true;
    }

    bool delete_selection_set(const std::string& name) {
        return selection_sets_.erase(name) > 0;
    }

    py::list list_selection_sets() const {
        py::list out;
        for (const auto& [name, pair] : selection_sets_) {
            py::dict d;
            d["name"] = name;
            d["mode"] = sel_mode_to_str(pair.first);
            d["count"] = pair.second.vertices.size() + pair.second.edges.size() + pair.second.faces.size();
            out.append(std::move(d));
        }
        return out;
    }

    py::dict box_select(int pane_id, float ndc_x0, float ndc_y0, float ndc_x1, float ndc_y1,
                        float aspect, const std::string& op_str = "replace") {
        Vec2 mn{std::min(ndc_x0, ndc_x1), std::min(ndc_y0, ndc_y1)};
        Vec2 mx{std::max(ndc_x0, ndc_x1), std::max(ndc_y0, ndc_y1)};
        SelectionOp op = parse_sel_op(op_str);
        Mat4 vp = pane_ref(pane_id).camera.view_proj(std::max(aspect, 0.05f));

        size_t touched = 0;
        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            if (op == SelectionOp::Replace) selected_instances_.clear();
            scene_.instances.for_each([&](InstanceId id, const SceneInstance& inst) {
                if (!inst.visible) return;
                Vec3 center = inst.transform.translation;
                if (const HalfEdgeMesh* m = scene_.meshes.get(inst.mesh)) {
                    center = m->bounds().transform(inst.transform.to_matrix()).center();
                }
                Vec4 clip = vp * Vec4{center.x, center.y, center.z, 1.0f};
                if (clip.w <= 1.0e-5f) return;
                float nx = clip.x / clip.w, ny = clip.y / clip.w, nz = clip.z / clip.w;
                if (nz >= -0.001f && nz <= 1.001f && nx >= mn.x && nx <= mx.x && ny >= mn.y && ny <= mx.y) {
                    if (op == SelectionOp::Subtract) selected_instances_.erase(id);
                    else selected_instances_.insert(id);
                    ++touched;
                }
            });
            selected_instance_ = selected_instances_.empty() ? std::nullopt : std::optional<InstanceId>(*selected_instances_.begin());
        } else if (selected_instance_) {
            if (const SceneInstance* inst = scene_.instances.get(*selected_instance_)) {
                if (const HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh)) {
                    touched = box_select_components(
                        *mesh, inst->transform.to_matrix(), vp, mn, mx,
                        tool_pipe_.selection_mode, op, mesh_selection_);
                }
            }
        }
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        py::dict out = selection_counts();
        out["touched"] = touched;
        return out;
    }

    py::dict pick_at(float ndc_x, float ndc_y, bool additive) {
        return pane_pick_at(0, ndc_x, ndc_y,
                            static_cast<float>(renderer_.width()) / static_cast<float>(std::max(renderer_.height(), 1u)),
                            additive,
                            static_cast<float>(renderer_.width()),
                            static_cast<float>(renderer_.height()));
    }

    py::dict pane_pick_at(int pane_id, float ndc_x, float ndc_y, float aspect, bool additive,
                          float vp_w = 1280.0f, float vp_h = 720.0f) {
        auto t0 = std::chrono::steady_clock::now();
        ensure_tlas();
        float safe_aspect = std::max(aspect, 0.05f);
        float safe_w = std::max(vp_w, 1.0f);
        float safe_h = std::max(vp_h, 1.0f);
        const OrbitCamera& cam = pane_ref(pane_id).camera;
        auto ray = cam.screen_ray(ndc_x, ndc_y, safe_aspect);
        py::dict out;
        out["hit"] = false;
        out["pick_ms"] = 0.0f;
        out["item_name"] = "";

        if (!ray) return out;

        // Ensure there is an active mesh when in Vertex/Edge mode
        if ((tool_pipe_.selection_mode == SelectionMode::Vertex ||
             tool_pipe_.selection_mode == SelectionMode::Edge) &&
            !selected_instance_) {
            scene_.instances.for_each([&](InstanceId id, const SceneInstance& inst) {
                if (!selected_instance_ && scene_.is_instance_viewport_visible(inst)) {
                    selected_instance_ = id;
                    selected_instances_.insert(id);
                }
            });
        }

        const ViewportDisplaySettings& disp =
            pane_ref(pane_id).use_local_display ? pane_ref(pane_id).local_display : render_cfg_.display;

        // --- STRICT VERTEX MODE: ONLY pick vertices on active mesh! ---
        if (tool_pipe_.selection_mode == SelectionMode::Vertex && selected_instance_) {
            const SceneInstance* inst = scene_.instances.get(*selected_instance_);
            const HalfEdgeMesh* mesh = inst ? scene_.meshes.get(inst->mesh) : nullptr;
            if (inst && mesh) {
                Mat4 world = inst->transform.to_matrix();
                Mat4 vp = cam.view_proj(safe_aspect);
                Vec3 eye = cam.eye();
                float click_x = (ndc_x * 0.5f + 0.5f) * safe_w;
                float click_y = (0.5f - ndc_y * 0.5f) * safe_h;
                float max_px = std::max(14.0f, disp.vertex_point_size * 2.2f);

                // Find front-most hit depth against active mesh for soft occlusion preference
                float occ_t = 1.0e9f;
                auto& [gen, blas, tri_faces] = ensure_blas(inst->mesh, *mesh);
                (void)gen;
                if (auto h = pick_instance_blas(*ray, *selected_instance_, inst->mesh, *mesh,
                                                world, blas, tri_faces, 4000.0f)) {
                    occ_t = h->t;
                }

                std::optional<VertexId> best_v;
                float best_score = 1.0e9f;
                mesh->vertices.for_each([&](VertexId vid, const Vertex& v) {
                    Vec3 wp = world.transform_point3(v.position);
                    auto sp = project_to_screen(wp, vp, safe_w, safe_h);
                    if (!sp) return;
                    float d_px = std::hypot((*sp)[0] - click_x, (*sp)[1] - click_y);
                    if (d_px > max_px) return;
                    float d_cam = wp.distance(eye);
                    float occ_pen = (d_cam > occ_t * 1.04f + 0.05f) ? 9.0f : 0.0f;
                    float score = d_px + occ_pen;
                    if (score < best_score) {
                        best_score = score;
                        best_v = vid;
                    }
                });

                auto t1 = std::chrono::steady_clock::now();
                out["pick_ms"] = std::chrono::duration<float, std::milli>(t1 - t0).count();
                if (!best_v) {
                    if (!additive) { mesh_selection_.vertices.clear(); overlay_dirty_ = true; }
                } else {
                    if (!additive) mesh_selection_.vertices.clear();
                    if (additive && mesh_selection_.vertices.count(*best_v)) {
                        mesh_selection_.vertices.erase(*best_v);
                    } else {
                        mesh_selection_.vertices.insert(*best_v);
                    }
                    out["hit"] = true;
                    out["item_id"] = selected_instance_->raw();
                    out["item_name"] = inst->name;
                    falloff_dirty_ = true;
                    overlay_dirty_ = true;
                }
                out["vertices"] = mesh_selection_.vertices.size();
                out["edges"] = mesh_selection_.edges.size();
                out["faces"] = mesh_selection_.faces.size();
                out["items"] = selected_instances_.size();
                return out;
            }
        }

        // --- STRICT EDGE MODE: ONLY pick edges on active mesh! ---
        if (tool_pipe_.selection_mode == SelectionMode::Edge && selected_instance_) {
            const SceneInstance* inst = scene_.instances.get(*selected_instance_);
            const HalfEdgeMesh* mesh = inst ? scene_.meshes.get(inst->mesh) : nullptr;
            if (inst && mesh) {
                Mat4 world = inst->transform.to_matrix();
                Mat4 vp = cam.view_proj(safe_aspect);
                Vec3 eye = cam.eye();
                float click_x = (ndc_x * 0.5f + 0.5f) * safe_w;
                float click_y = (0.5f - ndc_y * 0.5f) * safe_h;
                float max_px = std::max(11.0f, disp.edge_thickness * 3.2f);

                float occ_t = 1.0e9f;
                auto& [gen, blas, tri_faces] = ensure_blas(inst->mesh, *mesh);
                (void)gen;
                if (auto h = pick_instance_blas(*ray, *selected_instance_, inst->mesh, *mesh,
                                                world, blas, tri_faces, 4000.0f)) {
                    occ_t = h->t;
                }

                std::optional<EdgeId> best_e;
                float best_score = 1.0e9f;
                mesh->edges.for_each([&](EdgeId eid, const Edge&) {
                    auto pair = mesh->edge_vertices(eid);
                    if (!pair) return;
                    Vec3 wa = world.transform_point3(mesh->vertices[pair->first].position);
                    Vec3 wb = world.transform_point3(mesh->vertices[pair->second].position);
                    auto sa = project_to_screen(wa, vp, safe_w, safe_h);
                    auto sb = project_to_screen(wb, vp, safe_w, safe_h);
                    if (!sa || !sb) return;
                    float d_px = point_segment_dist_2d(click_x, click_y, (*sa)[0], (*sa)[1], (*sb)[0], (*sb)[1]);
                    if (d_px > max_px) return;
                    float d_cam = ((wa + wb) * 0.5f).distance(eye);
                    float occ_pen = (d_cam > occ_t * 1.05f + 0.08f) ? 8.0f : 0.0f;
                    float score = d_px + occ_pen;
                    if (score < best_score) {
                        best_score = score;
                        best_e = eid;
                    }
                });

                auto t1 = std::chrono::steady_clock::now();
                out["pick_ms"] = std::chrono::duration<float, std::milli>(t1 - t0).count();
                if (!best_e) {
                    if (!additive) { mesh_selection_.edges.clear(); overlay_dirty_ = true; }
                } else {
                    if (!additive) mesh_selection_.edges.clear();
                    if (additive && mesh_selection_.edges.count(*best_e)) {
                        mesh_selection_.edges.erase(*best_e);
                    } else {
                        mesh_selection_.edges.insert(*best_e);
                    }
                    out["hit"] = true;
                    out["item_id"] = selected_instance_->raw();
                    out["item_name"] = inst->name;
                    falloff_dirty_ = true;
                    overlay_dirty_ = true;
                }
                out["vertices"] = mesh_selection_.vertices.size();
                out["edges"] = mesh_selection_.edges.size();
                out["faces"] = mesh_selection_.faces.size();
                out["items"] = selected_instances_.size();
                return out;
            }
        }

        // --- POLYGON & ITEM MODES: TLAS + BLAS Raycast ---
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
        out["pick_ms"] = std::chrono::duration<float, std::milli>(t1 - t0).count();

        if (!best) {
            if (!additive) {
                mesh_selection_.clear();
                if (tool_pipe_.selection_mode == SelectionMode::Item) selected_instances_.clear();
                overlay_dirty_ = true;
            }
            out["vertices"] = mesh_selection_.vertices.size();
            out["edges"] = mesh_selection_.edges.size();
            out["faces"] = mesh_selection_.faces.size();
            out["items"] = selected_instances_.size();
            return out;
        }

        bool switched_item = !selected_instance_ || (*selected_instance_ != best->instance_id);
        selected_instance_ = best->instance_id;
        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            if (!additive) selected_instances_.clear();
            if (additive && selected_instances_.count(best->instance_id)) {
                selected_instances_.erase(best->instance_id);
            } else {
                selected_instances_.insert(best->instance_id);
            }
        } else {
            selected_instances_.clear();
            selected_instances_.insert(best->instance_id);
            if (switched_item || !additive) {
                mesh_selection_.clear();
            }
        }

        if (tool_pipe_.selection_mode == SelectionMode::Polygon && best->face_id) {
            if (additive && mesh_selection_.faces.count(*best->face_id)) {
                mesh_selection_.faces.erase(*best->face_id);
            } else {
                mesh_selection_.faces.insert(*best->face_id);
            }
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
        out["items"] = selected_instances_.size();
        return out;
    }

    // ------------------------------------------------------------------
    // Phase 2 Interactive 3D Transform Gizmos (Move / Rotate / Scale / Combined)
    // ------------------------------------------------------------------
    py::dict get_gizmo_screen_data(int pane_id, float width, float height) const {
        py::dict out;
        out["visible"] = false;
        out["tool"] = transform_tool_to_str(transform_tool_);
        out["mode"] = sel_mode_to_str(tool_pipe_.selection_mode);
        out["dragging"] = drag_.active;
        out["drag_axis"] = drag_.axis_name;
        out["drag_readout"] = drag_.last_readout;

        if (transform_tool_ == TransformToolMode::None ||
            transform_tool_ == TransformToolMode::ElementMove) {
            return out;
        }

        GizmoFrame gf = compute_gizmo_frame(
            scene_, selected_instances_, selected_instance_, mesh_selection_, tool_pipe_);
        if (!gf.visible) return out;

        float safe_w = std::max(width, 1.0f);
        float safe_h = std::max(height, 1.0f);
        float aspect = safe_w / safe_h;
        const OrbitCamera& cam = pane_ref(pane_id).camera;
        Mat4 vp = cam.view_proj(aspect);

        auto orig_px = project_to_screen(gf.origin, vp, safe_w, safe_h);
        if (!orig_px) return out;

        // Compute constant screen-size world scale (~92 px on standard viewports, ~68 px on small quad panes)
        float world_scale = 1.0f;
        if (cam.orthographic) {
            float half_h = std::max(cam.distance * std::tan(cam.fov_y * 0.5f), 0.1f);
            float target_px = std::clamp(std::min(safe_w, safe_h) * 0.16f, 52.0f, 92.0f);
            world_scale = (target_px / safe_h) * (2.0f * half_h);
        } else {
            float dist = std::max(cam.eye().distance(gf.origin), 0.15f);
            float target_px = std::clamp(std::min(safe_w, safe_h) * 0.16f, 52.0f, 92.0f);
            world_scale = dist * std::tan(cam.fov_y * 0.5f) * 2.0f * (target_px / safe_h);
        }

        auto proj_or = [&](const Vec3& p) -> std::array<float, 2> {
            if (auto pr = project_to_screen(p, vp, safe_w, safe_h)) return *pr;
            return *orig_px;
        };

        out["visible"] = true;
        out["origin_3d"] = gf.origin.to_array();
        out["origin_px"] = *orig_px;
        out["x_px"] = proj_or(gf.origin + gf.axis_x * world_scale);
        out["y_px"] = proj_or(gf.origin + gf.axis_y * world_scale);
        out["z_px"] = proj_or(gf.origin + gf.axis_z * world_scale);
        out["axis_x"] = gf.axis_x.to_array();
        out["axis_y"] = gf.axis_y.to_array();
        out["axis_z"] = gf.axis_z.to_array();
        out["world_scale"] = world_scale;

        // Planar handle quads (XY, YZ, XZ)
        float p0 = 0.24f * world_scale;
        float p1 = 0.50f * world_scale;
        auto make_quad = [&](const Vec3& a, const Vec3& b) {
            py::list q;
            q.append(proj_or(gf.origin + a * p0 + b * p0));
            q.append(proj_or(gf.origin + a * p1 + b * p0));
            q.append(proj_or(gf.origin + a * p1 + b * p1));
            q.append(proj_or(gf.origin + a * p0 + b * p1));
            return q;
        };
        out["xy_quad"] = make_quad(gf.axis_x, gf.axis_y);
        out["yz_quad"] = make_quad(gf.axis_y, gf.axis_z);
        out["xz_quad"] = make_quad(gf.axis_x, gf.axis_z);

        // 3D Rotation Rings (36 segments each, slightly smaller radius in Combined mode for clean separation)
        float ring_r = (transform_tool_ == TransformToolMode::Combined)
                           ? (world_scale * 0.72f)
                           : (world_scale * 0.96f);
        auto make_ring = [&](const Vec3& u, const Vec3& v) {
            py::list pts;
            constexpr int kSegs = 36;
            for (int i = 0; i <= kSegs; ++i) {
                float a = kTau * static_cast<float>(i) / static_cast<float>(kSegs);
                Vec3 wp = gf.origin + (u * std::cos(a) + v * std::sin(a)) * ring_r;
                pts.append(proj_or(wp));
            }
            return pts;
        };
        out["rot_x_pts"] = make_ring(gf.axis_y, gf.axis_z);
        out["rot_y_pts"] = make_ring(gf.axis_z, gf.axis_x);
        out["rot_z_pts"] = make_ring(gf.axis_x, gf.axis_y);

        // Scale tips in Combined mode sit slightly past Move arrowheads
        float sc_len = (transform_tool_ == TransformToolMode::Combined)
                           ? (world_scale * 1.18f)
                           : world_scale;
        out["sx_px"] = proj_or(gf.origin + gf.axis_x * sc_len);
        out["sy_px"] = proj_or(gf.origin + gf.axis_y * sc_len);
        out["sz_px"] = proj_or(gf.origin + gf.axis_z * sc_len);
        return out;
    }

    bool begin_gizmo_drag(int pane_id, const std::string& axis_name,
                          float ndc_x, float ndc_y, float aspect) {
        GizmoFrame gf = compute_gizmo_frame(
            scene_, selected_instances_, selected_instance_, mesh_selection_, tool_pipe_);
        if (!gf.visible) return false;

        const OrbitCamera& cam = pane_ref(pane_id).camera;
        auto ray = cam.screen_ray(ndc_x, ndc_y, std::max(aspect, 0.05f));
        if (!ray) return false;

        drag_ = ActiveGizmoDrag{};
        drag_.active = true;
        drag_.axis_name = axis_name;
        drag_.start_frame = gf;
        drag_.start_ndc_x = ndc_x;
        drag_.start_ndc_y = ndc_y;
        drag_.is_item_mode = (tool_pipe_.selection_mode == SelectionMode::Item);

        Vec3 cam_fwd = (cam.target - cam.eye()).normalized();

        // Snapshot target items OR target mesh vertices
        if (drag_.is_item_mode) {
            for (InstanceId id : selected_instances_) {
                if (const SceneInstance* inst = scene_.instances.get(id)) {
                    drag_.base_instances.emplace_back(id, inst->transform);
                }
            }
            if (drag_.base_instances.empty() && selected_instance_) {
                if (const SceneInstance* inst = scene_.instances.get(*selected_instance_)) {
                    drag_.base_instances.emplace_back(*selected_instance_, inst->transform);
                }
            }
            if (drag_.base_instances.empty()) { drag_.active = false; return false; }
        } else {
            if (!selected_instance_) { drag_.active = false; return false; }
            const SceneInstance* inst = scene_.instances.get(*selected_instance_);
            if (!inst) { drag_.active = false; return false; }
            const HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
            if (!mesh) { drag_.active = false; return false; }
            auto verts = mesh_selection_.affected_vertices(*mesh);
            if (verts.empty()) { drag_.active = false; return false; }

            drag_.mesh_id = inst->mesh;
            drag_.mesh_world = inst->transform.to_matrix();
            drag_.mesh_inv_world = drag_.mesh_world.inverse();
            // If Falloff is SoftSelect/Radial/Linear, include all vertices within falloff radius!
            if (falloff_kind_ == FalloffKind::SoftSelect) {
                mesh->vertices.for_each([&](VertexId vid, const Vertex& v) {
                    drag_.base_vertices.emplace_back(vid, v.position);
                });
            } else {
                drag_.base_vertices.reserve(verts.size());
                for (VertexId vid : verts) {
                    if (const Vertex* v = mesh->vertices.get(vid)) {
                        drag_.base_vertices.emplace_back(vid, v->position);
                    }
                }
            }
        }

        // Configure drag constraint axis / plane
        auto set_plane = [&](const Vec3& normal) {
            Vec3 n = normal.normalized();
            if (std::abs(ray->direction.dot(n)) < 0.08f) n = -cam_fwd;
            if (auto pl = Plane::from_origin_normal(gf.origin, n)) {
                drag_.drag_plane = *pl;
                if (auto hit = pl->intersect_ray(*ray)) drag_.start_plane_hit = *hit;
                else drag_.start_plane_hit = gf.origin;
            }
        };

        if (axis_name == "move_x" || axis_name == "scale_x") {
            drag_.drag_axis_vec = gf.axis_x;
            drag_.start_axis_t = ray_closest_param_on_axis(*ray, gf.origin, drag_.drag_axis_vec);
        } else if (axis_name == "move_y" || axis_name == "scale_y") {
            drag_.drag_axis_vec = gf.axis_y;
            drag_.start_axis_t = ray_closest_param_on_axis(*ray, gf.origin, drag_.drag_axis_vec);
        } else if (axis_name == "move_z" || axis_name == "scale_z") {
            drag_.drag_axis_vec = gf.axis_z;
            drag_.start_axis_t = ray_closest_param_on_axis(*ray, gf.origin, drag_.drag_axis_vec);
        } else if (axis_name == "move_xy") {
            set_plane(gf.axis_z);
        } else if (axis_name == "move_yz") {
            set_plane(gf.axis_x);
        } else if (axis_name == "move_xz") {
            set_plane(gf.axis_y);
        } else if (axis_name == "move_free") {
            set_plane(-cam_fwd);
        } else if (axis_name == "rotate_x" || axis_name == "rotate_y" ||
                   axis_name == "rotate_z" || axis_name == "rotate_screen") {
            Vec3 rot_ax = gf.axis_y;
            if (axis_name == "rotate_x") rot_ax = gf.axis_x;
            else if (axis_name == "rotate_z") rot_ax = gf.axis_z;
            else if (axis_name == "rotate_screen") rot_ax = -cam_fwd;
            drag_.drag_axis_vec = rot_ax.normalized();
            set_plane(drag_.drag_axis_vec);
            Vec3 v0 = (drag_.start_plane_hit - gf.origin);
            v0 = v0 - drag_.drag_axis_vec * v0.dot(drag_.drag_axis_vec);
            drag_.start_vec = (v0.length_squared() > 1.0e-6f) ? v0.normalized() : Vec3::unit_x();
        }
        return true;
    }

    py::dict update_gizmo_drag(int pane_id, float ndc_x, float ndc_y, float aspect,
                               bool snap_override = false) {
        py::dict out;
        out["ok"] = false;
        if (!drag_.active) return out;

        const OrbitCamera& cam = pane_ref(pane_id).camera;
        auto ray = cam.screen_ray(ndc_x, ndc_y, std::max(aspect, 0.05f));
        if (!ray) return out;

        Vec3 wt = Vec3::zero();
        Quat wr = Quat::identity();
        Vec3 ls = Vec3::one();
        char buf[96]{};

        ToolPipe pipe_snap = tool_pipe_;
        if (snap_override && pipe_snap.snap_mode == SnapMode::None) {
            pipe_snap.snap_mode = SnapMode::Grid;
        }
        pipe_snap.falloff = current_falloff_for_active();

        const std::string& ax = drag_.axis_name;
        if (ax == "move_x" || ax == "move_y" || ax == "move_z") {
            float t = ray_closest_param_on_axis(*ray, drag_.start_frame.origin, drag_.drag_axis_vec);
            float dt = t - drag_.start_axis_t;
            if (pipe_snap.snap_mode == SnapMode::Grid && pipe_snap.snap_step > 1.0e-5f) {
                dt = std::round(dt / pipe_snap.snap_step) * pipe_snap.snap_step;
            }
            wt = drag_.drag_axis_vec * dt;
            std::snprintf(buf, sizeof(buf), "Move %c: %+.3f m",
                          ax == "move_x" ? 'X' : (ax == "move_y" ? 'Y' : 'Z'), dt);
        } else if (ax == "move_xy" || ax == "move_yz" || ax == "move_xz" || ax == "move_free") {
            if (auto hit = drag_.drag_plane.intersect_ray(*ray)) {
                wt = *hit - drag_.start_plane_hit;
                if (pipe_snap.snap_mode == SnapMode::Grid && pipe_snap.snap_step > 1.0e-5f) {
                    wt.x = std::round(wt.x / pipe_snap.snap_step) * pipe_snap.snap_step;
                    wt.y = std::round(wt.y / pipe_snap.snap_step) * pipe_snap.snap_step;
                    wt.z = std::round(wt.z / pipe_snap.snap_step) * pipe_snap.snap_step;
                }
            }
            std::snprintf(buf, sizeof(buf), "Move: (%+.2f, %+.2f, %+.2f) m", wt.x, wt.y, wt.z);
        } else if (ax == "rotate_x" || ax == "rotate_y" || ax == "rotate_z" || ax == "rotate_screen") {
            float angle = 0.0f;
            if (auto hit = drag_.drag_plane.intersect_ray(*ray)) {
                Vec3 v1 = *hit - drag_.start_frame.origin;
                v1 = v1 - drag_.drag_axis_vec * v1.dot(drag_.drag_axis_vec);
                if (v1.length_squared() > 1.0e-6f) {
                    v1 = v1.normalized();
                    float sin_a = drag_.drag_axis_vec.dot(drag_.start_vec.cross(v1));
                    float cos_a = std::clamp(drag_.start_vec.dot(v1), -1.0f, 1.0f);
                    angle = std::atan2(sin_a, cos_a);
                }
            } else {
                angle = (ndc_x - drag_.start_ndc_x) * kPi;
            }
            if (snap_override || pipe_snap.snap_mode == SnapMode::Grid) {
                float step = to_radians(15.0f);
                angle = std::round(angle / step) * step;
            }
            wr = Quat::from_axis_angle(drag_.drag_axis_vec, angle);
            std::snprintf(buf, sizeof(buf), "Rotate %c: %+.1f°",
                          ax == "rotate_x" ? 'X' : (ax == "rotate_y" ? 'Y' : (ax == "rotate_z" ? 'Z' : 'S')),
                          to_degrees(angle));
        } else if (ax == "scale_x" || ax == "scale_y" || ax == "scale_z") {
            float t = ray_closest_param_on_axis(*ray, drag_.start_frame.origin, drag_.drag_axis_vec);
            float dt = t - drag_.start_axis_t;
            float factor = std::clamp(1.0f + dt, 0.05f, 20.0f);
            if (snap_override || pipe_snap.snap_mode == SnapMode::Grid) {
                factor = std::max(0.05f, std::round(factor * 10.0f) / 10.0f);
            }
            if (ax == "scale_x") ls.x = factor;
            else if (ax == "scale_y") ls.y = factor;
            else ls.z = factor;
            std::snprintf(buf, sizeof(buf), "Scale %c: %.1f%%",
                          ax == "scale_x" ? 'X' : (ax == "scale_y" ? 'Y' : 'Z'), factor * 100.0f);
        } else if (ax == "scale_uniform") {
            float d = (ndc_x - drag_.start_ndc_x) + (ndc_y - drag_.start_ndc_y);
            float factor = std::clamp(std::exp(d * 1.8f), 0.05f, 20.0f);
            if (snap_override || pipe_snap.snap_mode == SnapMode::Grid) {
                factor = std::max(0.05f, std::round(factor * 10.0f) / 10.0f);
            }
            ls = {factor, factor, factor};
            std::snprintf(buf, sizeof(buf), "Scale Uniform: %.1f%%", factor * 100.0f);
        }

        drag_.last_readout = buf;

        if (drag_.is_item_mode) {
            for (const auto& [iid, base_t] : drag_.base_instances) {
                SceneInstance* inst = scene_.instances.get(iid);
                if (!inst) continue;
                Transform nt = base_t;
                // Rotate & scale around Action Center pivot
                Vec3 rel = base_t.translation - drag_.start_frame.origin;
                Vec3 scaled_rel = drag_.start_frame.axis_x * (rel.dot(drag_.start_frame.axis_x) * ls.x) +
                                  drag_.start_frame.axis_y * (rel.dot(drag_.start_frame.axis_y) * ls.y) +
                                  drag_.start_frame.axis_z * (rel.dot(drag_.start_frame.axis_z) * ls.z);
                nt.translation = drag_.start_frame.origin + wr.rotate_vec3(scaled_rel) + wt;
                nt.rotation = (wr * base_t.rotation).normalized();
                nt.scale = {
                    std::max(base_t.scale.x * ls.x, 0.02f),
                    std::max(base_t.scale.y * ls.y, 0.02f),
                    std::max(base_t.scale.z * ls.z, 0.02f),
                };
                inst->transform = nt;
            }
        } else if (HalfEdgeMesh* mesh = scene_.meshes.get(drag_.mesh_id)) {
            apply_vertex_transform_from_snapshot(
                *mesh, drag_.mesh_world, drag_.mesh_inv_world,
                drag_.base_vertices, drag_.start_frame, pipe_snap, wt, wr, ls);
        }

        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;

        out["ok"] = true;
        out["readout"] = drag_.last_readout;
        out["tx"] = wt.x; out["ty"] = wt.y; out["tz"] = wt.z;
        Vec3 er = wr.to_euler_xyz();
        out["rx_deg"] = to_degrees(er.x);
        out["ry_deg"] = to_degrees(er.y);
        out["rz_deg"] = to_degrees(er.z);
        out["sx"] = ls.x; out["sy"] = ls.y; out["sz"] = ls.z;
        return out;
    }

    bool end_gizmo_drag(bool commit = true) {
        if (!drag_.active) return false;
        drag_.active = false;
        drag_.last_readout.clear();

        if (drag_.is_item_mode) {
            if (!commit) {
                for (const auto& [iid, base_t] : drag_.base_instances) {
                    if (SceneInstance* inst = scene_.instances.get(iid)) inst->transform = base_t;
                }
            } else {
                InstanceTransformDelta delta;
                for (const auto& [iid, base_t] : drag_.base_instances) {
                    if (const SceneInstance* inst = scene_.instances.get(iid)) {
                        if (inst->transform.translation != base_t.translation ||
                            inst->transform.rotation != base_t.rotation ||
                            inst->transform.scale != base_t.scale) {
                            delta.entries.emplace_back(iid, base_t, inst->transform);
                        }
                    }
                }
                if (!delta.entries.empty()) undo_stack_.push_instance_transform(std::move(delta));
            }
        } else if (HalfEdgeMesh* mesh = scene_.meshes.get(drag_.mesh_id)) {
            if (!commit) {
                for (const auto& [vid, base_p] : drag_.base_vertices) {
                    mesh->set_vertex_position(vid, base_p);
                }
            } else {
                VertexMoveDelta delta;
                delta.entries.reserve(drag_.base_vertices.size());
                for (const auto& [vid, base_p] : drag_.base_vertices) {
                    if (const Vertex* v = mesh->vertices.get(vid)) {
                        if (v->position.distance_squared(base_p) > 1.0e-10f) {
                            delta.entries.emplace_back(vid, base_p, v->position);
                        }
                    }
                }
                if (!delta.entries.empty()) undo_stack_.push_applied(std::move(delta));
            }
        }
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        return true;
    }

    bool begin_element_move(int pane_id, float ndc_x, float ndc_y, float aspect) {
        auto pick = pane_pick_at(pane_id, ndc_x, ndc_y, aspect, false);
        if (!py::cast<bool>(pick["hit"])) return false;
        return begin_gizmo_drag(pane_id, "move_free", ndc_x, ndc_y, aspect);
    }

    bool apply_numeric_transform(float tx, float ty, float tz,
                                 float rx_deg, float ry_deg, float rz_deg,
                                 float sx, float sy, float sz) {
        GizmoFrame gf = compute_gizmo_frame(
            scene_, selected_instances_, selected_instance_, mesh_selection_, tool_pipe_);
        Vec3 wt{tx, ty, tz};
        Quat wr = Quat::from_euler_xyz(to_radians(rx_deg), to_radians(ry_deg), to_radians(rz_deg));
        Vec3 ls{std::max(sx, 0.01f), std::max(sy, 0.01f), std::max(sz, 0.01f)};

        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            InstanceTransformDelta delta;
            for (InstanceId id : selected_instances_) {
                SceneInstance* inst = scene_.instances.get(id);
                if (!inst) continue;
                Transform old_t = inst->transform;
                Transform nt = old_t;
                nt.translation += wt;
                nt.rotation = (wr * old_t.rotation).normalized();
                nt.scale = {old_t.scale.x * ls.x, old_t.scale.y * ls.y, old_t.scale.z * ls.z};
                inst->transform = nt;
                delta.entries.emplace_back(id, old_t, nt);
            }
            if (delta.entries.empty()) return false;
            undo_stack_.push_instance_transform(std::move(delta));
            tlas_dirty_ = true;
            overlay_dirty_ = true;
            return true;
        }

        if (!selected_instance_) return false;
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return false;
        HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
        if (!mesh) return false;

        MeshSelection active_sel = mesh_selection_;
        if (active_sel.empty()) {
            for (VertexId v : mesh->vertices.keys()) active_sel.vertices.insert(v);
        }
        if (!gf.visible) {
            gf.visible = true;
            gf.origin = mesh->bounds().transform(inst->transform.to_matrix()).center();
        }

        auto verts = active_sel.affected_vertices(*mesh);
        std::vector<std::pair<VertexId, Vec3>> base;
        base.reserve(verts.size());
        for (VertexId vid : verts) {
            if (const Vertex* v = mesh->vertices.get(vid)) base.emplace_back(vid, v->position);
        }
        Mat4 world = inst->transform.to_matrix();
        Mat4 inv_w = world.inverse();
        ToolPipe pipe = tool_pipe_;
        pipe.falloff = current_falloff_for_active();

        apply_vertex_transform_from_snapshot(*mesh, world, inv_w, base, gf, pipe, wt, wr, ls);
        VertexMoveDelta delta;
        for (const auto& [vid, old_p] : base) {
            if (const Vertex* v = mesh->vertices.get(vid)) {
                delta.entries.emplace_back(vid, old_p, v->position);
            }
        }
        undo_stack_.push_applied(std::move(delta));
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        return true;
    }

    // ------------------------------------------------------------------
    // Phase 2 Complete Modeling, Duplicate, Deform & Catmull-Clark Sub-D Dispatcher
    // ------------------------------------------------------------------
    py::dict run_modeling_op(const std::string& op_name, const py::dict& params = py::dict()) {
        py::dict out;
        out["ok"] = false;
        out["message"] = "No selected item";

        if (!selected_instance_) return out;
        SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return out;
        MeshId mesh_id = inst->mesh;
        HalfEdgeMesh* mesh = scene_.meshes.get(mesh_id);
        if (!mesh) return out;

        // --- Duplicate & GPU Instancing Suite (Iter 18) ---
        if (op_name == "dup.clone" || op_name == "dup.instance" ||
            op_name == "dup.array" || op_name == "dup.radial") {
            bool instanced = (op_name == "dup.instance") || param_bool(params, "instanced", true);
            size_t created = 0;
            Mat4 base_mat_copy = inst->transform.to_matrix();
            (void)base_mat_copy;
            Transform base_xf = inst->transform;
            MaterialId base_mat = inst->material;
            std::string base_name = inst->name;
            HalfEdgeMesh mesh_copy = *mesh;

            auto spawn_copy = [&](const Transform& xf, const std::string& suffix) {
                MeshId target_mid = mesh_id;
                if (!instanced) {
                    target_mid = scene_.meshes.insert(mesh_copy);
                }
                SceneInstance ni;
                ni.name = base_name + suffix;
                ni.mesh = target_mid;
                ni.material = base_mat;
                ni.transform = xf;
                scene_.instances.insert(std::move(ni));
                ++created;
            };

            if (op_name == "dup.clone" || op_name == "dup.instance") {
                int count = std::clamp(param_int(params, "count", 3), 1, 64);
                float dx = param_float(params, "offset_x", 1.5f);
                float dy = param_float(params, "offset_y", 0.0f);
                float dz = param_float(params, "offset_z", 0.0f);
                for (int i = 1; i <= count; ++i) {
                    Transform xf = base_xf;
                    xf.translation += Vec3{dx * i, dy * i, dz * i};
                    spawn_copy(xf, (instanced ? "_Inst" : "_Clone") + std::to_string(i));
                }
            } else if (op_name == "dup.array") {
                int nx = std::clamp(param_int(params, "nx", 3), 1, 16);
                int ny = std::clamp(param_int(params, "ny", 1), 1, 16);
                int nz = std::clamp(param_int(params, "nz", 3), 1, 16);
                float sp = param_float(params, "spacing", 1.6f);
                for (int ix = 0; ix < nx; ++ix) {
                    for (int iy = 0; iy < ny; ++iy) {
                        for (int iz = 0; iz < nz; ++iz) {
                            if (ix == 0 && iy == 0 && iz == 0) continue;
                            Transform xf = base_xf;
                            xf.translation += Vec3{ix * sp, iy * sp, iz * sp};
                            spawn_copy(xf, "_Arr_" + std::to_string(ix) + "_" + std::to_string(iz));
                        }
                    }
                }
            } else if (op_name == "dup.radial") {
                int count = std::clamp(param_int(params, "count", 6), 2, 64);
                float radius = param_float(params, "radius", 2.0f);
                Vec3 center = base_xf.translation;
                for (int i = 1; i < count; ++i) {
                    float ang = kTau * static_cast<float>(i) / static_cast<float>(count);
                    Transform xf = base_xf;
                    xf.translation = center + Vec3{std::cos(ang) * radius, 0.0f, std::sin(ang) * radius};
                    xf.rotation = (Quat::from_rotation_y(-ang) * base_xf.rotation).normalized();
                    spawn_copy(xf, "_Rad" + std::to_string(i));
                }
            }
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
            out["ok"] = created > 0;
            out["message"] = "Created " + std::to_string(created) + (instanced ? " GPU instances" : " mesh clones");
            return out;
        }

        // Freeze Item Transform into local mesh vertices (Iter 20 / Snaps tab)
        if (op_name == "snap.freeze") {
            Mat4 world = inst->transform.to_matrix();
            HalfEdgeMesh before = *mesh;
            for (VertexId vid : mesh->vertices.keys()) {
                if (const Vertex* v = mesh->vertices.get(vid)) {
                    mesh->set_vertex_position(vid, world.transform_point3(v->position));
                }
            }
            Transform old_xf = inst->transform;
            inst->transform = Transform::identity();
            undo_stack_.push_mesh_snapshot(mesh_id, std::move(before), *mesh);
            InstanceTransformDelta itd;
            itd.entries.emplace_back(*selected_instance_, old_xf, Transform::identity());
            undo_stack_.push_instance_transform(std::move(itd));
            blas_cache_.erase(mesh_id);
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
            out["ok"] = true;
            out["message"] = "Froze Item Transform into local mesh vertices";
            return out;
        }

        // Edge Crease Weight (in-place)
        if (op_name == "edge.crease") {
            float weight = param_float(params, "weight", 0.5f);
            if (weight > 1.0f) weight *= 0.01f;
            HalfEdgeMesh before = *mesh;
            op_set_edge_crease(*mesh, mesh_selection_, weight);
            undo_stack_.push_mesh_snapshot(mesh_id, std::move(before), *mesh);
            out["ok"] = true;
            out["message"] = "Assigned Sub-D Edge Crease weight=" + std::to_string(weight);
            return out;
        }

        // --- Topological & Deformer Modeling Operations ---
        ToolPipe pipe = tool_pipe_;
        pipe.falloff = current_falloff_for_active();
        ModelingResult res{};

        if (op_name == "edit.extrude" || op_name == "poly.extrude") {
            res = op_extrude_polygons(*mesh, mesh_selection_,
                                      param_float(params, "shift", 0.25f),
                                      param_bool(params, "group", true));
        } else if (op_name == "edit.extend") {
            res = op_edge_extend(*mesh, mesh_selection_, param_float(params, "offset", 0.25f));
        } else if (op_name == "edit.thicken") {
            res = op_thicken(*mesh, param_float(params, "offset", 0.08f));
        } else if (op_name == "poly.inset") {
            res = op_inset_polygons(*mesh, mesh_selection_,
                                    param_float(params, "inset", 0.08f),
                                    param_bool(params, "group", true));
        } else if (op_name == "edit.bevel") {
            // Context-sensitive Modo Bevel (B)!
            if (tool_pipe_.selection_mode == SelectionMode::Vertex) {
                res = op_bevel_vertices(*mesh, mesh_selection_, param_float(params, "width", 0.08f));
            } else if (tool_pipe_.selection_mode == SelectionMode::Edge) {
                res = op_bevel_edges(*mesh, mesh_selection_,
                                     param_float(params, "inset", 0.06f),
                                     static_cast<uint32_t>(param_int(params, "segments", 2)),
                                     param_float(params, "profile", 0.5f));
            } else {
                res = op_bevel_polygons(*mesh, mesh_selection_,
                                        param_float(params, "shift", 0.12f),
                                        param_float(params, "inset", 0.06f),
                                        param_bool(params, "group", true),
                                        static_cast<uint32_t>(param_int(params, "segments", 1)));
            }
        } else if (op_name == "poly.bevel") {
            res = op_bevel_polygons(*mesh, mesh_selection_,
                                    param_float(params, "shift", 0.12f),
                                    param_float(params, "inset", 0.06f),
                                    param_bool(params, "group", true),
                                    static_cast<uint32_t>(param_int(params, "segments", 1)));
        } else if (op_name == "edge.bevel") {
            res = op_bevel_edges(*mesh, mesh_selection_,
                                 param_float(params, "inset", 0.06f),
                                 static_cast<uint32_t>(param_int(params, "segments", 2)),
                                 param_float(params, "profile", 0.5f));
        } else if (op_name == "vert.bevel") {
            res = op_bevel_vertices(*mesh, mesh_selection_, param_float(params, "width", 0.08f));
        } else if (op_name == "edit.loop_slice" || op_name == "edge.add_loop") {
            res = op_loop_slice(*mesh, mesh_selection_,
                                static_cast<uint32_t>(param_int(params, "count", op_name == "edge.add_loop" ? 1 : 2)),
                                param_float(params, "pinch", 0.0f),
                                param_float(params, "slide", 0.0f));
        } else if (op_name == "edit.slice") {
            Vec3 c = mesh->bounds().center();
            int ax = std::clamp(param_int(params, "axis", 1), 0, 2);
            float off = param_float(params, "offset", 0.0f);
            float ang = to_radians(param_float(params, "angle", 0.0f));
            Vec3 n = (ax == 0) ? Vec3::unit_x() : ((ax == 2) ? Vec3::unit_z() : Vec3::unit_y());
            Vec3 rot_ax = (ax == 0) ? Vec3::unit_z() : Vec3::unit_x();
            n = Quat::from_axis_angle(rot_ax, ang).rotate_vec3(n).normalized();
            c += n * off;
            auto pl = Plane::from_origin_normal(c, n);
            int clr = std::clamp(param_int(params, "clear_side", 0), 0, 2);
            bool fill = param_bool(params, "fill_cap", false);
            res = op_planar_slice(*mesh, pl.value_or(Plane::world_xz()), clr, fill);
        } else if (op_name == "edit.axis_slice") {
            res = op_axis_slice(*mesh,
                                static_cast<uint32_t>(param_int(params, "nx", 2)),
                                static_cast<uint32_t>(param_int(params, "ny", 2)),
                                static_cast<uint32_t>(param_int(params, "nz", 2)));
        } else if (op_name == "edit.edge_slice") {
            res = op_edge_slice(*mesh, mesh_selection_);
        } else if (op_name == "edge.slide") {
            res = op_edge_slide(*mesh, mesh_selection_, param_float(params, "factor", 0.25f));
        } else if (op_name == "edge.spin") {
            res = op_spin_quads(*mesh, mesh_selection_);
        } else if (op_name == "poly.bridge") {
            res = op_bridge_polygons(*mesh, mesh_selection_,
                                     static_cast<uint32_t>(param_int(params, "segments", 2)),
                                     param_float(params, "twist", 0.0f));
        } else if (op_name == "edge.bridge") {
            res = op_bridge_edges(*mesh, mesh_selection_,
                                  static_cast<uint32_t>(param_int(params, "segments", 2)));
        } else if (op_name == "edge.collapse") {
            res = op_collapse(*mesh, mesh_selection_);
        } else if (op_name == "edge.remove") {
            res = op_remove_dissolve(*mesh, mesh_selection_, tool_pipe_.selection_mode);
        } else if (op_name == "vert.split" || op_name == "edge.split") {
            res = op_split_disconnect(*mesh, mesh_selection_, tool_pipe_.selection_mode);
        } else if (op_name == "poly.flip") {
            res = op_flip_normals(*mesh, mesh_selection_);
        } else if (op_name == "poly.align") {
            res = op_align_normals(*mesh);
        } else if (op_name == "poly.triple") {
            res = op_triple(*mesh, mesh_selection_);
        } else if (op_name == "poly.tris_to_quads") {
            res = op_tris_to_quads(*mesh, mesh_selection_, param_float(params, "max_angle", 40.0f));
        } else if (op_name == "vert.loop_circle") {
            res = op_loop_circle(*mesh, mesh_selection_, param_float(params, "influence", 1.0f));
        } else if (op_name == "poly.spikey") {
            res = op_spikey(*mesh, mesh_selection_, param_float(params, "strength", 0.18f));
        } else if (op_name == "poly.make") {
            res = op_make_poly(*mesh, mesh_selection_);
        } else if (op_name == "vert.merge") {
            res = op_merge_vertices(*mesh, param_float(params, "distance", 0.02f));
        } else if (op_name == "vert.join" || op_name == "vert.drag_weld") {
            res = op_join_vertices(*mesh, mesh_selection_, false);
        } else if (op_name == "vert.join_avg") {
            res = op_join_vertices(*mesh, mesh_selection_, true);
        } else if (op_name == "vert.set_pos") {
            res = op_set_vertex_position(*mesh, mesh_selection_,
                                         param_int(params, "axis", 1),
                                         param_float(params, "value", 0.0f));
        } else if (op_name == "vert.extrude") {
            res = op_vertex_extrude(*mesh, mesh_selection_,
                                    param_float(params, "shift", 0.20f),
                                    param_float(params, "width", 0.10f));
        } else if (op_name == "edit.center_sel") {
            res = op_center_selection(*mesh, mesh_selection_);
        } else if (op_name == "edit.cleanup") {
            res = op_mesh_cleanup(*mesh, param_float(params, "distance", 0.001f));
        } else if (op_name == "dup.mirror") {
            res = op_mirror_mesh(*mesh, param_int(params, "axis", 0),
                                 param_bool(params, "merge", true),
                                 param_float(params, "offset", 0.0f));
        } else if (op_name == "dup.radial_sweep") {
            res = op_radial_sweep(*mesh,
                                  static_cast<uint32_t>(param_int(params, "steps", 8)),
                                  param_float(params, "angle", 360.0f),
                                  param_int(params, "axis", 1),
                                  param_float(params, "screw", 0.0f));
        } else if (op_name == "def.push") {
            res = op_deform_push(*mesh, mesh_selection_, pipe, param_float(params, "distance", 0.08f));
        } else if (op_name == "def.smooth") {
            res = op_deform_smooth(*mesh, mesh_selection_, pipe,
                                   static_cast<uint32_t>(param_int(params, "iterations", 4)),
                                   param_float(params, "strength", 0.45f));
        } else if (op_name == "def.bend") {
            res = op_deform_bend(*mesh, mesh_selection_, pipe,
                                 param_float(params, "angle", 45.0f),
                                 param_int(params, "axis", 1));
        } else if (op_name == "def.twist") {
            res = op_deform_twist(*mesh, mesh_selection_, pipe,
                                  param_float(params, "angle", 60.0f),
                                  param_int(params, "axis", 1));
        } else if (op_name == "def.taper" || op_name == "xform.taper") {
            res = op_deform_taper(*mesh, mesh_selection_, pipe,
                                  param_float(params, "factor", -0.35f),
                                  param_int(params, "axis", 1));
        } else if (op_name == "def.vortex") {
            res = op_deform_vortex(*mesh, mesh_selection_, pipe,
                                   param_float(params, "angle", 90.0f),
                                   param_float(params, "radius", 2.0f));
        } else if (op_name == "def.magnet") {
            res = op_deform_magnet(*mesh, mesh_selection_, pipe,
                                   Vec3{param_float(params, "dx", 0.0f),
                                        param_float(params, "dy", 0.25f),
                                        param_float(params, "dz", 0.0f)});
        } else if (op_name == "poly.subdivide") {
            res = op_subdivide_catmull_clark(
                *mesh,
                static_cast<uint32_t>(param_int(params, "levels", 1)),
                param_bool(params, "faceted", false));
        } else {
            out["message"] = "Unknown modeling op: " + op_name;
            return out;
        }

        if (!res.modified) {
            out["message"] = res.summary;
            return out;
        }

        HalfEdgeMesh before = *mesh;
        *mesh = std::move(res.mesh);
        mesh->dirty = MeshDirtyFlags::all();
        mesh->generation += 1;
        undo_stack_.push_mesh_snapshot(mesh_id, std::move(before), *mesh);
        subd_cages_.erase(mesh_id);
        mesh_selection_.clear();
        blas_cache_.erase(mesh_id);
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;

        out["ok"] = true;
        out["message"] = res.summary;
        return out;
    }

    py::dict toggle_subd_preview(uint32_t level = 2) {
        py::dict out;
        out["ok"] = false;
        out["subd_active"] = false;
        if (!selected_instance_) { out["message"] = "No selected item"; return out; }
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return out;
        MeshId mid = inst->mesh;
        HalfEdgeMesh* mesh = scene_.meshes.get(mid);
        if (!mesh) return out;

        auto it = subd_cages_.find(mid);
        if (it != subd_cages_.end()) {
            *mesh = std::move(it->second);
            subd_cages_.erase(it);
            mesh->dirty = MeshDirtyFlags::all();
            mesh->generation += 1;
            mesh_selection_.clear();
            blas_cache_.erase(mid);
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
            out["ok"] = true;
            out["subd_active"] = false;
            out["message"] = "Sub-D Preview OFF (restored base control cage)";
            return out;
        }

        HalfEdgeMesh cage = *mesh;
        auto res = op_subdivide_catmull_clark(cage, std::clamp(level, 1u, 3u), false);
        if (!res.modified) { out["message"] = res.summary; return out; }
        subd_cages_[mid] = std::move(cage);
        *mesh = std::move(res.mesh);
        mesh->dirty = MeshDirtyFlags::all();
        mesh->generation += 1;
        mesh_selection_.clear();
        blas_cache_.erase(mid);
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        out["ok"] = true;
        out["subd_active"] = true;
        out["message"] = "Sub-D Preview ON — " + res.summary;
        return out;
    }

    // ------------------------------------------------------------------
    // Live Interactive Tool Handle Engine (Modo / Blender style OK / Cancel / Haul)
    // ------------------------------------------------------------------
    bool is_interactive_tool_active() const {
        return active_tool_.active;
    }

    py::dict begin_interactive_tool(const std::string& tool_id, const py::dict& initial_params = py::dict()) {
        // Commit any previously active tool cleanly first
        if (active_tool_.active) {
            commit_interactive_tool();
        }
        py::dict out;
        out["ok"] = false;
        out["message"] = "Cannot start tool: " + tool_id;

        ActiveInteractiveTool t;
        t.active = true;
        t.tool_id = tool_id;
        t.wheel_key = "";
        t.primary_scale = 1.0f;
        t.secondary_scale = 1.0f;
        t.is_primitive = (tool_id.rfind("prim.", 0) == 0 && tool_id != "prim.pen");
        t.is_duplicate_op = (tool_id == "dup.clone" || tool_id == "dup.instance" ||
                             tool_id == "dup.array" || tool_id == "dup.radial");

        // Configure primary/secondary/wheel drag parameter mappings
        auto set_map = [&](const char* p, const char* s, const char* w, float ps = 1.0f, float ss = 1.0f, bool ring = false) {
            t.primary_key = p; t.secondary_key = s; t.wheel_key = w;
            t.primary_scale = ps; t.secondary_scale = ss; t.has_angle_ring = ring;
        };
        if (tool_id == "edit.extrude" || tool_id == "poly.extrude") set_map("shift", "", "", 1.0f);
        else if (tool_id == "poly.inset") set_map("inset", "", "", 0.8f);
        else if (tool_id == "edit.bevel" || tool_id == "poly.bevel") {
            if (tool_id == "edit.bevel" && tool_pipe_.selection_mode == SelectionMode::Edge)
                set_map("inset", "profile", "segments", 0.5f, 1.0f);
            else if (tool_id == "edit.bevel" && tool_pipe_.selection_mode == SelectionMode::Vertex)
                set_map("width", "", "", 0.6f);
            else
                set_map("shift", "inset", "segments", 1.0f, 0.7f);
        }
        else if (tool_id == "edge.bevel") set_map("inset", "profile", "segments", 0.5f, 1.0f);
        else if (tool_id == "vert.bevel") set_map("width", "", "", 0.6f);
        else if (tool_id == "edit.extend") set_map("offset", "", "", 1.0f);
        else if (tool_id == "edit.thicken") set_map("offset", "", "", 0.5f);
        else if (tool_id == "vert.extrude") set_map("shift", "width", "", 1.0f, 0.5f);
        else if (tool_id == "edit.loop_slice" || tool_id == "edge.add_loop") set_map("slide", "pinch", "count", 0.6f, 1.0f);
        else if (tool_id == "edit.slice") set_map("offset", "angle", "", 1.0f, 90.0f, true);
        else if (tool_id == "edit.axis_slice") set_map("nx", "ny", "nz", 4.0f, 4.0f);
        else if (tool_id == "edge.slide") set_map("factor", "", "", 1.2f);
        else if (tool_id == "poly.bridge") set_map("twist", "segments", "segments", 120.0f, 4.0f, true);
        else if (tool_id == "edge.bridge") set_map("segments", "", "segments", 6.0f);
        else if (tool_id == "poly.spikey") set_map("strength", "", "", 1.0f);
        else if (tool_id == "vert.merge" || tool_id == "edit.cleanup") set_map("distance", "", "", 0.1f);
        else if (tool_id == "vert.set_pos") set_map("value", "", "", 1.0f);
        else if (tool_id == "edge.crease") set_map("weight", "", "", 100.0f);
        else if (tool_id == "poly.subdivide") set_map("levels", "", "levels", 2.0f);
        else if (tool_id == "dup.mirror") set_map("offset", "", "", 1.0f);
        else if (tool_id == "dup.clone" || tool_id == "dup.instance") set_map("offset_x", "count", "count", 2.0f, 4.0f);
        else if (tool_id == "dup.array") set_map("spacing", "nx", "nz", 2.0f, 4.0f);
        else if (tool_id == "dup.radial") set_map("radius", "count", "count", 2.0f, 6.0f, true);
        else if (tool_id == "dup.radial_sweep") set_map("angle", "screw", "steps", 180.0f, 1.0f, true);
        else if (tool_id == "def.push") set_map("distance", "", "", 0.5f);
        else if (tool_id == "def.smooth") set_map("strength", "iterations", "iterations", 0.6f, 6.0f);
        else if (tool_id == "def.bend" || tool_id == "def.twist") set_map("angle", "", "", 120.0f, 1.0f, true);
        else if (tool_id == "def.taper" || tool_id == "xform.taper") set_map("factor", "", "", 1.0f);
        else if (tool_id == "def.vortex") set_map("angle", "radius", "", 150.0f, 2.0f, true);
        else if (tool_id == "def.magnet") set_map("dy", "dx", "", 1.0f, 1.0f);
        else if (tool_id == "poly.tris_to_quads") set_map("max_angle", "", "", 90.0f);
        else if (tool_id == "vert.loop_circle") set_map("influence", "", "", 1.0f);
        else if (tool_id == "prim.cube") set_map("size", "", "", 1.0f);
        else if (tool_id == "prim.sphere") set_map("radius", "", "segments", 1.0f);
        else if (tool_id == "prim.torus") set_map("major_r", "minor_r", "segments", 1.0f, 0.5f);
        else if (tool_id == "prim.cylinder" || tool_id == "prim.cone") set_map("height", "radius", "segments", 1.0f, 0.8f);
        else if (tool_id == "prim.capsule") set_map("height", "radius", "segments", 1.0f, 0.6f);
        else if (tool_id == "prim.plane") set_map("size", "", "subdivs", 2.0f);

        // Parse initial params (check bool before float since pybind11 casts bool->float!)
        for (auto item : initial_params) {
            std::string k = py::cast<std::string>(item.first);
            if (py::isinstance<py::bool_>(item.second)) {
                t.bool_params[k] = py::cast<bool>(item.second);
            } else {
                try {
                    t.params[k] = py::cast<float>(item.second);
                } catch (...) {}
            }
        }

        if (t.is_primitive) {
            float offset_x = static_cast<float>((scene_.instances.size() % 5) * 1.4f - 2.0f);
            PbrMaterial mat;
            mat.base_color = {0.66f, 0.70f, 0.76f, 1.0f};
            mat.metallic = 0.12f;
            mat.roughness = 0.38f;
            Transform xf = Transform::identity();
            xf.translation = {offset_x, 0.55f, 0.0f};
            std::string label = tool_id.substr(5);
            label[0] = static_cast<char>(std::toupper(label[0]));
            InstanceId id = scene_.add_primitive(label + "_" + std::to_string(scene_.instances.size() + 1),
                                                 HalfEdgeMesh::unit_cube(0.5f), mat, xf);
            t.target_instance = id;
            t.target_mesh = scene_.instances.get(id)->mesh;
            t.spawned_instances.push_back(id);
            t.spawned_meshes.push_back(t.target_mesh);
            selected_instance_ = id;
            selected_instances_.clear();
            selected_instances_.insert(id);
            mesh_selection_.clear();
            t.handle_origin = xf.translation;
            t.handle_normal = Vec3::unit_y();
            t.handle_tangent = Vec3::unit_x();
            t.handle_bitangent = Vec3::unit_z();
        } else {
            if (!selected_instance_) {
                out["message"] = "Select an item or component first";
                return out;
            }
            const SceneInstance* inst = scene_.instances.get(*selected_instance_);
            if (!inst) return out;
            const HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
            if (!mesh) return out;
            t.target_instance = *selected_instance_;
            t.target_mesh = inst->mesh;
            t.base_mesh = *mesh;
            t.base_selection = mesh_selection_;

            // Compute 3D handle anchor from active selection centroid & average normal
            Mat4 world = inst->transform.to_matrix();
            Vec3 origin = mesh->bounds().transform(world).center();
            Vec3 normal = Vec3::unit_y();
            if (!mesh_selection_.faces.empty()) {
                Vec3 cs = Vec3::zero(), ns = Vec3::zero();
                size_t cnt = 0;
                for (FaceId fid : mesh_selection_.faces) {
                    if (!mesh->faces.contains(fid)) continue;
                    auto fverts = mesh->face_vertices(fid);
                    if (!fverts.empty()) {
                        Vec3 fc = Vec3::zero();
                        for (VertexId fv : fverts) fc += mesh->vertices[fv].position;
                        cs += world.transform_point3(fc / static_cast<float>(fverts.size()));
                    }
                    ns += world.transform_vector3(mesh->face_normal(fid)).normalized();
                    ++cnt;
                }
                if (cnt > 0) origin = cs / static_cast<float>(cnt);
                if (ns.length_squared() > 1.0e-4f) normal = ns.normalized();
            } else if (!mesh_selection_.edges.empty() || !mesh_selection_.vertices.empty()) {
                auto vs = mesh_selection_.affected_vertices(*mesh);
                if (!vs.empty()) {
                    Vec3 cs = Vec3::zero();
                    for (VertexId vid : vs) {
                        if (const Vertex* v = mesh->vertices.get(vid)) cs += world.transform_point3(v->position);
                    }
                    origin = cs / static_cast<float>(vs.size());
                }
            }
            Vec3 ref = (std::abs(normal.y) < 0.9f) ? Vec3::unit_y() : Vec3::unit_x();
            t.handle_origin = origin;
            t.handle_normal = normal;
            t.handle_tangent = ref.cross(normal).normalized();
            t.handle_bitangent = normal.cross(t.handle_tangent).normalized();
        }

        active_tool_ = std::move(t);
        auto ev = evaluate_active_tool();
        out["ok"] = true;
        out["message"] = ev.empty() ? ("Active tool: " + tool_id) : ev;
        out["params"] = active_tool_params_dict();
        return out;
    }

    py::dict update_interactive_tool_params(const py::dict& params) {
        py::dict out;
        out["ok"] = false;
        if (!active_tool_.active) return out;
        for (auto item : params) {
            std::string k = py::cast<std::string>(item.first);
            if (py::isinstance<py::bool_>(item.second)) {
                active_tool_.bool_params[k] = py::cast<bool>(item.second);
            } else {
                try {
                    active_tool_.params[k] = py::cast<float>(item.second);
                } catch (...) {}
            }
        }
        std::string msg = evaluate_active_tool();
        out["ok"] = true;
        out["message"] = msg;
        out["params"] = active_tool_params_dict();
        return out;
    }

    py::dict get_tool_handle_screen_data(int pane_id, float width, float height) const {
        py::dict out;
        out["visible"] = false;
        if (!active_tool_.active) return out;

        float safe_w = std::max(width, 1.0f);
        float safe_h = std::max(height, 1.0f);
        const OrbitCamera& cam = pane_ref(pane_id).camera;
        Mat4 vp = cam.view_proj(safe_w / safe_h);

        auto orig_px = project_to_screen(active_tool_.handle_origin, vp, safe_w, safe_h);
        if (!orig_px) return out;

        float dist = cam.orthographic
                         ? std::max(cam.distance, 0.5f)
                         : std::max(cam.eye().distance(active_tool_.handle_origin), 0.25f);
        float handle_world = dist * std::tan(cam.fov_y * 0.5f) * 2.0f * (78.0f / safe_h);
        Vec3 tip_p = active_tool_.handle_origin + active_tool_.handle_normal * handle_world;
        Vec3 tip_s = active_tool_.handle_origin + active_tool_.handle_tangent * (handle_world * 0.85f);

        auto p_px = project_to_screen(tip_p, vp, safe_w, safe_h).value_or(*orig_px);
        auto s_px = project_to_screen(tip_s, vp, safe_w, safe_h).value_or(*orig_px);

        out["visible"] = true;
        out["tool_id"] = active_tool_.tool_id;
        out["origin_px"] = *orig_px;
        out["primary_px"] = p_px;
        out["secondary_px"] = s_px;
        out["has_primary"] = !active_tool_.primary_key.empty();
        out["has_secondary"] = !active_tool_.secondary_key.empty();
        out["primary_key"] = active_tool_.primary_key;
        out["secondary_key"] = active_tool_.secondary_key;
        out["primary_val"] = active_tool_.params.count(active_tool_.primary_key)
                                 ? active_tool_.params.at(active_tool_.primary_key) : 0.0f;
        out["secondary_val"] = active_tool_.params.count(active_tool_.secondary_key)
                                   ? active_tool_.params.at(active_tool_.secondary_key) : 0.0f;
        out["has_angle_ring"] = active_tool_.has_angle_ring;
        out["dragging"] = active_tool_.dragging;
        out["readout"] = active_tool_.readout.empty() ? active_tool_.last_summary : active_tool_.readout;

        if (active_tool_.has_angle_ring) {
            py::list ring;
            float rr = handle_world * 0.72f;
            for (int i = 0; i <= 32; ++i) {
                float a = kTau * static_cast<float>(i) / 32.0f;
                Vec3 wp = active_tool_.handle_origin +
                          (active_tool_.handle_tangent * std::cos(a) +
                           active_tool_.handle_bitangent * std::sin(a)) * rr;
                ring.append(project_to_screen(wp, vp, safe_w, safe_h).value_or(*orig_px));
            }
            out["ring_pts"] = ring;
        }
        return out;
    }

    bool begin_tool_handle_drag(int pane_id, const std::string& part,
                                float ndc_x, float ndc_y, float aspect) {
        if (!active_tool_.active) return false;
        const OrbitCamera& cam = pane_ref(pane_id).camera;
        auto ray = cam.screen_ray(ndc_x, ndc_y, std::max(aspect, 0.05f));
        if (!ray) return false;
        active_tool_.dragging = true;
        active_tool_.drag_part = part;
        active_tool_.start_ndc_x = ndc_x;
        active_tool_.start_ndc_y = ndc_y;
        Vec3 ax = (part == "secondary") ? active_tool_.handle_tangent : active_tool_.handle_normal;
        active_tool_.start_axis_t = ray_closest_param_on_axis(*ray, active_tool_.handle_origin, ax);
        active_tool_.start_primary_val = active_tool_.params.count(active_tool_.primary_key)
                                             ? active_tool_.params[active_tool_.primary_key] : 0.0f;
        active_tool_.start_secondary_val = active_tool_.params.count(active_tool_.secondary_key)
                                               ? active_tool_.params[active_tool_.secondary_key] : 0.0f;
        return true;
    }

    py::dict update_tool_handle_drag(int pane_id, float ndc_x, float ndc_y, float aspect,
                                     bool snap_override = false) {
        py::dict out;
        out["ok"] = false;
        if (!active_tool_.active || !active_tool_.dragging) return out;
        const OrbitCamera& cam = pane_ref(pane_id).camera;
        auto ray = cam.screen_ray(ndc_x, ndc_y, std::max(aspect, 0.05f));
        if (!ray) return out;

        char buf[96]{};
        if (active_tool_.drag_part == "primary" && !active_tool_.primary_key.empty()) {
            float t = ray_closest_param_on_axis(*ray, active_tool_.handle_origin, active_tool_.handle_normal);
            float dt = (t - active_tool_.start_axis_t) * active_tool_.primary_scale;
            float val = active_tool_.start_primary_val + dt;
            if (snap_override) val = std::round(val * 20.0f) / 20.0f;
            val = clamp_tool_param(active_tool_.primary_key, val);
            active_tool_.params[active_tool_.primary_key] = val;
            std::snprintf(buf, sizeof(buf), "%s: %.3f", active_tool_.primary_key.c_str(), val);
        } else if (active_tool_.drag_part == "secondary" && !active_tool_.secondary_key.empty()) {
            float t = ray_closest_param_on_axis(*ray, active_tool_.handle_origin, active_tool_.handle_tangent);
            float dt = (t - active_tool_.start_axis_t) * active_tool_.secondary_scale;
            float val = active_tool_.start_secondary_val + dt;
            if (snap_override) val = std::round(val * 20.0f) / 20.0f;
            val = clamp_tool_param(active_tool_.secondary_key, val);
            active_tool_.params[active_tool_.secondary_key] = val;
            std::snprintf(buf, sizeof(buf), "%s: %.3f", active_tool_.secondary_key.c_str(), val);
        } else if (!active_tool_.primary_key.empty()) {
            // Modo-style viewport haul: horizontal drag drives primary parameter!
            float dx = (ndc_x - active_tool_.start_ndc_x) * 1.4f;
            float val = active_tool_.start_primary_val + dx * active_tool_.primary_scale;
            if (snap_override) val = std::round(val * 20.0f) / 20.0f;
            val = clamp_tool_param(active_tool_.primary_key, val);
            active_tool_.params[active_tool_.primary_key] = val;
            std::snprintf(buf, sizeof(buf), "%s: %.3f", active_tool_.primary_key.c_str(), val);
        }
        active_tool_.readout = buf;
        evaluate_active_tool();

        out["ok"] = true;
        out["readout"] = active_tool_.readout;
        out["params"] = active_tool_params_dict();
        return out;
    }

    py::dict end_tool_handle_drag() {
        py::dict out;
        if (active_tool_.active) {
            active_tool_.dragging = false;
            out["ok"] = true;
            out["params"] = active_tool_params_dict();
        } else {
            out["ok"] = false;
        }
        return out;
    }

    py::dict adjust_tool_wheel_param(int delta_steps) {
        py::dict out;
        out["ok"] = false;
        if (!active_tool_.active || active_tool_.wheel_key.empty()) return out;
        float cur = active_tool_.params.count(active_tool_.wheel_key)
                        ? active_tool_.params[active_tool_.wheel_key] : 2.0f;
        float nv = clamp_tool_param(active_tool_.wheel_key, cur + static_cast<float>(delta_steps));
        active_tool_.params[active_tool_.wheel_key] = nv;
        active_tool_.readout = active_tool_.wheel_key + ": " + std::to_string(static_cast<int>(nv));
        evaluate_active_tool();
        out["ok"] = true;
        out["params"] = active_tool_params_dict();
        out["readout"] = active_tool_.readout;
        return out;
    }

    py::dict commit_interactive_tool() {
        py::dict out;
        out["ok"] = false;
        if (!active_tool_.active) return out;
        std::string msg = active_tool_.last_summary.empty()
                              ? ("Committed " + active_tool_.tool_id)
                              : ("Committed " + active_tool_.last_summary);
        if (!active_tool_.is_primitive && !active_tool_.is_duplicate_op) {
            if (HalfEdgeMesh* m = scene_.meshes.get(active_tool_.target_mesh)) {
                undo_stack_.push_mesh_snapshot(active_tool_.target_mesh, active_tool_.base_mesh, *m);
                subd_cages_.erase(active_tool_.target_mesh);
                mesh_selection_.clear();
                blas_cache_.erase(active_tool_.target_mesh);
            }
        }
        active_tool_ = ActiveInteractiveTool{};
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        out["ok"] = true;
        out["message"] = msg;
        return out;
    }

    py::dict cancel_interactive_tool() {
        py::dict out;
        out["ok"] = false;
        if (!active_tool_.active) return out;
        std::string tid = active_tool_.tool_id;
        if (active_tool_.is_primitive || active_tool_.is_duplicate_op) {
            clear_spawned_tool_preview();
        } else {
            if (HalfEdgeMesh* m = scene_.meshes.get(active_tool_.target_mesh)) {
                *m = std::move(active_tool_.base_mesh);
                m->dirty = MeshDirtyFlags::all();
                m->generation += 1;
                mesh_selection_ = active_tool_.base_selection;
                blas_cache_.erase(active_tool_.target_mesh);
            }
        }
        active_tool_ = ActiveInteractiveTool{};
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        out["ok"] = true;
        out["message"] = "Cancelled " + tid;
        return out;
    }

    // ------------------------------------------------------------------
    // UV Editor Support API
    // ------------------------------------------------------------------
    py::dict get_active_mesh_uvs() const {
        py::dict out;
        out["item_name"] = "";
        py::list edges;
        py::list sel_polys;
        const HalfEdgeMesh* m = active_mesh();
        if (m && selected_instance_) {
            if (const SceneInstance* inst = scene_.instances.get(*selected_instance_)) {
                out["item_name"] = inst->name;
            }
            m->faces.for_each([&](FaceId fid, const Face&) {
                auto hes = m->face_half_edges(fid);
                if (hes.size() < 3) return;
                py::list poly_uvs;
                bool all_zero = true;
                for (HalfEdgeId hid : hes) {
                    if (const HalfEdge* he = m->half_edges.get(hid)) {
                        if (std::abs(he->uv.x) > 1.0e-5f || std::abs(he->uv.y) > 1.0e-5f) all_zero = false;
                        poly_uvs.append(std::array<float, 2>{he->uv.x, he->uv.y});
                    }
                }
                (void)all_zero;
                for (size_t i = 0; i < poly_uvs.size(); ++i) {
                    py::list seg;
                    seg.append(poly_uvs[i]);
                    seg.append(poly_uvs[(i + 1) % poly_uvs.size()]);
                    edges.append(seg);
                }
                if (mesh_selection_.faces.count(fid)) {
                    sel_polys.append(poly_uvs);
                }
            });
        }
        out["edges"] = edges;
        out["selected_polys"] = sel_polys;
        return out;
    }

    py::dict project_active_mesh_uvs(const std::string& mode = "box") {
        py::dict out;
        out["ok"] = false;
        if (!selected_instance_) { out["message"] = "No selected item"; return out; }
        SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return out;
        HalfEdgeMesh* m = scene_.meshes.get(inst->mesh);
        if (!m) return out;
        HalfEdgeMesh before = *m;
        if (project_mesh_uvs(*m, mode)) {
            undo_stack_.push_mesh_snapshot(inst->mesh, std::move(before), *m);
            out["ok"] = true;
            out["message"] = "Projected UVs (" + mode + ") on " + inst->name;
        }
        return out;
    }

    // ------------------------------------------------------------------
    // Legacy Quick Nudge + Unified Undo/Redo
    // ------------------------------------------------------------------
    bool nudge_selection(float dx, float dy, float dz) {
        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            return apply_numeric_transform(dx, dy, dz, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f);
        }
        if (!selected_instance_) return false;
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return false;
        HalfEdgeMesh* mesh = scene_.meshes.get(inst->mesh);
        if (!mesh) return false;

        MeshSelection active_sel = mesh_selection_;
        if (active_sel.empty()) {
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
        std::unordered_set<InstanceId> before_ids;
        for (InstanceId id : scene_.instances.keys()) before_ids.insert(id);
        if (undo_stack_.undo_scene(scene_, selected_instance_)) {
            for (auto it = selected_instances_.begin(); it != selected_instances_.end();) {
                if (!scene_.instances.contains(*it)) it = selected_instances_.erase(it);
                else ++it;
            }
            std::vector<InstanceId> restored;
            for (InstanceId id : scene_.instances.keys()) {
                if (!before_ids.count(id)) restored.push_back(id);
            }
            if (!restored.empty()) {
                selected_instances_.clear();
                for (InstanceId id : restored) selected_instances_.insert(id);
                selected_instance_ = restored.front();
                mesh_selection_.clear();
            } else if (selected_instance_ && !scene_.instances.contains(*selected_instance_)) {
                mesh_selection_.clear();
                if (!selected_instances_.empty()) selected_instance_ = *selected_instances_.begin();
                else selected_instance_.reset();
            }
            blas_cache_.clear();
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
            return true;
        }
        return false;
    }

    bool redo() {
        if (undo_stack_.redo_scene(scene_, selected_instance_)) {
            for (auto it = selected_instances_.begin(); it != selected_instances_.end();) {
                if (!scene_.instances.contains(*it)) it = selected_instances_.erase(it);
                else ++it;
            }
            if (selected_instance_ && !scene_.instances.contains(*selected_instance_)) {
                mesh_selection_.clear();
                if (!selected_instances_.empty()) selected_instance_ = *selected_instances_.begin();
                else selected_instance_.reset();
            }
            blas_cache_.clear();
            tlas_dirty_ = true;
            falloff_dirty_ = true;
            overlay_dirty_ = true;
            return true;
        }
        return false;
    }

    size_t undo_depth() const { return undo_stack_.undo_depth(); }
    size_t redo_depth() const { return undo_stack_.redo_depth(); }

    // ------------------------------------------------------------------
    // Async I/O & Multi-Viewport Zero-Copy Render
    // ------------------------------------------------------------------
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
                selected_instances_.clear();
                selected_instances_.insert(id);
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
        return render_pane(0, renderer_.width(), renderer_.height(), false);
    }

    bool attach_pane_native_surface(int pane_id, uint64_t native_handle, uint32_t width, uint32_t height) {
        return renderer_.attach_native_surface(pane_id, native_handle, std::max(width, 1u), std::max(height, 1u));
    }

    void detach_pane_native_surface(int pane_id) {
        renderer_.detach_native_surface(pane_id);
    }

    bool has_pane_native_surface(int pane_id) const {
        return renderer_.has_native_surface(pane_id);
    }

    void set_pane_overlay_ui_state(int pane_id, const py::dict& d) {
        auto& ui = pane_ref(pane_id).overlay_ui;
        auto get_str = [&](const char* k, const std::string& def) -> std::string {
            if (!d.contains(k)) return def;
            try { return py::cast<std::string>(d[k]); } catch (...) { return def; }
        };
        if (d.contains("gizmo_mode")) ui.gizmo_mode = get_str("gizmo_mode", ui.gizmo_mode);
        if (d.contains("hovered_gizmo_axis")) ui.hovered_gizmo_axis = get_str("hovered_gizmo_axis", ui.hovered_gizmo_axis);
        if (d.contains("active_gizmo_axis")) ui.active_gizmo_axis = get_str("active_gizmo_axis", ui.active_gizmo_axis);
        if (d.contains("active_tool_id")) ui.active_tool_id = get_str("active_tool_id", ui.active_tool_id);
        if (d.contains("active_tool_label")) ui.active_tool_label = get_str("active_tool_label", ui.active_tool_label);
        if (d.contains("active_tool_param_label")) ui.active_tool_param_label = get_str("active_tool_param_label", ui.active_tool_param_label);
        if (d.contains("active_tool_param_value")) ui.active_tool_param_value = get_str("active_tool_param_value", ui.active_tool_param_value);
        if (d.contains("active_handle_part")) ui.active_handle_part = get_str("active_handle_part", ui.active_handle_part);
        if (d.contains("marquee_active")) ui.marquee_active = param_bool(d, "marquee_active", ui.marquee_active);
        if (d.contains("marquee_x0")) ui.marquee_x0 = param_float(d, "marquee_x0", ui.marquee_x0);
        if (d.contains("marquee_y0")) ui.marquee_y0 = param_float(d, "marquee_y0", ui.marquee_y0);
        if (d.contains("marquee_x1")) ui.marquee_x1 = param_float(d, "marquee_x1", ui.marquee_x1);
        if (d.contains("marquee_y1")) ui.marquee_y1 = param_float(d, "marquee_y1", ui.marquee_y1);
        if (d.contains("show_hud")) ui.show_hud = param_bool(d, "show_hud", ui.show_hud);
        if (d.contains("hud_mode_label")) ui.hud_mode_label = get_str("hud_mode_label", ui.hud_mode_label);
        if (d.contains("hud_stats_text")) ui.hud_stats_text = get_str("hud_stats_text", ui.hud_stats_text);
        if (d.contains("hud_backend_label")) ui.hud_backend_label = get_str("hud_backend_label", ui.hud_backend_label);
        if (d.contains("hud_banner_text")) ui.hud_banner_text = get_str("hud_banner_text", ui.hud_banner_text);
    }

    py::dict render_pane_native(int pane_id, uint32_t width, uint32_t height) {
        uint32_t w = std::max(width, 1u);
        uint32_t h = std::max(height, 1u);
        if (renderer_.width() != w || renderer_.height() != h) {
            renderer_.resize(w, h);
        }
        auto& pane = pane_ref(pane_id);
        OrbitCamera prev_cam = scene_.camera;
        ShadingMode prev_shading = scene_.shading_mode;
        scene_.camera = pane.camera;
        scene_.shading_mode = pane.shading;

        RenderGraphConfig eff_cfg = build_pane_render_cfg(pane);
        overlay_dirty_ = false;
        rebuild_selection_overlay(pane_id, static_cast<float>(w), static_cast<float>(h), eff_cfg.display, true);
        sync_scene_with_falloff();

        RenderStats stats = renderer_.render_scene_to_surface(pane_id, scene_, selected_instance_, eff_cfg);
        if (pane_id != 0) {
            scene_.camera = prev_cam;
            scene_.shading_mode = prev_shading;
        }
        return stats_to_dict(stats);
    }

    py::tuple render_pane(int pane_id, uint32_t width, uint32_t height, bool gpu_overlays = false) {
        uint32_t w = std::max(width, 1u);
        uint32_t h = std::max(height, 1u);
        if (renderer_.width() != w || renderer_.height() != h) {
            renderer_.resize(w, h);
        }

        auto& pane = pane_ref(pane_id);
        OrbitCamera prev_cam = scene_.camera;
        ShadingMode prev_shading = scene_.shading_mode;

        scene_.camera = pane.camera;
        scene_.shading_mode = pane.shading;

        RenderGraphConfig eff_cfg = build_pane_render_cfg(pane);

        // Always rebuild screen-space thickness overlays for the active pane camera & resolution
        overlay_dirty_ = false;
        rebuild_selection_overlay(pane_id, static_cast<float>(w), static_cast<float>(h), eff_cfg.display, gpu_overlays);
        sync_scene_with_falloff();

        RenderStats stats = renderer_.render_scene(scene_, selected_instance_, eff_cfg);

        if (pane_id != 0) {
            scene_.camera = prev_cam;
            scene_.shading_mode = prev_shading;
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

    RenderGraphConfig build_pane_render_cfg(const ViewportPaneState& pane) const {
        RenderGraphConfig eff_cfg = render_cfg_;
        eff_cfg.show_grid = pane.show_grid;
        if (pane.use_local_bg) {
            eff_cfg.bg_color = {pane.local_bg_color[0], pane.local_bg_color[1], pane.local_bg_color[2], 1.0f};
        }
        if (pane.use_local_grid) {
            eff_cfg.grid = pane.local_grid;
        }
        if (pane.use_local_display) {
            eff_cfg.display = pane.local_display;
        }
        if (pane.use_local_lighting) {
            eff_cfg.lighting = pane.local_lighting;
        }
        if (pane.use_local_exposure) {
            eff_cfg.exposure = pane.local_exposure;
        }
        eff_cfg.render_preview_mode = pane.render_preview_mode;
        eff_cfg.selected_instances.assign(selected_instances_.begin(), selected_instances_.end());
        eff_cfg.item_mode_active = (tool_pipe_.selection_mode == SelectionMode::Item);
        return eff_cfg;
    }

    void sync_scene_with_falloff() {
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

    const HalfEdgeMesh* active_mesh() const {
        if (!selected_instance_) return nullptr;
        const SceneInstance* inst = scene_.instances.get(*selected_instance_);
        if (!inst) return nullptr;
        return scene_.meshes.get(inst->mesh);
    }

    static float clamp_tool_param(const std::string& key, float val) {
        if (key == "segments" || key == "count" || key == "steps" || key == "iterations") {
            return std::clamp(std::round(val), 1.0f, 32.0f);
        }
        if (key == "subdivs") return std::clamp(std::round(val), 1.0f, 24.0f);
        if (key == "nx" || key == "ny" || key == "nz") return std::clamp(std::round(val), 1.0f, 12.0f);
        if (key == "levels") return std::clamp(std::round(val), 1.0f, 3.0f);
        if (key == "profile" || key == "influence") return std::clamp(val, 0.0f, 1.0f);
        if (key == "slide") return std::clamp(val, -0.46f, 0.46f);
        if (key == "pinch") return std::clamp(val, -0.8f, 0.8f);
        if (key == "factor") return std::clamp(val, -0.95f, 0.95f);
        if (key == "inset" || key == "width") return std::clamp(val, 0.002f, 0.8f);
        if (key == "size" || key == "radius" || key == "major_r" || key == "minor_r" || key == "height") {
            return std::clamp(val, 0.05f, 10.0f);
        }
        if (key == "distance") return std::clamp(val, -3.0f, 3.0f);
        if (key == "strength") return std::clamp(val, 0.02f, 1.0f);
        if (key == "weight") return std::clamp(val, 0.0f, 100.0f);
        if (key == "angle") return std::clamp(val, -360.0f, 360.0f);
        if (key == "max_angle") return std::clamp(val, 1.0f, 179.0f);
        return val;
    }

    py::dict active_tool_params_dict() const {
        py::dict d;
        for (const auto& [k, v] : active_tool_.params) d[k.c_str()] = v;
        for (const auto& [k, v] : active_tool_.bool_params) d[k.c_str()] = v;
        return d;
    }

    void clear_spawned_tool_preview() {
        for (InstanceId iid : active_tool_.spawned_instances) {
            scene_.instances.erase(iid);
            selected_instances_.erase(iid);
        }
        for (MeshId mid : active_tool_.spawned_meshes) {
            if (mid != active_tool_.target_mesh || active_tool_.is_primitive) {
                scene_.meshes.erase(mid);
                blas_cache_.erase(mid);
            }
        }
        active_tool_.spawned_instances.clear();
        active_tool_.spawned_meshes.clear();
        if (active_tool_.is_primitive && selected_instance_ && *selected_instance_ == active_tool_.target_instance) {
            auto keys = scene_.instances.keys();
            selected_instance_ = keys.empty() ? std::nullopt : std::optional<InstanceId>(keys.back());
            if (selected_instance_) selected_instances_.insert(*selected_instance_);
        }
    }

    float tparam(const char* key, float def) const {
        auto it = active_tool_.params.find(key);
        return (it != active_tool_.params.end()) ? it->second : def;
    }

    bool tbool(const char* key, bool def) const {
        auto it = active_tool_.bool_params.find(key);
        return (it != active_tool_.bool_params.end()) ? it->second : def;
    }

    std::string evaluate_active_tool() {
        if (!active_tool_.active) return "";
        const std::string& tid = active_tool_.tool_id;

        if (active_tool_.is_primitive) {
            HalfEdgeMesh* m = scene_.meshes.get(active_tool_.target_mesh);
            if (!m) return "Missing primitive mesh";
            if (tid == "prim.cube") *m = HalfEdgeMesh::unit_cube(tparam("size", 0.5f));
            else if (tid == "prim.sphere") *m = HalfEdgeMesh::uv_sphere(tparam("radius", 0.6f), static_cast<size_t>(std::max(6.0f, tparam("segments", 28.0f))), 18);
            else if (tid == "prim.torus") *m = HalfEdgeMesh::torus(tparam("major_r", 0.6f), tparam("minor_r", 0.2f), static_cast<size_t>(std::max(6.0f, tparam("segments", 28.0f))), 16);
            else if (tid == "prim.cylinder") *m = HalfEdgeMesh::cylinder(tparam("radius", 0.45f), tparam("height", 1.1f), static_cast<size_t>(std::max(3.0f, tparam("segments", 24.0f))));
            else if (tid == "prim.cone") *m = make_cone(tparam("radius", 0.5f), tparam("height", 1.1f), static_cast<size_t>(std::max(3.0f, tparam("segments", 24.0f))));
            else if (tid == "prim.capsule") *m = make_capsule(tparam("radius", 0.35f), tparam("height", 1.2f), static_cast<size_t>(std::max(6.0f, tparam("segments", 24.0f))), 8);
            else if (tid == "prim.plane") {
                size_t sd = static_cast<size_t>(std::max(1.0f, tparam("subdivs", 8.0f)));
                *m = HalfEdgeMesh::plane_grid(tparam("size", 3.0f), sd, sd);
            }
            m->dirty = MeshDirtyFlags::all();
            m->generation += 1;
            blas_cache_.erase(active_tool_.target_mesh);
            tlas_dirty_ = true;
            overlay_dirty_ = true;
            active_tool_.last_summary = tid;
            return active_tool_.last_summary;
        }

        if (active_tool_.is_duplicate_op) {
            clear_spawned_tool_preview();
            const SceneInstance* inst = scene_.instances.get(active_tool_.target_instance);
            if (!inst) return "No source item";
            Transform base_xf = inst->transform;
            MaterialId base_mat = inst->material;
            std::string base_name = inst->name;
            MeshId src_mid = inst->mesh;
            bool instanced = (tid == "dup.instance") || tbool("instanced", true);

            auto spawn = [&](const Transform& xf, const std::string& suffix) {
                MeshId target_mid = src_mid;
                if (!instanced) {
                    target_mid = scene_.meshes.insert(active_tool_.base_mesh);
                    active_tool_.spawned_meshes.push_back(target_mid);
                }
                SceneInstance ni;
                ni.name = base_name + suffix;
                ni.mesh = target_mid;
                ni.material = base_mat;
                ni.transform = xf;
                InstanceId nid = scene_.instances.insert(std::move(ni));
                active_tool_.spawned_instances.push_back(nid);
            };
            if (tid == "dup.clone" || tid == "dup.instance") {
                int cnt = std::clamp(static_cast<int>(std::round(tparam("count", 3.0f))), 1, 32);
                float dx = tparam("offset_x", 1.5f), dy = tparam("offset_y", 0.0f), dz = tparam("offset_z", 0.0f);
                for (int i = 1; i <= cnt; ++i) {
                    Transform xf = base_xf;
                    xf.translation += Vec3{dx * i, dy * i, dz * i};
                    spawn(xf, (instanced ? "_Inst" : "_Clone") + std::to_string(i));
                }
            } else if (tid == "dup.array") {
                int nx = std::clamp(static_cast<int>(std::round(tparam("nx", 3.0f))), 1, 12);
                int ny = std::clamp(static_cast<int>(std::round(tparam("ny", 1.0f))), 1, 12);
                int nz = std::clamp(static_cast<int>(std::round(tparam("nz", 3.0f))), 1, 12);
                float sp = tparam("spacing", 1.6f);
                for (int ix = 0; ix < nx; ++ix)
                    for (int iy = 0; iy < ny; ++iy)
                        for (int iz = 0; iz < nz; ++iz) {
                            if (ix == 0 && iy == 0 && iz == 0) continue;
                            Transform xf = base_xf;
                            xf.translation += Vec3{ix * sp, iy * sp, iz * sp};
                            spawn(xf, "_Arr_" + std::to_string(ix) + "_" + std::to_string(iz));
                        }
            } else if (tid == "dup.radial") {
                int cnt = std::clamp(static_cast<int>(std::round(tparam("count", 6.0f))), 2, 32);
                float rad = tparam("radius", 2.0f);
                for (int i = 1; i < cnt; ++i) {
                    float ang = kTau * static_cast<float>(i) / static_cast<float>(cnt);
                    Transform xf = base_xf;
                    xf.translation = base_xf.translation + Vec3{std::cos(ang) * rad, 0.0f, std::sin(ang) * rad};
                    xf.rotation = (Quat::from_rotation_y(-ang) * base_xf.rotation).normalized();
                    spawn(xf, "_Rad" + std::to_string(i));
                }
            }
            tlas_dirty_ = true;
            overlay_dirty_ = true;
            active_tool_.last_summary = tid + " (" + std::to_string(active_tool_.spawned_instances.size()) + " copies)";
            return active_tool_.last_summary;
        }

        // Standard direct-modeling & deformer preview from base_mesh snapshot
        HalfEdgeMesh* dst = scene_.meshes.get(active_tool_.target_mesh);
        if (!dst) return "Missing target mesh";
        const HalfEdgeMesh& src = active_tool_.base_mesh;
        const MeshSelection& sel = active_tool_.base_selection;
        ToolPipe pipe = tool_pipe_;
        pipe.falloff = current_falloff_for_active();

        if (tid == "edge.crease") {
            HalfEdgeMesh tmp = src;
            float w = tparam("weight", 80.0f);
            if (w > 1.0f) w *= 0.01f;
            op_set_edge_crease(tmp, sel, w);
            *dst = std::move(tmp);
            dst->dirty = MeshDirtyFlags::all();
            dst->generation += 1;
            active_tool_.last_summary = "Edge Crease (" + std::to_string(static_cast<int>(w * 100.0f)) + "%)";
            return active_tool_.last_summary;
        }

        ModelingResult res{};
        if (tid == "edit.extrude" || tid == "poly.extrude") {
            res = op_extrude_polygons(src, sel, tparam("shift", 0.25f), tbool("group", true));
        } else if (tid == "poly.inset") {
            res = op_inset_polygons(src, sel, tparam("inset", 0.08f), tbool("group", true));
        } else if (tid == "edit.bevel") {
            if (tool_pipe_.selection_mode == SelectionMode::Vertex)
                res = op_bevel_vertices(src, sel, tparam("width", 0.08f));
            else if (tool_pipe_.selection_mode == SelectionMode::Edge)
                res = op_bevel_edges(src, sel, tparam("inset", 0.06f), static_cast<uint32_t>(tparam("segments", 2.0f)), tparam("profile", 0.5f));
            else
                res = op_bevel_polygons(src, sel, tparam("shift", 0.12f), tparam("inset", 0.06f), tbool("group", true), static_cast<uint32_t>(tparam("segments", 1.0f)));
        } else if (tid == "poly.bevel") {
            res = op_bevel_polygons(src, sel, tparam("shift", 0.12f), tparam("inset", 0.06f), tbool("group", true), static_cast<uint32_t>(tparam("segments", 1.0f)));
        } else if (tid == "edge.bevel") {
            res = op_bevel_edges(src, sel, tparam("inset", 0.06f), static_cast<uint32_t>(tparam("segments", 2.0f)), tparam("profile", 0.5f));
        } else if (tid == "vert.bevel") {
            res = op_bevel_vertices(src, sel, tparam("width", 0.08f));
        } else if (tid == "edit.extend") {
            res = op_edge_extend(src, sel, tparam("offset", 0.25f));
        } else if (tid == "edit.thicken") {
            res = op_thicken(src, tparam("offset", 0.08f));
        } else if (tid == "vert.extrude") {
            res = op_vertex_extrude(src, sel, tparam("shift", 0.20f), tparam("width", 0.10f));
        } else if (tid == "edit.loop_slice" || tid == "edge.add_loop") {
            res = op_loop_slice(src, sel, static_cast<uint32_t>(tparam("count", tid == "edge.add_loop" ? 1.0f : 2.0f)), tparam("pinch", 0.0f), tparam("slide", 0.0f));
        } else if (tid == "edit.slice") {
            Vec3 c = src.bounds().center();
            int ax = std::clamp(static_cast<int>(tparam("axis", 1.0f)), 0, 2);
            Vec3 n = (ax == 0) ? Vec3::unit_x() : ((ax == 2) ? Vec3::unit_z() : Vec3::unit_y());
            Vec3 rot_ax = (ax == 0) ? Vec3::unit_z() : Vec3::unit_x();
            n = Quat::from_axis_angle(rot_ax, to_radians(tparam("angle", 0.0f))).rotate_vec3(n).normalized();
            c += n * tparam("offset", 0.0f);
            auto pl = Plane::from_origin_normal(c, n);
            res = op_planar_slice(src, pl.value_or(Plane::world_xz()), static_cast<int>(tparam("clear_side", 0.0f)), tbool("fill_cap", false));
        } else if (tid == "edit.axis_slice") {
            res = op_axis_slice(src, static_cast<uint32_t>(tparam("nx", 2.0f)), static_cast<uint32_t>(tparam("ny", 2.0f)), static_cast<uint32_t>(tparam("nz", 2.0f)));
        } else if (tid == "edge.slide") {
            res = op_edge_slide(src, sel, tparam("factor", 0.25f));
        } else if (tid == "poly.bridge") {
            res = op_bridge_polygons(src, sel, static_cast<uint32_t>(tparam("segments", 2.0f)), tparam("twist", 0.0f));
        } else if (tid == "edge.bridge") {
            res = op_bridge_edges(src, sel, static_cast<uint32_t>(tparam("segments", 2.0f)));
        } else if (tid == "poly.spikey") {
            res = op_spikey(src, sel, tparam("strength", 0.18f));
        } else if (tid == "poly.tris_to_quads") {
            res = op_tris_to_quads(src, sel, tparam("max_angle", 40.0f));
        } else if (tid == "vert.loop_circle") {
            res = op_loop_circle(src, sel, tparam("influence", 1.0f));
        } else if (tid == "vert.merge") {
            res = op_merge_vertices(src, tparam("distance", 0.02f));
        } else if (tid == "edit.cleanup") {
            res = op_mesh_cleanup(src, tparam("distance", 0.001f));
        } else if (tid == "vert.set_pos") {
            res = op_set_vertex_position(src, sel, static_cast<int>(tparam("axis", 1.0f)), tparam("value", 0.0f));
        } else if (tid == "dup.mirror") {
            res = op_mirror_mesh(src, static_cast<int>(tparam("axis", 0.0f)), tbool("merge", true), tparam("offset", 0.0f));
        } else if (tid == "dup.radial_sweep") {
            res = op_radial_sweep(src, static_cast<uint32_t>(tparam("steps", 8.0f)), tparam("angle", 360.0f), static_cast<int>(tparam("axis", 1.0f)), tparam("screw", 0.0f));
        } else if (tid == "def.push") {
            res = op_deform_push(src, sel, pipe, tparam("distance", 0.08f));
        } else if (tid == "def.smooth") {
            res = op_deform_smooth(src, sel, pipe, static_cast<uint32_t>(tparam("iterations", 4.0f)), tparam("strength", 0.45f));
        } else if (tid == "def.bend") {
            res = op_deform_bend(src, sel, pipe, tparam("angle", 45.0f), static_cast<int>(tparam("axis", 1.0f)));
        } else if (tid == "def.twist") {
            res = op_deform_twist(src, sel, pipe, tparam("angle", 60.0f), static_cast<int>(tparam("axis", 1.0f)));
        } else if (tid == "def.taper" || tid == "xform.taper") {
            res = op_deform_taper(src, sel, pipe, tparam("factor", -0.35f), static_cast<int>(tparam("axis", 1.0f)));
        } else if (tid == "def.vortex") {
            res = op_deform_vortex(src, sel, pipe, tparam("angle", 90.0f), tparam("radius", 2.0f));
        } else if (tid == "def.magnet") {
            res = op_deform_magnet(src, sel, pipe, {tparam("dx", 0.0f), tparam("dy", 0.25f), tparam("dz", 0.0f)});
        } else if (tid == "poly.subdivide") {
            res = op_subdivide_catmull_clark(src, static_cast<uint32_t>(tparam("levels", 1.0f)), tbool("faceted", false));
        }

        if (res.modified) {
            *dst = std::move(res.mesh);
            dst->dirty = MeshDirtyFlags::all();
            dst->generation += 1;
            active_tool_.last_summary = res.summary;
        } else {
            *dst = src;
            dst->dirty = MeshDirtyFlags::all();
            dst->generation += 1;
            active_tool_.last_summary = res.summary;
        }
        blas_cache_.erase(active_tool_.target_mesh);
        tlas_dirty_ = true;
        falloff_dirty_ = true;
        overlay_dirty_ = true;
        return active_tool_.last_summary;
    }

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
        GizmoFrame gf = compute_gizmo_frame(
            scene_, selected_instances_, selected_instance_, mesh_selection_, tool_pipe_);
        if (gf.visible) {
            center = gf.origin;
        } else if (selected_instance_) {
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
        if (falloff_kind_ == FalloffKind::Cylindrical) {
            return Falloff::cylindrical(center, radial_radius_);
        }
        if (falloff_kind_ == FalloffKind::SoftSelect) {
            return Falloff::soft_select(center, radial_radius_);
        }
        return Falloff::radial(center, radial_radius_);
    }

    void rebuild_selection_overlay(int pane_id, float vp_w, float vp_h, const ViewportDisplaySettings& disp,
                                   bool gpu_overlays = false) {
        std::vector<OverlayVertex> tris;
        std::vector<OverlayVertex> lines;
        auto& pane = pane_ref(pane_id);
        const OrbitCamera& cam = pane.camera;
        Vec3 eye = cam.eye();
        Mat4 vp_mat = cam.view_proj(std::max(vp_w, 1.0f) / std::max(vp_h, 1.0f));
        auto to_eye_at = [&](const Vec3& p) {
            return cam.orthographic ? (eye - cam.target).normalized() : (eye - p).normalized();
        };

        auto to_lin = [](float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 2.2f); };
        const std::array<float, 4> sel_col = {
            to_lin(disp.selection_color[0]) * 1.35f,
            to_lin(disp.selection_color[1]) * 1.35f,
            to_lin(disp.selection_color[2]) * 1.35f,
            1.0f,
        };
        const std::array<float, 4> sel_box_col = {
            to_lin(disp.selection_box_color[0]) * 1.35f,
            to_lin(disp.selection_box_color[1]) * 1.35f,
            to_lin(disp.selection_box_color[2]) * 1.35f,
            1.0f,
        };
        const std::array<float, 4> sel_fill = {
            to_lin(disp.selection_color[0]) * 1.15f,
            to_lin(disp.selection_color[1]) * 1.15f,
            to_lin(disp.selection_color[2]) * 1.15f,
            0.38f,
        };
        const std::array<float, 4> sel_border = {
            to_lin(disp.selection_color[0]) * 1.65f,
            to_lin(disp.selection_color[1]) * 1.65f,
            to_lin(disp.selection_color[2]) * 1.65f,
            1.0f,
        };
        const std::array<float, 4> wire_col = {
            to_lin(disp.wire_color[0]),
            to_lin(disp.wire_color[1]),
            to_lin(disp.wire_color[2]),
            0.68f,
        };
        const std::array<float, 4> vert_col = {
            to_lin(disp.vertex_color[0]),
            to_lin(disp.vertex_color[1]),
            to_lin(disp.vertex_color[2]),
            0.98f,
        };
        const std::array<float, 4> dark_border = {0.012f, 0.016f, 0.028f, 0.98f};
        const float edge_w = std::max(disp.edge_thickness, 0.8f);
        const float vert_sz = std::max(disp.vertex_point_size, 3.0f);

        // --- ITEM MODE: optional 3D selection box (corner brackets) + subtle cage ---
        if (tool_pipe_.selection_mode == SelectionMode::Item) {
            if (disp.show_selection_box) {
                for (InstanceId iid : selected_instances_) {
                    const SceneInstance* inst = scene_.instances.get(iid);
                    if (!inst || !scene_.is_instance_viewport_visible(*inst)) continue;
                    const HalfEdgeMesh* m = scene_.meshes.get(inst->mesh);
                    if (!m) continue;
                    Mat4 world = inst->transform.to_matrix();
                    Aabb wb = m->bounds().transform(world);
                    Vec3 mn = wb.min, mx = wb.max;
                    Vec3 sz = wb.size();
                    float mesh_min_ext = std::max(std::min({sz.x, sz.y, sz.z}), 0.05f);
                    float max_pull = mesh_min_ext * 0.008f;
                    float arm = std::max(std::min({sz.x, sz.y, sz.z}) * 0.22f, 0.08f);
                    Vec3 corners[8] = {
                        {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mn.x, mx.y, mn.z}, {mx.x, mx.y, mn.z},
                        {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mn.x, mx.y, mx.z}, {mx.x, mx.y, mx.z},
                    };
                    for (int ci = 0; ci < 8; ++ci) {
                        const Vec3& c = corners[ci];
                        float sx = (c.x == mn.x) ? arm : -arm;
                        float sy = (c.y == mn.y) ? arm : -arm;
                        float szv = (c.z == mn.z) ? arm : -arm;
                        append_thick_line(tris, c, {c.x + sx, c.y, c.z}, edge_w + 0.9f, sel_box_col, cam, vp_h, 0.004f, max_pull);
                        append_thick_line(tris, c, {c.x, c.y + sy, c.z}, edge_w + 0.9f, sel_box_col, cam, vp_h, 0.004f, max_pull);
                        append_thick_line(tris, c, {c.x, c.y, c.z + szv}, edge_w + 0.9f, sel_box_col, cam, vp_h, 0.004f, max_pull);
                    }
                    if (m->edges.size() <= 18000) {
                        std::array<float, 4> cage_col = {sel_box_col[0], sel_box_col[1], sel_box_col[2], 0.72f};
                        m->edges.for_each([&](EdgeId eid, const Edge&) {
                            if (auto pair = m->edge_vertices(eid)) {
                                Vec3 a = world.transform_point3(m->vertices[pair->first].position);
                                Vec3 b = world.transform_point3(m->vertices[pair->second].position);
                                lines.push_back(make_ov(a, cage_col));
                                lines.push_back(make_ov(b, cage_col));
                            }
                        });
                    }
                }
            }
        } else if (selected_instance_) {
            const SceneInstance* inst = scene_.instances.get(*selected_instance_);
            const HalfEdgeMesh* mesh = (inst && scene_.is_instance_viewport_visible(*inst))
                                           ? scene_.meshes.get(inst->mesh)
                                           : nullptr;
            if (inst && mesh) {
                Mat4 world = inst->transform.to_matrix();
                Vec3 sz = mesh->bounds().transform(world).size();
                float mesh_min_ext = std::max(std::min({sz.x, sz.y, sz.z}), 0.05f);
                float max_pull = mesh_min_ext * 0.006f;

                // Precompute world-space face normals for front-facing culling (stops back-edge bleed-through!)
                std::vector<Vec3> face_wn(mesh->faces.slot_count(), Vec3::zero());
                mesh->faces.for_each([&](FaceId fid, const Face&) {
                    face_wn[fid.index] = world.transform_vector3(mesh->face_normal(fid)).normalize_or_zero();
                });

                auto edge_is_front = [&](EdgeId eid, const Vec3& mid) -> bool {
                    const Edge* e = mesh->edges.get(eid);
                    if (!e) return false;
                    const HalfEdge* he = mesh->half_edges.get(e->half_edge);
                    if (!he || !he->twin.has_value()) return true;
                    const HalfEdge* tw = mesh->half_edges.get(*he->twin);
                    if (!tw) return true;
                    Vec3 te = to_eye_at(mid);
                    if (he->face.index < face_wn.size() && face_wn[he->face.index].dot(te) > -0.18f) return true;
                    if (tw->face.index < face_wn.size() && face_wn[tw->face.index].dot(te) > -0.18f) return true;
                    return false;
                };

                // Estimate average projected edge length in pixels for zoom-out density attenuation
                float sum_px = 0.0f;
                int sample_cnt = 0;
                size_t total_e = mesh->edges.size();
                size_t stride = std::max<size_t>(1, total_e / 128);
                size_t e_idx = 0;
                mesh->edges.for_each([&](EdgeId eid, const Edge&) {
                    if ((e_idx++ % stride) != 0 || sample_cnt >= 128) return;
                    if (auto pair = mesh->edge_vertices(eid)) {
                        Vec3 a = world.transform_point3(mesh->vertices[pair->first].position);
                        Vec3 b = world.transform_point3(mesh->vertices[pair->second].position);
                        auto sa = project_to_screen(a, vp_mat, vp_w, vp_h);
                        auto sb = project_to_screen(b, vp_mat, vp_w, vp_h);
                        if (sa && sb) {
                            sum_px += std::hypot((*sb)[0] - (*sa)[0], (*sb)[1] - (*sa)[1]);
                            ++sample_cnt;
                        }
                    }
                });
                float avg_edge_px = (sample_cnt > 0) ? (sum_px / static_cast<float>(sample_cnt)) : 40.0f;

                // --- VERTEX MODE: front-facing edge cage + density-attenuated vertex dots + bright selected verts ---
                if (tool_pipe_.selection_mode == SelectionMode::Vertex) {
                    std::vector<uint8_t> vert_front(mesh->vertices.slot_count(), 0);
                    if (mesh->edges.size() <= 30000) {
                        std::array<float, 4> vw = {wire_col[0], wire_col[1], wire_col[2], 0.45f};
                        mesh->edges.for_each([&](EdgeId eid, const Edge&) {
                            if (auto pair = mesh->edge_vertices(eid)) {
                                Vec3 a = world.transform_point3(mesh->vertices[pair->first].position);
                                Vec3 b = world.transform_point3(mesh->vertices[pair->second].position);
                                if (edge_is_front(eid, (a + b) * 0.5f)) {
                                    vert_front[pair->first.index] = 1;
                                    vert_front[pair->second.index] = 1;
                                    lines.push_back(make_ov(a, vw));
                                    lines.push_back(make_ov(b, vw));
                                }
                            }
                        });
                    } else {
                        std::fill(vert_front.begin(), vert_front.end(), 1);
                    }
                    if (mesh->vertices.size() <= 35000) {
                        float v_scale = std::clamp(avg_edge_px / 10.0f, 0.25f, 1.0f);
                        bool draw_border = (avg_edge_px >= 10.0f);
                        std::array<float, 4> v_fade = {
                            vert_col[0], vert_col[1], vert_col[2],
                            vert_col[3] * std::clamp(avg_edge_px / 8.0f, 0.35f, 1.0f),
                        };
                        mesh->vertices.for_each([&](VertexId vid, const Vertex& v) {
                            Vec3 p = world.transform_point3(v.position);
                            bool is_sel = mesh_selection_.vertices.count(vid) > 0;
                            if (is_sel) {
                                append_vertex_dot(tris, p, vert_sz * 1.55f, sel_col, dark_border, cam, vp_h, max_pull * 1.25f, true);
                            } else if (vid.index < vert_front.size() && vert_front[vid.index]) {
                                append_vertex_dot(tris, p, vert_sz * v_scale, v_fade, dark_border, cam, vp_h, max_pull, draw_border);
                            }
                        });
                    }
                }
                // --- EDGE MODE: front-facing edges with zoom-out attenuation + bright thick selected edges ---
                else if (tool_pipe_.selection_mode == SelectionMode::Edge) {
                    if (mesh->edges.size() <= 24000) {
                        mesh->edges.for_each([&](EdgeId eid, const Edge&) {
                            if (mesh_selection_.edges.count(eid)) return;
                            if (auto pair = mesh->edge_vertices(eid)) {
                                Vec3 a = world.transform_point3(mesh->vertices[pair->first].position);
                                Vec3 b = world.transform_point3(mesh->vertices[pair->second].position);
                                if (!edge_is_front(eid, (a + b) * 0.5f)) return;
                                auto sa = project_to_screen(a, vp_mat, vp_w, vp_h);
                                auto sb = project_to_screen(b, vp_mat, vp_w, vp_h);
                                float len_px = (sa && sb)
                                                   ? std::hypot((*sb)[0] - (*sa)[0], (*sb)[1] - (*sa)[1])
                                                   : avg_edge_px;
                                if (len_px < 9.0f) {
                                    float fa = std::clamp(len_px / 9.0f, 0.35f, 1.0f);
                                    lines.push_back(make_ov(a, {wire_col[0], wire_col[1], wire_col[2], wire_col[3] * fa}));
                                    lines.push_back(make_ov(b, {wire_col[0], wire_col[1], wire_col[2], wire_col[3] * fa}));
                                } else {
                                    append_thick_line(tris, a, b, edge_w, wire_col, cam, vp_h, 0.0012f, max_pull);
                                }
                            }
                        });
                    }
                    for (EdgeId eid : mesh_selection_.edges) {
                        if (auto pair = mesh->edge_vertices(eid)) {
                            Vec3 a = world.transform_point3(mesh->vertices[pair->first].position);
                            Vec3 b = world.transform_point3(mesh->vertices[pair->second].position);
                            append_thick_line(tris, a, b, edge_w + 1.9f, sel_col, cam, vp_h, 0.003f, max_pull * 1.25f);
                            append_vertex_dot(tris, a, std::max(vert_sz * 0.75f, 4.0f), sel_border, dark_border, cam, vp_h, max_pull * 1.35f, avg_edge_px >= 8.0f);
                            append_vertex_dot(tris, b, std::max(vert_sz * 0.75f, 4.0f), sel_border, dark_border, cam, vp_h, max_pull * 1.35f, avg_edge_px >= 8.0f);
                        }
                    }
                }
                // --- POLYGON MODE: front-facing topology edges (matches Vertex mode in Solid Blender) + selected faces ---
                else if (tool_pipe_.selection_mode == SelectionMode::Polygon) {
                    if (mesh->edges.size() <= 30000) {
                        std::array<float, 4> pw = {wire_col[0], wire_col[1], wire_col[2], 0.45f};
                        mesh->edges.for_each([&](EdgeId eid, const Edge&) {
                            if (auto pair = mesh->edge_vertices(eid)) {
                                Vec3 a = world.transform_point3(mesh->vertices[pair->first].position);
                                Vec3 b = world.transform_point3(mesh->vertices[pair->second].position);
                                if (edge_is_front(eid, (a + b) * 0.5f)) {
                                    lines.push_back(make_ov(a, pw));
                                    lines.push_back(make_ov(b, pw));
                                }
                            }
                        });
                    }
                    for (FaceId fid : mesh_selection_.faces) {
                        auto verts = mesh->face_vertices(fid);
                        if (verts.size() < 3) continue;
                        Vec3 p0 = world.transform_point3(mesh->vertices[verts[0]].position);
                        for (size_t i = 1; i + 1 < verts.size(); ++i) {
                            Vec3 p1 = world.transform_point3(mesh->vertices[verts[i]].position);
                            Vec3 p2 = world.transform_point3(mesh->vertices[verts[i + 1]].position);
                            tris.push_back(make_ov(p0, sel_fill));
                            tris.push_back(make_ov(p1, sel_fill));
                            tris.push_back(make_ov(p2, sel_fill));
                        }
                        for (size_t i = 0; i < verts.size(); ++i) {
                            Vec3 a = world.transform_point3(mesh->vertices[verts[i]].position);
                            Vec3 b = world.transform_point3(mesh->vertices[verts[(i + 1) % verts.size()]].position);
                            append_thick_line(tris, a, b, edge_w + 1.3f, sel_border, cam, vp_h, 0.0025f, max_pull * 1.25f);
                        }
                    }
                }
            }
        }

        // --- Active Interactive Tool 3D Guide (Slice / Mirror plane quad) ---
        if (active_tool_.active && (active_tool_.tool_id == "edit.slice" || active_tool_.tool_id == "dup.mirror")) {
            Vec3 c = active_tool_.handle_origin;
            Vec3 n = active_tool_.handle_normal;
            if (active_tool_.tool_id == "dup.mirror") {
                int ax = std::clamp(static_cast<int>(tparam("axis", 0.0f)), 0, 2);
                n = (ax == 0) ? Vec3::unit_x() : ((ax == 2) ? Vec3::unit_z() : Vec3::unit_y());
                c = Vec3::zero();
                c[ax] = tparam("offset", 0.0f);
            } else {
                int ax = std::clamp(static_cast<int>(tparam("axis", 1.0f)), 0, 2);
                n = (ax == 0) ? Vec3::unit_x() : ((ax == 2) ? Vec3::unit_z() : Vec3::unit_y());
                Vec3 rot_ax = (ax == 0) ? Vec3::unit_z() : Vec3::unit_x();
                n = Quat::from_axis_angle(rot_ax, to_radians(tparam("angle", 0.0f))).rotate_vec3(n).normalized();
                c = active_tool_.base_mesh.bounds().center() + n * tparam("offset", 0.0f);
            }
            Vec3 ref = (std::abs(n.y) < 0.9f) ? Vec3::unit_y() : Vec3::unit_x();
            Vec3 u = ref.cross(n).normalized() * 1.4f;
            Vec3 v = n.cross(u).normalized() * 1.4f;
            std::array<float, 4> pf = {0.25f, 0.72f, 1.0f, 0.22f};
            std::array<float, 4> pe = {0.35f, 0.85f, 1.0f, 0.92f};
            Vec3 q0 = c - u - v, q1 = c + u - v, q2 = c + u + v, q3 = c - u + v;
            tris.push_back(make_ov(q0, pf));
            tris.push_back(make_ov(q1, pf));
            tris.push_back(make_ov(q2, pf));
            tris.push_back(make_ov(q0, pf));
            tris.push_back(make_ov(q2, pf));
            tris.push_back(make_ov(q3, pf));
            append_thick_line(tris, q0, q1, 1.8f, pe, cam, vp_h, 0.002f);
            append_thick_line(tris, q1, q2, 1.8f, pe, cam, vp_h, 0.002f);
            append_thick_line(tris, q2, q3, 1.8f, pe, cam, vp_h, 0.002f);
            append_thick_line(tris, q3, q0, 1.8f, pe, cam, vp_h, 0.002f);
        }

        // --- Optional C++ GPU-rendered gizmo, tool handle, marquee, axis tripod & bitmap HUD ---
        if (gpu_overlays) {
            PaneOverlayUiState ui = pane.overlay_ui;
            if (ui.gizmo_mode.empty() || ui.gizmo_mode == "none") {
                ui.gizmo_mode = transform_tool_to_str(transform_tool_);
            }
            if (active_tool_.active) {
                ui.tool_has_handle = true;
                ui.handle_origin = active_tool_.handle_origin;
                ui.handle_axis = active_tool_.handle_normal;
                ui.handle_distance = active_tool_.primary_key.empty() ? 0.0f : tparam(active_tool_.primary_key.c_str(), 0.25f);
                if (ui.active_tool_param_label.empty()) ui.active_tool_param_label = active_tool_.primary_key;
                if (ui.active_tool_param_value.empty()) ui.active_tool_param_value = active_tool_.readout;
            }
            GizmoFrame gf = compute_gizmo_frame(
                scene_, selected_instances_, selected_instance_, mesh_selection_, tool_pipe_);
            int vw = static_cast<int>(std::max(vp_w, 1.0f));
            int vh = static_cast<int>(std::max(vp_h, 1.0f));
            if (gf.visible && !active_tool_.active) {
                append_gpu_transform_gizmo(tris, lines, cam, vw, vh, gf, ui);
            }
            if (ui.tool_has_handle) {
                append_gpu_tool_handle(tris, lines, cam, vw, vh, ui);
            }
            std::string view_lbl;
            switch (cam.view_type) {
                case CameraViewType::Perspective: view_lbl = "PERSPECTIVE"; break;
                case CameraViewType::Top: view_lbl = "TOP"; break;
                case CameraViewType::Bottom: view_lbl = "BOTTOM"; break;
                case CameraViewType::Front: view_lbl = "FRONT"; break;
                case CameraViewType::Back: view_lbl = "BACK"; break;
                case CameraViewType::Right: view_lbl = "RIGHT"; break;
                case CameraViewType::Left: view_lbl = "LEFT"; break;
            }
            append_gpu_marquee_and_hud(tris, lines, cam, vw, vh, ui, view_lbl);
        }

        renderer_.set_selection_overlay(tris, lines);
    }

    ViewportRenderer renderer_;
    Scene scene_;
    std::array<ViewportPaneState, 4> panes_{};
    ScenePreset preset_ = ScenePreset::StudioShowcase;
    RenderGraphConfig render_cfg_{};
    ToolPipe tool_pipe_{};
    TransformToolMode transform_tool_ = TransformToolMode::Move;
    FalloffKind falloff_kind_ = FalloffKind::None;
    float radial_radius_ = 1.4f;
    bool falloff_dirty_ = true;

    std::optional<InstanceId> selected_instance_;
    std::unordered_set<InstanceId> selected_instances_;
    MeshSelection mesh_selection_;
    std::unordered_map<std::string, std::pair<SelectionMode, MeshSelection>> selection_sets_;
    std::unordered_map<MeshId, HalfEdgeMesh> subd_cages_;
    ActiveGizmoDrag drag_{};
    ActiveInteractiveTool active_tool_{};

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
    m.doc() = "MatCAD C++20 Core Engine (HalfEdgeMesh, Phase 2 Direct Modeling, Gizmos, Selection Engine, Vulkan 1.3 & DirectX 12)";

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
        .def("select_item", &EngineSession::select_item,
             py::arg("raw_id"), py::arg("additive") = false)
        .def("clear_item_selection", &EngineSession::clear_item_selection)
        .def("delete_item", &EngineSession::delete_item)
        .def("delete_items", &EngineSession::delete_items)
        .def("delete_selected_items", &EngineSession::delete_selected_items)
        .def("set_item_visible", &EngineSession::set_item_visible)
        .def("set_item_render_enabled", &EngineSession::set_item_render_enabled)
        .def("set_item_collection", &EngineSession::set_item_collection)
        .def("list_collections", &EngineSession::list_collections)
        .def("create_collection", &EngineSession::create_collection)
        .def("set_collection_active", &EngineSession::set_collection_active)
        .def("set_collection_visible", &EngineSession::set_collection_visible)
        .def("set_collection_render_enabled", &EngineSession::set_collection_render_enabled)
        .def("list_lights", &EngineSession::list_lights)
        .def("set_light_visible", &EngineSession::set_light_visible)
        .def("set_light_render_enabled", &EngineSession::set_light_render_enabled)
        .def("set_item_position", &EngineSession::set_item_position)
        .def("set_item_rotation", &EngineSession::set_item_rotation)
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
        .def("set_global_display_settings", &EngineSession::set_global_display_settings)
        .def("get_global_display_settings", &EngineSession::get_global_display_settings)
        .def("set_global_lighting_settings", &EngineSession::set_global_lighting_settings)
        .def("get_global_lighting_settings", &EngineSession::get_global_lighting_settings)
        .def("set_pane_settings", &EngineSession::set_pane_settings)
        .def("get_pane_settings", &EngineSession::get_pane_settings)
        .def("reset_pane_settings", &EngineSession::reset_pane_settings)
        // Tool Pipe & Workplane
        .def("set_selection_mode", &EngineSession::set_selection_mode)
        .def("get_selection_mode", &EngineSession::get_selection_mode)
        .def("set_transform_tool", &EngineSession::set_transform_tool)
        .def("get_transform_tool", &EngineSession::get_transform_tool)
        .def("set_action_center", &EngineSession::set_action_center)
        .def("set_falloff", &EngineSession::set_falloff)
        .def("set_symmetry", &EngineSession::set_symmetry)
        .def("set_snapping", &EngineSession::set_snapping,
             py::arg("mode"), py::arg("step") = 0.25f)
        .def("align_workplane_to_selection", &EngineSession::align_workplane_to_selection)
        .def("align_workplane_to_view", &EngineSession::align_workplane_to_view)
        .def("reset_workplane", &EngineSession::reset_workplane)
        .def("save_workplane", &EngineSession::save_workplane)
        .def("restore_workplane", &EngineSession::restore_workplane)
        .def("list_workplanes", &EngineSession::list_workplanes)
        // Selection Toolset
        .def("clear_component_selection", &EngineSession::clear_component_selection)
        .def("selection_counts", &EngineSession::selection_counts)
        .def("select_all", &EngineSession::select_all)
        .def("invert_selection", &EngineSession::invert_selection)
        .def("grow_selection", &EngineSession::grow_selection)
        .def("shrink_selection", &EngineSession::shrink_selection)
        .def("select_connected", &EngineSession::select_connected)
        .def("select_loop", &EngineSession::select_loop)
        .def("select_ring", &EngineSession::select_ring)
        .def("select_between", &EngineSession::select_between)
        .def("select_boundary", &EngineSession::select_boundary)
        .def("convert_selection", &EngineSession::convert_selection)
        .def("save_selection_set", &EngineSession::save_selection_set)
        .def("restore_selection_set", &EngineSession::restore_selection_set)
        .def("delete_selection_set", &EngineSession::delete_selection_set)
        .def("list_selection_sets", &EngineSession::list_selection_sets)
        .def("box_select", &EngineSession::box_select,
             py::arg("pane_id"), py::arg("ndc_x0"), py::arg("ndc_y0"),
             py::arg("ndc_x1"), py::arg("ndc_y1"), py::arg("aspect"),
             py::arg("op") = "replace")
        .def("pick_at", &EngineSession::pick_at,
             py::arg("ndc_x"), py::arg("ndc_y"), py::arg("additive") = false)
        .def("pane_pick_at", &EngineSession::pane_pick_at,
             py::arg("pane_id"), py::arg("ndc_x"), py::arg("ndc_y"),
             py::arg("aspect"), py::arg("additive") = false,
             py::arg("vp_w") = 1280.0f, py::arg("vp_h") = 720.0f)
        // Interactive 3D Transform Gizmos
        .def("get_gizmo_screen_data", &EngineSession::get_gizmo_screen_data)
        .def("begin_gizmo_drag", &EngineSession::begin_gizmo_drag)
        .def("update_gizmo_drag", &EngineSession::update_gizmo_drag,
             py::arg("pane_id"), py::arg("ndc_x"), py::arg("ndc_y"),
             py::arg("aspect"), py::arg("snap_override") = false)
        .def("end_gizmo_drag", &EngineSession::end_gizmo_drag,
             py::arg("commit") = true)
        .def("begin_element_move", &EngineSession::begin_element_move)
        .def("apply_numeric_transform", &EngineSession::apply_numeric_transform)
        // Live Interactive Tool Handle Engine
        .def("is_interactive_tool_active", &EngineSession::is_interactive_tool_active)
        .def("begin_interactive_tool", &EngineSession::begin_interactive_tool,
             py::arg("tool_id"), py::arg("initial_params") = py::dict())
        .def("update_interactive_tool_params", &EngineSession::update_interactive_tool_params)
        .def("get_tool_handle_screen_data", &EngineSession::get_tool_handle_screen_data)
        .def("begin_tool_handle_drag", &EngineSession::begin_tool_handle_drag)
        .def("update_tool_handle_drag", &EngineSession::update_tool_handle_drag,
             py::arg("pane_id"), py::arg("ndc_x"), py::arg("ndc_y"),
             py::arg("aspect"), py::arg("snap_override") = false)
        .def("end_tool_handle_drag", &EngineSession::end_tool_handle_drag)
        .def("adjust_tool_wheel_param", &EngineSession::adjust_tool_wheel_param)
        .def("commit_interactive_tool", &EngineSession::commit_interactive_tool)
        .def("cancel_interactive_tool", &EngineSession::cancel_interactive_tool)
        // UV Editor API
        .def("get_active_mesh_uvs", &EngineSession::get_active_mesh_uvs)
        .def("project_active_mesh_uvs", &EngineSession::project_active_mesh_uvs,
             py::arg("mode") = "box")
        // Full Phase 2 Direct Modeling, Duplicate, Deform & Sub-D
        .def("run_modeling_op", &EngineSession::run_modeling_op,
             py::arg("op_name"), py::arg("params") = py::dict())
        .def("toggle_subd_preview", &EngineSession::toggle_subd_preview,
             py::arg("level") = 2)
        // Legacy Nudge + Unified Undo/Redo + I/O + Render + Native Swapchain
        .def("nudge_selection", &EngineSession::nudge_selection)
        .def("undo", &EngineSession::undo)
        .def("redo", &EngineSession::redo)
        .def("undo_depth", &EngineSession::undo_depth)
        .def("redo_depth", &EngineSession::redo_depth)
        .def("enqueue_import", &EngineSession::enqueue_import)
        .def("enqueue_export_selected", &EngineSession::enqueue_export_selected)
        .def("pending_io_count", &EngineSession::pending_io_count)
        .def("poll_io_events", &EngineSession::poll_io_events)
        .def("attach_pane_native_surface", &EngineSession::attach_pane_native_surface)
        .def("detach_pane_native_surface", &EngineSession::detach_pane_native_surface)
        .def("has_pane_native_surface", &EngineSession::has_pane_native_surface)
        .def("set_pane_overlay_ui_state", &EngineSession::set_pane_overlay_ui_state)
        .def("render_pane_native", &EngineSession::render_pane_native)
        .def("render_frame", &EngineSession::render_frame)
        .def("render_pane", &EngineSession::render_pane,
             py::arg("pane_id"), py::arg("width"), py::arg("height"), py::arg("gpu_overlays") = false)
        .def("save_screenshot_ppm", &EngineSession::save_screenshot_ppm);
}
