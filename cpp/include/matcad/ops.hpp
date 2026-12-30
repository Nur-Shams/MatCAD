#pragma once

#include "matcad/bvh.hpp"
#include "matcad/math.hpp"
#include "matcad/mesh.hpp"
#include "matcad/scene.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace matcad {

enum class SelectionMode : uint32_t {
    Vertex = 0,
    Edge = 1,
    Polygon = 2,
    Item = 3,
};

enum class SelectionOp : uint32_t {
    Replace = 0,
    Add = 1,
    Subtract = 2,
};

enum class TransformToolMode : uint32_t {
    None = 0,
    Move = 1,
    Rotate = 2,
    Scale = 3,
    Combined = 4,
    ElementMove = 5,
};

enum class SymmetryAxis : uint32_t {
    None = 0,
    X = 1,
    Y = 2,
    Z = 3,
};

enum class SnapMode : uint32_t {
    None = 0,
    Grid = 1,
    Vertex = 2,
    Midpoint = 3,
};

struct MeshSelection {
    std::unordered_set<VertexId> vertices;
    std::unordered_set<EdgeId> edges;
    std::unordered_set<FaceId> faces;

    void clear() {
        vertices.clear();
        edges.clear();
        faces.clear();
    }

    bool empty() const noexcept {
        return vertices.empty() && edges.empty() && faces.empty();
    }

    std::unordered_set<VertexId> affected_vertices(const HalfEdgeMesh& mesh) const;
};

enum class ActionCenter : uint32_t {
    Automatic = 0,
    Selection = 1,
    Element = 2,
    Origin = 3,
    Local = 4,
    Pivot = 5,
    Screen = 6,
};

enum class FalloffKind : uint32_t {
    None = 0,
    Linear = 1,
    Radial = 2,
    Cylindrical = 3,
    SoftSelect = 4,
};

struct Falloff {
    FalloffKind kind = FalloffKind::None;
    Vec3 start = Vec3::zero();
    Vec3 end = Vec3::unit_y();
    Vec3 center = Vec3::zero();
    float radius = 1.4f;

    static Falloff none() { return {}; }
    static Falloff linear(const Vec3& s, const Vec3& e) {
        Falloff f;
        f.kind = FalloffKind::Linear;
        f.start = s;
        f.end = e;
        return f;
    }
    static Falloff radial(const Vec3& c, float r) {
        Falloff f;
        f.kind = FalloffKind::Radial;
        f.center = c;
        f.radius = r;
        return f;
    }
    static Falloff cylindrical(const Vec3& c, float r) {
        Falloff f;
        f.kind = FalloffKind::Cylindrical;
        f.center = c;
        f.radius = r;
        return f;
    }
    static Falloff soft_select(const Vec3& c, float r) {
        Falloff f;
        f.kind = FalloffKind::SoftSelect;
        f.center = c;
        f.radius = r;
        return f;
    }

    float weight(const Vec3& pos) const;
};

struct ToolPipe {
    SelectionMode selection_mode = SelectionMode::Polygon;
    ActionCenter action_center = ActionCenter::Automatic;
    Falloff falloff = Falloff::none();
    Plane workplane = Plane::world_xz();
    bool symmetry_x = false;
    SymmetryAxis symmetry_axis = SymmetryAxis::None;
    SnapMode snap_mode = SnapMode::None;
    float snap_step = 0.25f;
};

struct BevelParams {
    float offset = 0.08f;
    uint32_t segments = 2;
    bool clamp_overlap = true;
    float profile = 0.5f;
};

struct GizmoFrame {
    bool visible = false;
    Vec3 origin = Vec3::zero();
    Vec3 axis_x = Vec3::unit_x();
    Vec3 axis_y = Vec3::unit_y();
    Vec3 axis_z = Vec3::unit_z();
};

struct VertexMoveDelta {
    std::vector<std::tuple<VertexId, Vec3, Vec3>> entries;

    bool apply(HalfEdgeMesh& mesh) const;
    bool undo(HalfEdgeMesh& mesh) const;
};

struct InstanceTransformDelta {
    std::vector<std::tuple<InstanceId, Transform, Transform>> entries;

    bool apply(Scene& scene) const;
    bool undo(Scene& scene) const;
};

