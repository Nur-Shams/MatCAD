#pragma once

#include "matcad/bvh.hpp"
#include "matcad/math.hpp"
#include "matcad/mesh.hpp"
#include "matcad/scene.hpp"

#include <cstdint>
#include <optional>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace matcad {

enum class SelectionMode : uint32_t {
    Vertex = 0,
    Edge = 1,
    Polygon = 2,
    Item = 3,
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

    float weight(const Vec3& pos) const;
};

struct ToolPipe {
    SelectionMode selection_mode = SelectionMode::Polygon;
    ActionCenter action_center = ActionCenter::Automatic;
    Falloff falloff = Falloff::none();
    Plane workplane = Plane::world_xz();
    bool symmetry_x = false;
};

struct BevelParams {
    float offset = 0.08f;
    uint32_t segments = 2;
    bool clamp_overlap = true;
    float profile = 0.5f;
};

struct VertexMoveDelta {
    std::vector<std::tuple<VertexId, Vec3, Vec3>> entries;

    bool apply(HalfEdgeMesh& mesh) const;
    bool undo(HalfEdgeMesh& mesh) const;
};

std::optional<VertexMoveDelta> translate_selection(
    HalfEdgeMesh& mesh,
    const MeshSelection& selection,
    const ToolPipe& pipe,
    const Vec3& delta);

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
    bool undo(HalfEdgeMesh& mesh);
    bool redo(HalfEdgeMesh& mesh);
    void clear() {
        past_.clear();
        future_.clear();
    }
    size_t undo_depth() const noexcept { return past_.size(); }
    size_t redo_depth() const noexcept { return future_.size(); }

private:
    std::vector<VertexMoveDelta> past_;
    std::vector<VertexMoveDelta> future_;
};

} // namespace matcad
