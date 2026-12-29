#include "matcad/ops.hpp"

#include <algorithm>
#include <cmath>

namespace matcad {

namespace {

float point_segment_dist_sq(const Vec3& p, const Vec3& a, const Vec3& b) {
    Vec3 ab = b - a;
    float len_sq = ab.length_squared();
    if (len_sq <= 1.0e-12f) return p.distance_squared(a);
    float t = std::clamp((p - a).dot(ab) / len_sq, 0.0f, 1.0f);
    return p.distance_squared(a + ab * t);
}

std::pair<std::optional<VertexId>, std::optional<EdgeId>> nearest_face_components(
    const HalfEdgeMesh& mesh, FaceId face_id, const Vec3& local_point) {
    auto hes = mesh.face_half_edges(face_id);
    std::optional<VertexId> best_v;
    float best_vd = 0.0f;
    std::optional<EdgeId> best_e;
    float best_ed = 0.0f;

    for (HalfEdgeId he_id : hes) {
        const HalfEdge* he = mesh.half_edges.get(he_id);
        if (!he) continue;
        const HalfEdge* next_he = mesh.half_edges.get(he->next);
        if (!next_he) continue;
        const Vertex* va = mesh.vertices.get(he->origin);
        const Vertex* vb = mesh.vertices.get(next_he->origin);
        if (!va || !vb) continue;

        float vd = va->position.distance_squared(local_point);
        if (!best_v || vd < best_vd) {
            best_v = he->origin;
            best_vd = vd;
        }
        float ed = point_segment_dist_sq(local_point, va->position, vb->position);
        if (!best_e || ed < best_ed) {
            best_e = he->edge;
            best_ed = ed;
        }
    }
    return {best_v, best_e};
}

} // namespace

std::unordered_set<VertexId> MeshSelection::affected_vertices(const HalfEdgeMesh& mesh) const {
    auto out = vertices;
    for (EdgeId eid : edges) {
        if (const Edge* edge = mesh.edges.get(eid)) {
            if (const HalfEdge* he = mesh.half_edges.get(edge->half_edge)) {
                out.insert(he->origin);
                if (const HalfEdge* nxt = mesh.half_edges.get(he->next)) {
                    out.insert(nxt->origin);
                }
            }
        }
    }
    for (FaceId fid : faces) {
        for (VertexId vid : mesh.face_vertices(fid)) {
            out.insert(vid);
        }
    }
    return out;
}

float Falloff::weight(const Vec3& pos) const {
    switch (kind) {
        case FalloffKind::None:
            return 1.0f;
        case FalloffKind::Linear: {
            Vec3 seg = end - start;
            float len_sq = seg.length_squared();
            if (len_sq <= 1.0e-12f) return 1.0f;
            float t = std::clamp((pos - start).dot(seg) / len_sq, 0.0f, 1.0f);
            float inv = 1.0f - t;
            return inv * inv * (3.0f - 2.0f * inv);
        }
        case FalloffKind::Radial: {
            if (radius <= 1.0e-6f) return 1.0f;
            float d = (pos - center).length() / radius;
            float inv = std::clamp(1.0f - d, 0.0f, 1.0f);
            return inv * inv * (3.0f - 2.0f * inv);
        }
    }
    return 1.0f;
}

bool VertexMoveDelta::apply(HalfEdgeMesh& mesh) const {
    for (const auto& [vid, old_p, new_p] : entries) {
        (void)old_p;
        if (!mesh.set_vertex_position(vid, new_p)) return false;
    }
    return true;
}

bool VertexMoveDelta::undo(HalfEdgeMesh& mesh) const {
    for (const auto& [vid, old_p, new_p] : entries) {
        (void)new_p;
        if (!mesh.set_vertex_position(vid, old_p)) return false;
    }
    return true;
}

std::optional<VertexMoveDelta> translate_selection(
    HalfEdgeMesh& mesh,
    const MeshSelection& selection,
    const ToolPipe& pipe,
    const Vec3& delta) {
    auto verts = selection.affected_vertices(mesh);
    if (verts.empty()) return std::nullopt;

    VertexMoveDelta cmd;
    cmd.entries.reserve(verts.size());
    for (VertexId vid : verts) {
        const Vertex* v = mesh.vertices.get(vid);
        if (!v) continue;
        Vec3 old_pos = v->position;
        float w = pipe.falloff.weight(old_pos);
        if (std::abs(w) <= 1.0e-6f) continue;
        cmd.entries.emplace_back(vid, old_pos, old_pos + delta * w);
    }
    if (!cmd.apply(mesh)) return std::nullopt;
    return cmd;
}

std::vector<float> compute_corner_falloff(
    const std::vector<std::array<float, 3>>& positions,
    const ToolPipe& pipe,
    const Mat4& world_matrix) {
    if (pipe.falloff.kind == FalloffKind::None) {
        return std::vector<float>(positions.size(), 0.0f);
    }
    std::vector<float> out(positions.size(), 0.0f);
    for (size_t i = 0; i < positions.size(); ++i) {
        Vec3 wp = world_matrix.transform_point3(Vec3::from_array(positions[i]));
        out[i] = pipe.falloff.weight(wp);
    }
    return out;
}

std::optional<PickHit> pick_instance_blas(
    const Ray& ray,
    InstanceId instance_id,
    MeshId mesh_id,
    const HalfEdgeMesh& mesh,
    const Mat4& world_matrix,
    const LinearBvh& blas,
    const std::vector<FaceId>& triangle_faces,
    float max_dist) {
    Mat4 inv = world_matrix.inverse();
    Vec3 local_origin = inv.transform_point3(ray.origin);
    Vec3 local_dir = inv.transform_vector3(ray.direction);
    float dir_len = local_dir.length();
    if (dir_len <= 1.0e-8f) return std::nullopt;

    auto local_ray = Ray::create(local_origin, local_dir);
    if (!local_ray) return std::nullopt;
    auto hit = blas.intersect_ray(*local_ray, max_dist * dir_len);
    if (!hit) return std::nullopt;
    float world_t = hit->t / dir_len;
    if (world_t >= max_dist) return std::nullopt;

    Vec3 local_point = local_ray->at(hit->t);
    Vec3 world_point = ray.at(world_t);
    std::optional<FaceId> face_id;
    if (hit->prim_id < triangle_faces.size()) {
        face_id = triangle_faces[hit->prim_id];
    }

    std::optional<VertexId> vid;
    std::optional<EdgeId> eid;
    if (face_id) {
        auto [v, e] = nearest_face_components(mesh, *face_id, local_point);
        vid = v;
        eid = e;
    }

    return PickHit{world_t, local_point, world_point, instance_id, mesh_id, face_id, eid, vid};
}

void UndoStack::push_applied(VertexMoveDelta delta) {
    past_.push_back(std::move(delta));
    future_.clear();
}

bool UndoStack::undo(HalfEdgeMesh& mesh) {
    if (past_.empty()) return false;
    VertexMoveDelta d = std::move(past_.back());
    past_.pop_back();
    if (!d.undo(mesh)) return false;
    future_.push_back(std::move(d));
    return true;
}

bool UndoStack::redo(HalfEdgeMesh& mesh) {
    if (future_.empty()) return false;
    VertexMoveDelta d = std::move(future_.back());
    future_.pop_back();
    if (!d.apply(mesh)) return false;
    past_.push_back(std::move(d));
    return true;
}

} // namespace matcad