struct MeshSnapshotDelta {
    MeshId mesh_id{};
    HalfEdgeMesh before_mesh;
    HalfEdgeMesh after_mesh;

    bool apply(Scene& scene) const;
    bool undo(Scene& scene) const;
};

struct DeletedInstanceEntry {
    InstanceId id{};
    SceneInstance instance{};
};

struct InstanceDeleteDelta {
    mutable std::vector<DeletedInstanceEntry> entries;

    bool apply(Scene& scene) const;
    bool undo(Scene& scene) const;
};

using UndoEntry = std::variant<VertexMoveDelta, InstanceTransformDelta, MeshSnapshotDelta, InstanceDeleteDelta>;

std::optional<VertexMoveDelta> translate_selection(
    HalfEdgeMesh& mesh,
    const MeshSelection& selection,
    const ToolPipe& pipe,
    const Vec3& delta);

// Computes the 3D Action Center pivot and orientation axes for active Item or Component selection.
GizmoFrame compute_gizmo_frame(
    const Scene& scene,
    const std::unordered_set<InstanceId>& selected_instances,
    std::optional<InstanceId> active_instance,
    const MeshSelection& selection,
    const ToolPipe& pipe);

// Applies a world-space translation, axis-angle rotation, and/or basis-aligned scale to a vertex snapshot.
void apply_vertex_transform_from_snapshot(
    HalfEdgeMesh& mesh,
    const Mat4& world_matrix,
    const Mat4& inv_world_matrix,
    const std::vector<std::pair<VertexId, Vec3>>& base_positions,
    const GizmoFrame& frame,
    const ToolPipe& pipe,
    const Vec3& world_translate,
    const Quat& world_rotation,
    const Vec3& local_scale);

// --- Phase 2 Selection Engine ---
void select_all_components(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void invert_component_selection(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void grow_component_selection(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void shrink_component_selection(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void select_connected_components(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void select_component_loop(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void select_edge_ring(const HalfEdgeMesh& mesh, MeshSelection& selection);
void select_shortest_path(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void select_boundary_components(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection);
void convert_component_selection(
    const HalfEdgeMesh& mesh, SelectionMode from_mode, SelectionMode to_mode, MeshSelection& selection);
size_t box_select_components(
    const HalfEdgeMesh& mesh,
    const Mat4& world_matrix,
    const Mat4& view_proj,
    const Vec2& ndc_min,
    const Vec2& ndc_max,
    SelectionMode mode,
    SelectionOp op,
    MeshSelection& selection);

struct PickHit {
    float t = 0.0f;
    Vec3 local_point{};
    Vec3 world_point{};
    InstanceId instance_id{};
    MeshId mesh_id{};
    std::optional<FaceId> face_id;
    std::optional<EdgeId> edge_id;
    std::optional<VertexId> vertex_id;
};

std::vector<float> compute_corner_falloff(
    const std::vector<std::array<float, 3>>& positions,
    const ToolPipe& pipe,
    const Mat4& world_matrix);

std::optional<PickHit> pick_instance_blas(
    const Ray& ray,
    InstanceId instance_id,
    MeshId mesh_id,
    const HalfEdgeMesh& mesh,
    const Mat4& world_matrix,
    const LinearBvh& blas,
    const std::vector<FaceId>& triangle_faces,
    float max_dist);

class UndoStack {
public:
    void push_applied(VertexMoveDelta delta);
    void push_instance_transform(InstanceTransformDelta delta);
    void push_mesh_snapshot(MeshId mesh_id, HalfEdgeMesh before_mesh, HalfEdgeMesh after_mesh);
    void push_instance_delete(InstanceDeleteDelta delta);

    bool undo(HalfEdgeMesh& mesh);
    bool redo(HalfEdgeMesh& mesh);
    bool undo_scene(Scene& scene, std::optional<InstanceId> active_instance);
    bool redo_scene(Scene& scene, std::optional<InstanceId> active_instance);

    void clear() {
        past_.clear();
        future_.clear();
    }
    size_t undo_depth() const noexcept { return past_.size(); }
    size_t redo_depth() const noexcept { return future_.size(); }

private:
    std::vector<UndoEntry> past_;
    std::vector<UndoEntry> future_;
};

} // namespace matcad
