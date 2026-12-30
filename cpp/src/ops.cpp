#include "matcad/ops.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>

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

// Build fast vertex -> incident faces/edges adjacency maps for topological selection algorithms.
struct TopologyAdjacency {
    std::unordered_map<VertexId, std::vector<FaceId>> vert_faces;
    std::unordered_map<VertexId, std::vector<EdgeId>> vert_edges;
    std::unordered_map<VertexId, std::vector<VertexId>> vert_neighbors;
    std::unordered_map<EdgeId, std::vector<FaceId>> edge_faces;
};

TopologyAdjacency build_adjacency(const HalfEdgeMesh& mesh) {
    TopologyAdjacency adj;
    mesh.faces.for_each([&](FaceId fid, const Face&) {
        auto hes = mesh.face_half_edges(fid);
        for (HalfEdgeId hid : hes) {
            const HalfEdge* he = mesh.half_edges.get(hid);
            if (!he) continue;
            adj.vert_faces[he->origin].push_back(fid);
            adj.edge_faces[he->edge].push_back(fid);
        }
    });
    mesh.edges.for_each([&](EdgeId eid, const Edge&) {
        if (auto vp = mesh.edge_vertices(eid)) {
            adj.vert_edges[vp->first].push_back(eid);
            adj.vert_edges[vp->second].push_back(eid);
            adj.vert_neighbors[vp->first].push_back(vp->second);
            adj.vert_neighbors[vp->second].push_back(vp->first);
        }
    });
    return adj;
}

bool project_point_in_box(const Vec3& world_p, const Mat4& vp, const Vec2& ndc_min, const Vec2& ndc_max) {
    Vec4 clip = vp * Vec4{world_p.x, world_p.y, world_p.z, 1.0f};
    if (clip.w <= 1.0e-5f) return false;
    float inv_w = 1.0f / clip.w;
    float nx = clip.x * inv_w;
    float ny = clip.y * inv_w;
    float nz = clip.z * inv_w;
    return nz >= -0.001f && nz <= 1.001f &&
           nx >= ndc_min.x && nx <= ndc_max.x &&
           ny >= ndc_min.y && ny <= ndc_max.y;
}

float snap_scalar(float v, float step) {
    if (step <= 1.0e-5f) return v;
    return std::round(v / step) * step;
}

} // namespace

