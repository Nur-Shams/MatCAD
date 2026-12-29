#pragma once

#include "matcad/math.hpp"
#include "matcad/slot_map.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace matcad {

inline constexpr size_t kDirtyChunkSize = 256;
inline constexpr float kSmoothCosThreshold = 0.57357645f; // cos(55 deg)

struct VertexTag {};
struct HalfEdgeTag {};
struct EdgeTag {};
struct FaceTag {};

using VertexId = SlotKey<VertexTag>;
using HalfEdgeId = SlotKey<HalfEdgeTag>;
using EdgeId = SlotKey<EdgeTag>;
using FaceId = SlotKey<FaceTag>;

struct MeshDirtyFlags {
    bool positions = false;
    bool normals = false;
    bool topology = false;
    bool uvs = false;

    static constexpr MeshDirtyFlags all() { return {true, true, true, true}; }
    bool any() const noexcept { return positions || normals || topology || uvs; }
};

struct DirtyChunkUpdate {
    std::vector<size_t> vertex_chunks;
    std::vector<size_t> wireframe_chunks;
};

struct Vertex {
    Vec3 position = Vec3::zero();
    std::optional<HalfEdgeId> outgoing;
};

struct HalfEdge {
    VertexId origin{};
    std::optional<HalfEdgeId> twin;
    HalfEdgeId next{};
    HalfEdgeId prev{};
    EdgeId edge{};
    FaceId face{};
    Vec2 uv{};
};

struct Edge {
    HalfEdgeId half_edge{};
    float crease = 0.0f;
};

struct Face {
    HalfEdgeId half_edge{};
    uint32_t material_slot = 0;
};

class HalfEdgeMesh;

struct RenderMeshData {
    std::vector<std::array<float, 3>> positions;
    std::vector<std::array<float, 3>> normals;
    std::vector<std::array<float, 2>> uvs;
    std::vector<uint32_t> indices;
    std::vector<FaceId> triangle_faces;
    std::vector<VertexId> corner_vertices;
    std::vector<std::array<float, 3>> wireframe_positions;
    std::vector<VertexId> wireframe_vertices;
    uint32_t sharp_wire_vertex_count = 0;
    Aabb bounds = Aabb::empty();

    std::vector<Vec3> triangle_normals;
    // Flat O(1) reverse maps indexed directly by VertexId::index (5-10x faster than hash maps).
    std::vector<std::vector<uint32_t>> vertex_to_corners;
    std::vector<std::vector<uint32_t>> vertex_to_wire;
    std::vector<std::vector<uint32_t>> vertex_to_triangles;
    std::vector<uint32_t> corner_to_triangle;

    DirtyChunkUpdate update_dirty_chunks(const HalfEdgeMesh& mesh);
    void update_positions_in_place(const HalfEdgeMesh& mesh);
};

class HalfEdgeMesh {
public:
    SlotMap<VertexTag, Vertex> vertices;
    SlotMap<HalfEdgeTag, HalfEdge> half_edges;
    SlotMap<EdgeTag, Edge> edges;
    SlotMap<FaceTag, Face> faces;
    uint64_t generation = 0;
    MeshDirtyFlags dirty{};
    std::unordered_set<VertexId> dirty_vertices;

    HalfEdgeMesh() = default;

    void clear_dirty();
    VertexId add_vertex(const Vec3& position);
    bool set_vertex_position(VertexId id, const Vec3& position);
    FaceId add_face(const std::vector<VertexId>& verts);

    static HalfEdgeMesh from_indexed_faces(
        const std::vector<Vec3>& positions,
        const std::vector<std::vector<size_t>>& face_indices);

    static HalfEdgeMesh from_indexed_faces_lenient(
        const std::vector<Vec3>& positions,
        const std::vector<std::vector<size_t>>& face_indices);

    std::vector<VertexId> face_vertices(FaceId face_id) const;
    std::vector<HalfEdgeId> face_half_edges(FaceId face_id) const;
    std::optional<std::pair<VertexId, VertexId>> edge_vertices(EdgeId edge_id) const;
    size_t triangle_count() const;
    Vec3 face_normal(FaceId face_id) const;
    Aabb bounds() const;
    RenderMeshData triangulate() const;

    /// Returns std::nullopt if valid, otherwise an error message describing the violated invariant.
    std::optional<std::string> validate() const;

    static HalfEdgeMesh unit_cube(float half_extent = 0.5f);
    static HalfEdgeMesh uv_sphere(float radius = 0.6f, size_t segments = 32, size_t rings = 20);
    static HalfEdgeMesh torus(float major_radius = 0.6f, float minor_radius = 0.2f,
                              size_t major_segments = 32, size_t minor_segments = 16);
    static HalfEdgeMesh cylinder(float radius = 0.4f, float height = 1.0f, size_t segments = 24);
    static HalfEdgeMesh plane_grid(float size = 4.0f, size_t sub_x = 8, size_t sub_z = 8);

private:
    static HalfEdgeMesh build_indexed_internal(
        const std::vector<Vec3>& positions,
        const std::vector<std::vector<size_t>>& face_indices,
        bool strict);
    void bump(MeshDirtyFlags flags);
};

} // namespace matcad