std::unordered_set<VertexId> MeshSelection::affected_vertices(const HalfEdgeMesh& mesh) const {
    auto out = vertices;
    for (EdgeId eid : edges) {
        if (auto vp = mesh.edge_vertices(eid)) {
            out.insert(vp->first);
            out.insert(vp->second);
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
        case FalloffKind::Cylindrical: {
            if (radius <= 1.0e-6f) return 1.0f;
            Vec3 diff = pos - center;
            float radial_d = std::sqrt(diff.x * diff.x + diff.z * diff.z) / radius;
            float inv = std::clamp(1.0f - radial_d, 0.0f, 1.0f);
            return inv * inv * (3.0f - 2.0f * inv);
        }
        case FalloffKind::SoftSelect: {
            if (radius <= 1.0e-6f) return 1.0f;
            float d = (pos - center).length() / radius;
            if (d >= 1.0f) return 0.0f;
            // Smooth Gaussian-like bell curve for soft selection
            float x = 1.0f - d * d;
            return x * x;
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

bool InstanceTransformDelta::apply(Scene& scene) const {
    for (const auto& [iid, old_t, new_t] : entries) {
        (void)old_t;
        if (SceneInstance* inst = scene.instances.get(iid)) {
            inst->transform = new_t;
        }
    }
    return true;
}

bool InstanceTransformDelta::undo(Scene& scene) const {
    for (const auto& [iid, old_t, new_t] : entries) {
        (void)new_t;
        if (SceneInstance* inst = scene.instances.get(iid)) {
            inst->transform = old_t;
        }
    }
    return true;
}

bool MeshSnapshotDelta::apply(Scene& scene) const {
    HalfEdgeMesh* m = scene.meshes.get(mesh_id);
    if (!m) return false;
    *m = after_mesh;
    m->dirty = MeshDirtyFlags::all();
    m->generation += 1;
    return true;
}

bool MeshSnapshotDelta::undo(Scene& scene) const {
    HalfEdgeMesh* m = scene.meshes.get(mesh_id);
    if (!m) return false;
    *m = before_mesh;
    m->dirty = MeshDirtyFlags::all();
    m->generation += 1;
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

GizmoFrame compute_gizmo_frame(
    const Scene& scene,
    const std::unordered_set<InstanceId>& selected_instances,
    std::optional<InstanceId> active_instance,
    const MeshSelection& selection,
    const ToolPipe& pipe) {
    GizmoFrame out{};

    // Resolve basis from Action Center / Workplane / Item rotation
    auto apply_local_basis = [&](const Transform& xf) {
        out.axis_x = xf.rotation.rotate_vec3(Vec3::unit_x()).normalized();
        out.axis_y = xf.rotation.rotate_vec3(Vec3::unit_y()).normalized();
        out.axis_z = xf.rotation.rotate_vec3(Vec3::unit_z()).normalized();
    };

    if (pipe.selection_mode == SelectionMode::Item) {
        std::vector<InstanceId> targets;
        for (InstanceId id : selected_instances) {
            const SceneInstance* inst = scene.instances.get(id);
            if (inst && scene.is_instance_viewport_visible(*inst)) {
                targets.push_back(id);
            }
        }
        if (targets.empty()) return out;

        Vec3 sum = Vec3::zero();
        for (InstanceId id : targets) {
            const SceneInstance* inst = scene.instances.get(id);
            if (!inst) continue;
            if (pipe.action_center == ActionCenter::Pivot || pipe.action_center == ActionCenter::Local) {
                sum += inst->transform.translation;
            } else {
                const HalfEdgeMesh* m = scene.meshes.get(inst->mesh);
                if (m && !m->vertices.empty()) {
                    sum += m->bounds().transform(inst->transform.to_matrix()).center();
                } else {
                    sum += inst->transform.translation;
                }
            }
        }
        out.visible = true;
        out.origin = (pipe.action_center == ActionCenter::Origin)
                         ? Vec3::zero()
                         : (sum / static_cast<float>(targets.size()));
        if (pipe.action_center == ActionCenter::Local) {
            if (const SceneInstance* inst = scene.instances.get(targets[0])) {
                apply_local_basis(inst->transform);
            }
        }
        return out;
    }

    // Component modes (Vertex / Edge / Polygon)
    if (!active_instance) return out;
    const SceneInstance* inst = scene.instances.get(*active_instance);
    if (!inst) return out;
    const HalfEdgeMesh* mesh = scene.meshes.get(inst->mesh);
    if (!mesh || mesh->vertices.empty()) return out;

    auto verts = selection.affected_vertices(*mesh);
    if (verts.empty()) {
        // No component selected yet — hide gizmo in component mode until a component is picked
        return out;
    }

    Mat4 world = inst->transform.to_matrix();
    Vec3 sum = Vec3::zero();
    size_t count = 0;
    for (VertexId vid : verts) {
        if (const Vertex* v = mesh->vertices.get(vid)) {
            sum += world.transform_point3(v->position);
            ++count;
        }
    }
    if (count == 0) return out;

    out.visible = true;
    if (pipe.action_center == ActionCenter::Origin) {
        out.origin = Vec3::zero();
    } else if (pipe.action_center == ActionCenter::Pivot) {
        out.origin = inst->transform.translation;
    } else {
        out.origin = sum / static_cast<float>(count);
    }

    if (pipe.action_center == ActionCenter::Local) {
        apply_local_basis(inst->transform);
    } else if (pipe.action_center == ActionCenter::Element && !selection.faces.empty()) {
        Vec3 avg_n = Vec3::zero();
        for (FaceId fid : selection.faces) {
            avg_n += world.transform_vector3(mesh->face_normal(fid)).normalized();
        }
        Vec3 ny = avg_n.normalized();
        if (ny.length_squared() > 0.5f) {
            Vec3 ref = (std::abs(ny.y) < 0.95f) ? Vec3::unit_y() : Vec3::unit_x();
            Vec3 nx = ref.cross(ny).normalized();
            Vec3 nz = nx.cross(ny).normalized();
            out.axis_x = nx;
            out.axis_y = ny;
            out.axis_z = nz;
        }
    } else if (pipe.workplane.normal.length_squared() > 0.5f &&
               pipe.workplane.normal.distance_squared(Vec3::unit_y()) > 1.0e-4f) {
        out.axis_y = pipe.workplane.normal.normalized();
        out.axis_x = pipe.workplane.tangent.normalized();
        out.axis_z = pipe.workplane.bitangent().normalized();
    }
    return out;
}

void apply_vertex_transform_from_snapshot(
    HalfEdgeMesh& mesh,
    const Mat4& world_matrix,
    const Mat4& inv_world_matrix,
    const std::vector<std::pair<VertexId, Vec3>>& base_positions,
    const GizmoFrame& frame,
    const ToolPipe& pipe,
    const Vec3& world_translate,
    const Quat& world_rotation,
    const Vec3& local_scale) {
    Vec3 wt = world_translate;
    if (pipe.snap_mode == SnapMode::Grid && pipe.snap_step > 1.0e-5f) {
        wt.x = snap_scalar(wt.x, pipe.snap_step);
        wt.y = snap_scalar(wt.y, pipe.snap_step);
        wt.z = snap_scalar(wt.z, pipe.snap_step);
    }

    bool do_scale = (std::abs(local_scale.x - 1.0f) > 1.0e-5f ||
                     std::abs(local_scale.y - 1.0f) > 1.0e-5f ||
                     std::abs(local_scale.z - 1.0f) > 1.0e-5f);
    bool do_rot = (std::abs(world_rotation.x) > 1.0e-5f ||
                   std::abs(world_rotation.y) > 1.0e-5f ||
                   std::abs(world_rotation.z) > 1.0e-5f);

    for (const auto& [vid, base_local] : base_positions) {
        Vec3 wp = world_matrix.transform_point3(base_local);
        float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(wp);
        if (w <= 1.0e-6f) {
            mesh.set_vertex_position(vid, base_local);
            continue;
        }

        Vec3 rel = wp - frame.origin;
        Vec3 transformed = rel;
        if (do_scale) {
            float sx = 1.0f + (local_scale.x - 1.0f) * w;
            float sy = 1.0f + (local_scale.y - 1.0f) * w;
            float sz = 1.0f + (local_scale.z - 1.0f) * w;
            float cx = transformed.dot(frame.axis_x) * sx;
            float cy = transformed.dot(frame.axis_y) * sy;
            float cz = transformed.dot(frame.axis_z) * sz;
            transformed = frame.axis_x * cx + frame.axis_y * cy + frame.axis_z * cz;
        }
        if (do_rot) {
            if (w >= 0.999f) {
                transformed = world_rotation.rotate_vec3(transformed);
            } else {
                // Blend partial falloff rotation via axis-angle scaling
                float angle = 2.0f * std::acos(std::clamp(world_rotation.w, -1.0f, 1.0f));
                Vec3 ax{world_rotation.x, world_rotation.y, world_rotation.z};
                Quat partial = Quat::from_axis_angle(ax, angle * w);
                transformed = partial.rotate_vec3(transformed);
            }
        }
        Vec3 new_world = frame.origin + transformed + wt * w;
        Vec3 new_local = inv_world_matrix.transform_point3(new_world);
        mesh.set_vertex_position(vid, new_local);
    }
}

// =========================================================================
// Phase 2 Selection Engine
// =========================================================================

void select_all_components(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    selection.clear();
    if (mode == SelectionMode::Vertex) {
        for (VertexId v : mesh.vertices.keys()) selection.vertices.insert(v);
    } else if (mode == SelectionMode::Edge) {
        for (EdgeId e : mesh.edges.keys()) selection.edges.insert(e);
    } else if (mode == SelectionMode::Polygon) {
        for (FaceId f : mesh.faces.keys()) selection.faces.insert(f);
    }
}

void invert_component_selection(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    if (mode == SelectionMode::Vertex) {
        std::unordered_set<VertexId> next;
        for (VertexId v : mesh.vertices.keys()) {
            if (!selection.vertices.count(v)) next.insert(v);
        }
        selection.vertices = std::move(next);
    } else if (mode == SelectionMode::Edge) {
        std::unordered_set<EdgeId> next;
        for (EdgeId e : mesh.edges.keys()) {
            if (!selection.edges.count(e)) next.insert(e);
        }
        selection.edges = std::move(next);
    } else if (mode == SelectionMode::Polygon) {
        std::unordered_set<FaceId> next;
        for (FaceId f : mesh.faces.keys()) {
            if (!selection.faces.count(f)) next.insert(f);
        }
        selection.faces = std::move(next);
    }
}

void grow_component_selection(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    auto adj = build_adjacency(mesh);
    if (mode == SelectionMode::Vertex) {
        auto next = selection.vertices;
        for (VertexId v : selection.vertices) {
            for (VertexId nb : adj.vert_neighbors[v]) next.insert(nb);
        }
        selection.vertices = std::move(next);
    } else if (mode == SelectionMode::Edge) {
        auto next = selection.edges;
        for (EdgeId e : selection.edges) {
            if (auto vp = mesh.edge_vertices(e)) {
                for (EdgeId ne : adj.vert_edges[vp->first]) next.insert(ne);
                for (EdgeId ne : adj.vert_edges[vp->second]) next.insert(ne);
            }
        }
        selection.edges = std::move(next);
    } else if (mode == SelectionMode::Polygon) {
        auto next = selection.faces;
        for (FaceId f : selection.faces) {
            for (VertexId v : mesh.face_vertices(f)) {
                for (FaceId nf : adj.vert_faces[v]) next.insert(nf);
            }
        }
        selection.faces = std::move(next);
    }
}

void shrink_component_selection(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    auto adj = build_adjacency(mesh);
    if (mode == SelectionMode::Vertex) {
        std::unordered_set<VertexId> next;
        for (VertexId v : selection.vertices) {
            bool all_sel = true;
            for (VertexId nb : adj.vert_neighbors[v]) {
                if (!selection.vertices.count(nb)) { all_sel = false; break; }
            }
            if (all_sel) next.insert(v);
        }
        selection.vertices = std::move(next);
    } else if (mode == SelectionMode::Edge) {
        std::unordered_set<EdgeId> next;
        for (EdgeId e : selection.edges) {
            bool all_sel = true;
            if (auto vp = mesh.edge_vertices(e)) {
                for (EdgeId ne : adj.vert_edges[vp->first]) {
                    if (!selection.edges.count(ne)) { all_sel = false; break; }
                }
                for (EdgeId ne : adj.vert_edges[vp->second]) {
                    if (!selection.edges.count(ne)) { all_sel = false; break; }
                }
            }
            if (all_sel) next.insert(e);
        }
        selection.edges = std::move(next);
    } else if (mode == SelectionMode::Polygon) {
        std::unordered_set<FaceId> next;
        for (FaceId f : selection.faces) {
            bool all_sel = true;
            for (VertexId v : mesh.face_vertices(f)) {
                for (FaceId nf : adj.vert_faces[v]) {
                    if (!selection.faces.count(nf)) { all_sel = false; break; }
                }
                if (!all_sel) break;
            }
            if (all_sel) next.insert(f);
        }
        selection.faces = std::move(next);
    }
}

void select_connected_components(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    auto adj = build_adjacency(mesh);
    std::queue<VertexId> q;
    std::unordered_set<VertexId> visited_v;

    auto seed = selection.affected_vertices(mesh);
    for (VertexId v : seed) {
        if (visited_v.insert(v).second) q.push(v);
    }
    while (!q.empty()) {
        VertexId cur = q.front();
        q.pop();
        for (VertexId nb : adj.vert_neighbors[cur]) {
            if (visited_v.insert(nb).second) q.push(nb);
        }
    }

    if (mode == SelectionMode::Vertex) {
        selection.vertices = std::move(visited_v);
    } else if (mode == SelectionMode::Edge) {
        for (VertexId v : visited_v) {
            for (EdgeId e : adj.vert_edges[v]) selection.edges.insert(e);
        }
    } else if (mode == SelectionMode::Polygon) {
        for (VertexId v : visited_v) {
            for (FaceId f : adj.vert_faces[v]) selection.faces.insert(f);
        }
    }
}

void select_component_loop(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    auto walk_half_edge_loop = [&](HalfEdgeId start_he, std::unordered_set<EdgeId>& out_edges) {
        HalfEdgeId cur = start_he;
        for (int step = 0; step < 4096; ++step) {
            const HalfEdge* he = mesh.half_edges.get(cur);
            if (!he) break;
            out_edges.insert(he->edge);
            // Advance to destination vertex, then across a 4-valence quad pole: next -> twin -> next
            const HalfEdge* nxt = mesh.half_edges.get(he->next);
            if (!nxt || !nxt->twin) break;
            const HalfEdge* across = mesh.half_edges.get(*nxt->twin);
            if (!across) break;
            HalfEdgeId next_loop_he = across->next;
            if (next_loop_he == start_he) break;
            const HalfEdge* cand = mesh.half_edges.get(next_loop_he);
            if (!cand || out_edges.count(cand->edge)) break;
            cur = next_loop_he;
        }
    };

    if (mode == SelectionMode::Edge) {
        std::vector<EdgeId> seeds(selection.edges.begin(), selection.edges.end());
        for (EdgeId eid : seeds) {
            const Edge* e = mesh.edges.get(eid);
            if (!e) continue;
            walk_half_edge_loop(e->half_edge, selection.edges);
            if (const HalfEdge* he = mesh.half_edges.get(e->half_edge)) {
                if (he->twin) walk_half_edge_loop(*he->twin, selection.edges);
            }
        }
    } else if (mode == SelectionMode::Polygon) {
        // Walk quad polygon strip across opposite edges
        std::vector<FaceId> seeds(selection.faces.begin(), selection.faces.end());
        auto walk_poly_dir = [&](HalfEdgeId enter_he) {
            HalfEdgeId cur = enter_he;
            for (int step = 0; step < 4096; ++step) {
                const HalfEdge* he = mesh.half_edges.get(cur);
                if (!he) break;
                auto fhes = mesh.face_half_edges(he->face);
                selection.faces.insert(he->face);
                if (fhes.size() != 4) break;
                const HalfEdge* opp = mesh.half_edges.get(mesh.half_edges[he->next].next);
                if (!opp || !opp->twin) break;
                const HalfEdge* tw = mesh.half_edges.get(*opp->twin);
                if (!tw || selection.faces.count(tw->face)) break;
                cur = *opp->twin;
            }
        };
        for (FaceId fid : seeds) {
            auto fhes = mesh.face_half_edges(fid);
            if (fhes.size() != 4) continue;
            // If two adjacent faces are selected, walk along their shared axis; else walk first quad strip
            bool walked = false;
            for (HalfEdgeId hid : fhes) {
                const HalfEdge* he = mesh.half_edges.get(hid);
                if (he && he->twin) {
                    const HalfEdge* tw = mesh.half_edges.get(*he->twin);
                    if (tw && selection.faces.count(tw->face)) {
                        walk_poly_dir(hid);
                        walk_poly_dir(*he->twin);
                        walked = true;
                    }
                }
            }
            if (!walked) {
                walk_poly_dir(fhes[0]);
                walk_poly_dir(fhes[2]);
            }
        }
    } else if (mode == SelectionMode::Vertex) {
        // Convert vertex pairs on shared edges into an edge loop and take all its vertices
        auto adj = build_adjacency(mesh);
        std::unordered_set<EdgeId> loop_edges;
        for (VertexId v : selection.vertices) {
            for (EdgeId eid : adj.vert_edges[v]) {
                if (auto vp = mesh.edge_vertices(eid)) {
                    if (selection.vertices.count(vp->first) && selection.vertices.count(vp->second)) {
                        loop_edges.insert(eid);
                    }
                }
            }
        }
        if (loop_edges.empty() && !selection.vertices.empty()) {
            VertexId v0 = *selection.vertices.begin();
            if (!adj.vert_edges[v0].empty()) loop_edges.insert(adj.vert_edges[v0][0]);
        }
        std::vector<EdgeId> seeds(loop_edges.begin(), loop_edges.end());
        for (EdgeId eid : seeds) {
            if (const Edge* e = mesh.edges.get(eid)) {
                walk_half_edge_loop(e->half_edge, loop_edges);
                if (const HalfEdge* he = mesh.half_edges.get(e->half_edge)) {
                    if (he->twin) walk_half_edge_loop(*he->twin, loop_edges);
                }
            }
        }
        for (EdgeId eid : loop_edges) {
            if (auto vp = mesh.edge_vertices(eid)) {
                selection.vertices.insert(vp->first);
                selection.vertices.insert(vp->second);
            }
        }
    }
}

void select_edge_ring(const HalfEdgeMesh& mesh, MeshSelection& selection) {
    auto walk_ring = [&](HalfEdgeId start_he, std::unordered_set<EdgeId>& out_edges) {
        HalfEdgeId cur = start_he;
        for (int step = 0; step < 4096; ++step) {
            const HalfEdge* he = mesh.half_edges.get(cur);
            if (!he) break;
            out_edges.insert(he->edge);
            auto fhes = mesh.face_half_edges(he->face);
            if (fhes.size() != 4) break;
            // Opposite half-edge across quad face
            HalfEdgeId opp_id = mesh.half_edges[he->next].next;
            const HalfEdge* opp = mesh.half_edges.get(opp_id);
            if (!opp) break;
            out_edges.insert(opp->edge);
            if (!opp->twin) break;
            if (*opp->twin == start_he) break;
            cur = *opp->twin;
        }
    };

    std::vector<EdgeId> seeds(selection.edges.begin(), selection.edges.end());
    for (EdgeId eid : seeds) {
        const Edge* e = mesh.edges.get(eid);
        if (!e) continue;
        walk_ring(e->half_edge, selection.edges);
        if (const HalfEdge* he = mesh.half_edges.get(e->half_edge)) {
            if (he->twin) walk_ring(*he->twin, selection.edges);
        }
    }
}

void select_shortest_path(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    auto adj = build_adjacency(mesh);
    if (mode == SelectionMode::Vertex && selection.vertices.size() >= 2) {
        std::vector<VertexId> vs(selection.vertices.begin(), selection.vertices.end());
        // Connect farthest pair in current selection via shortest BFS path
        VertexId a = vs.front();
        VertexId b = vs.back();
        float max_d = -1.0f;
        for (size_t i = 0; i < vs.size(); ++i) {
            for (size_t j = i + 1; j < vs.size(); ++j) {
                float d = mesh.vertices[vs[i]].position.distance_squared(mesh.vertices[vs[j]].position);
                if (d > max_d) { max_d = d; a = vs[i]; b = vs[j]; }
            }
        }
        std::unordered_map<VertexId, VertexId> parent;
        std::queue<VertexId> q;
        q.push(a);
        parent[a] = a;
        while (!q.empty()) {
            VertexId cur = q.front();
            q.pop();
            if (cur == b) break;
            for (VertexId nb : adj.vert_neighbors[cur]) {
                if (!parent.count(nb)) {
                    parent[nb] = cur;
                    q.push(nb);
                }
            }
        }
        if (parent.count(b)) {
            VertexId cur = b;
            while (cur != a) {
                selection.vertices.insert(cur);
                cur = parent[cur];
            }
            selection.vertices.insert(a);
        }
    } else if (mode == SelectionMode::Polygon && selection.faces.size() >= 2) {
        std::vector<FaceId> fs(selection.faces.begin(), selection.faces.end());
        FaceId a = fs.front(), b = fs.back();
        std::unordered_map<FaceId, FaceId> parent;
        std::queue<FaceId> q;
        q.push(a);
        parent[a] = a;
        while (!q.empty()) {
            FaceId cur = q.front();
            q.pop();
            if (cur == b) break;
            for (HalfEdgeId hid : mesh.face_half_edges(cur)) {
                const HalfEdge* he = mesh.half_edges.get(hid);
                if (he && he->twin) {
                    FaceId nf = mesh.half_edges[*he->twin].face;
                    if (!parent.count(nf)) {
                        parent[nf] = cur;
                        q.push(nf);
                    }
                }
            }
        }
        if (parent.count(b)) {
            FaceId cur = b;
            while (cur != a) {
                selection.faces.insert(cur);
                cur = parent[cur];
            }
            selection.faces.insert(a);
        }
    } else if (mode == SelectionMode::Edge && selection.edges.size() >= 2) {
        std::vector<EdgeId> es(selection.edges.begin(), selection.edges.end());
        EdgeId a = es.front(), b = es.back();
        std::unordered_map<EdgeId, EdgeId> parent;
        std::queue<EdgeId> q;
        q.push(a);
        parent[a] = a;
        while (!q.empty()) {
            EdgeId cur = q.front();
            q.pop();
            if (cur == b) break;
            if (auto vp = mesh.edge_vertices(cur)) {
                for (VertexId v : {vp->first, vp->second}) {
                    for (EdgeId ne : adj.vert_edges[v]) {
                        if (!parent.count(ne)) {
                            parent[ne] = cur;
                            q.push(ne);
                        }
                    }
                }
            }
        }
        if (parent.count(b)) {
            EdgeId cur = b;
            while (cur != a) {
                selection.edges.insert(cur);
                cur = parent[cur];
            }
            selection.edges.insert(a);
        }
    }
}

void select_boundary_components(const HalfEdgeMesh& mesh, SelectionMode mode, MeshSelection& selection) {
    selection.clear();
    mesh.edges.for_each([&](EdgeId eid, const Edge& e) {
        const HalfEdge* he = mesh.half_edges.get(e.half_edge);
        if (!he || he->twin.has_value()) return;
        if (mode == SelectionMode::Edge) {
            selection.edges.insert(eid);
        } else if (mode == SelectionMode::Vertex) {
            if (auto vp = mesh.edge_vertices(eid)) {
                selection.vertices.insert(vp->first);
                selection.vertices.insert(vp->second);
            }
        } else if (mode == SelectionMode::Polygon) {
            selection.faces.insert(he->face);
        }
    });
}

void convert_component_selection(
    const HalfEdgeMesh& mesh, SelectionMode from_mode, SelectionMode to_mode, MeshSelection& selection) {
    if (from_mode == to_mode) return;
    auto verts = selection.affected_vertices(mesh);
    selection.clear();
    if (verts.empty()) return;

    if (to_mode == SelectionMode::Vertex) {
        selection.vertices = std::move(verts);
    } else if (to_mode == SelectionMode::Edge) {
        mesh.edges.for_each([&](EdgeId eid, const Edge&) {
            if (auto vp = mesh.edge_vertices(eid)) {
                if (verts.count(vp->first) && verts.count(vp->second)) {
                    selection.edges.insert(eid);
                }
            }
        });
    } else if (to_mode == SelectionMode::Polygon) {
        mesh.faces.for_each([&](FaceId fid, const Face&) {
            auto fvs = mesh.face_vertices(fid);
            if (fvs.empty()) return;
            bool all_in = true;
            for (VertexId v : fvs) {
                if (!verts.count(v)) { all_in = false; break; }
            }
            if (all_in) selection.faces.insert(fid);
        });
    }
}

size_t box_select_components(
    const HalfEdgeMesh& mesh,
    const Mat4& world_matrix,
    const Mat4& view_proj,
    const Vec2& ndc_min,
    const Vec2& ndc_max,
    SelectionMode mode,
    SelectionOp op,
    MeshSelection& selection) {
    if (op == SelectionOp::Replace) selection.clear();
    size_t touched = 0;

    if (mode == SelectionMode::Vertex) {
        mesh.vertices.for_each([&](VertexId vid, const Vertex& v) {
            Vec3 wp = world_matrix.transform_point3(v.position);
            if (!project_point_in_box(wp, view_proj, ndc_min, ndc_max)) return;
            if (op == SelectionOp::Subtract) {
                selection.vertices.erase(vid);
            } else {
                selection.vertices.insert(vid);
            }
            ++touched;
        });
    } else if (mode == SelectionMode::Edge) {
        mesh.edges.for_each([&](EdgeId eid, const Edge&) {
            auto vp = mesh.edge_vertices(eid);
            if (!vp) return;
            Vec3 mid = (mesh.vertices[vp->first].position + mesh.vertices[vp->second].position) * 0.5f;
            Vec3 wp = world_matrix.transform_point3(mid);
            if (!project_point_in_box(wp, view_proj, ndc_min, ndc_max)) return;
            if (op == SelectionOp::Subtract) {
                selection.edges.erase(eid);
            } else {
                selection.edges.insert(eid);
            }
            ++touched;
        });
    } else if (mode == SelectionMode::Polygon) {
        mesh.faces.for_each([&](FaceId fid, const Face&) {
            auto fvs = mesh.face_vertices(fid);
            if (fvs.empty()) return;
            Vec3 c = Vec3::zero();
            for (VertexId v : fvs) c += mesh.vertices[v].position;
            c = c / static_cast<float>(fvs.size());
            Vec3 wp = world_matrix.transform_point3(c);
            if (!project_point_in_box(wp, view_proj, ndc_min, ndc_max)) return;
            if (op == SelectionOp::Subtract) {
                selection.faces.erase(fid);
            } else {
                selection.faces.insert(fid);
            }
            ++touched;
        });
    }
    return touched;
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

// =========================================================================
// Unified UndoStack
// =========================================================================

bool InstanceDeleteDelta::apply(Scene& scene) const {
    bool any = false;
    for (const auto& e : entries) {
        if (scene.instances.erase(e.id)) {
            any = true;
        }
    }
    return any;
}

bool InstanceDeleteDelta::undo(Scene& scene) const {
    if (entries.empty()) return false;
    for (auto& e : entries) {
        e.id = scene.instances.restore(e.id, e.instance);
    }
    return true;
}

void UndoStack::push_applied(VertexMoveDelta delta) {
    past_.emplace_back(std::move(delta));
    future_.clear();
}

void UndoStack::push_instance_transform(InstanceTransformDelta delta) {
    past_.emplace_back(std::move(delta));
    future_.clear();
}

void UndoStack::push_mesh_snapshot(MeshId mesh_id, HalfEdgeMesh before_mesh, HalfEdgeMesh after_mesh) {
    past_.emplace_back(MeshSnapshotDelta{mesh_id, std::move(before_mesh), std::move(after_mesh)});
    future_.clear();
}

void UndoStack::push_instance_delete(InstanceDeleteDelta delta) {
    past_.emplace_back(std::move(delta));
    future_.clear();
}

bool UndoStack::undo(HalfEdgeMesh& mesh) {
    if (past_.empty()) return false;
    UndoEntry entry = std::move(past_.back());
    past_.pop_back();
    if (auto* v = std::get_if<VertexMoveDelta>(&entry)) {
        if (!v->undo(mesh)) return false;
        future_.push_back(std::move(entry));
        return true;
    }
    if (auto* snap = std::get_if<MeshSnapshotDelta>(&entry)) {
        mesh = snap->before_mesh;
        mesh.dirty = MeshDirtyFlags::all();
        mesh.generation += 1;
        future_.push_back(std::move(entry));
        return true;
    }
    past_.push_back(std::move(entry));
    return false;
}

bool UndoStack::redo(HalfEdgeMesh& mesh) {
    if (future_.empty()) return false;
    UndoEntry entry = std::move(future_.back());
    future_.pop_back();
    if (auto* v = std::get_if<VertexMoveDelta>(&entry)) {
        if (!v->apply(mesh)) return false;
        past_.push_back(std::move(entry));
        return true;
    }
    if (auto* snap = std::get_if<MeshSnapshotDelta>(&entry)) {
        mesh = snap->after_mesh;
        mesh.dirty = MeshDirtyFlags::all();
        mesh.generation += 1;
        past_.push_back(std::move(entry));
        return true;
    }
    future_.push_back(std::move(entry));
    return false;
}

bool UndoStack::undo_scene(Scene& scene, std::optional<InstanceId> active_instance) {
    if (past_.empty()) return false;
    UndoEntry entry = std::move(past_.back());
    past_.pop_back();
    bool ok = false;
    if (auto* v = std::get_if<VertexMoveDelta>(&entry)) {
        if (active_instance) {
            if (SceneInstance* inst = scene.instances.get(*active_instance)) {
                if (HalfEdgeMesh* m = scene.meshes.get(inst->mesh)) {
                    ok = v->undo(*m);
                }
            }
        }
    } else if (auto* it = std::get_if<InstanceTransformDelta>(&entry)) {
        ok = it->undo(scene);
    } else if (auto* snap = std::get_if<MeshSnapshotDelta>(&entry)) {
        ok = snap->undo(scene);
    } else if (auto* del = std::get_if<InstanceDeleteDelta>(&entry)) {
        ok = del->undo(scene);
    }
    if (!ok) {
        past_.push_back(std::move(entry));
        return false;
    }
    future_.push_back(std::move(entry));
    return true;
}

bool UndoStack::redo_scene(Scene& scene, std::optional<InstanceId> active_instance) {
    if (future_.empty()) return false;
    UndoEntry entry = std::move(future_.back());
    future_.pop_back();
    bool ok = false;
    if (auto* v = std::get_if<VertexMoveDelta>(&entry)) {
        if (active_instance) {
            if (SceneInstance* inst = scene.instances.get(*active_instance)) {
                if (HalfEdgeMesh* m = scene.meshes.get(inst->mesh)) {
                    ok = v->apply(*m);
                }
            }
        }
    } else if (auto* it = std::get_if<InstanceTransformDelta>(&entry)) {
        ok = it->apply(scene);
    } else if (auto* snap = std::get_if<MeshSnapshotDelta>(&entry)) {
        ok = snap->apply(scene);
    } else if (auto* del = std::get_if<InstanceDeleteDelta>(&entry)) {
        ok = del->apply(scene);
    }
    if (!ok) {
        future_.push_back(std::move(entry));
        return false;
    }
    past_.push_back(std::move(entry));
    return true;
}

} // namespace matcad
