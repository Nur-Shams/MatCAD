#include "matcad/mesh.hpp"
#include "matcad/thread_pool.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <unordered_map>

namespace matcad {

namespace {

struct VertexPairHash {
    size_t operator()(const std::pair<VertexId, VertexId>& p) const noexcept {
        uint64_t a = p.first.raw();
        uint64_t b = p.second.raw();
        return std::hash<uint64_t>{}(a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2)));
    }
};

} // namespace

DirtyChunkUpdate RenderMeshData::update_dirty_chunks(const HalfEdgeMesh& mesh) {
    if (positions.empty()) {
        return {};
    }

    if (mesh.dirty_vertices.empty() || mesh.dirty_vertices.size() * 4 >= mesh.vertices.size()) {
        update_positions_in_place(mesh);
        size_t v_chunks = (positions.size() + kDirtyChunkSize - 1) / kDirtyChunkSize;
        size_t w_chunks = (wireframe_positions.size() + kDirtyChunkSize - 1) / kDirtyChunkSize;
        DirtyChunkUpdate out;
        out.vertex_chunks.resize(v_chunks);
        for (size_t i = 0; i < v_chunks; ++i) out.vertex_chunks[i] = i;
        out.wireframe_chunks.resize(w_chunks);
        for (size_t i = 0; i < w_chunks; ++i) out.wireframe_chunks[i] = i;
        return out;
    }

    std::unordered_set<size_t> dirty_v_chunks;
    std::unordered_set<size_t> dirty_w_chunks;
    std::unordered_set<uint32_t> affected_tris;

    for (VertexId vid : mesh.dirty_vertices) {
        const Vertex* v = mesh.vertices.get(vid);
        if (!v || vid.index >= vertex_to_corners.size()) continue;
        auto arr = v->position.to_array();
        for (uint32_t c_idx : vertex_to_corners[vid.index]) {
            positions[c_idx] = arr;
            dirty_v_chunks.insert(c_idx / kDirtyChunkSize);
        }
        if (vid.index < vertex_to_wire.size()) {
            for (uint32_t w_idx : vertex_to_wire[vid.index]) {
                wireframe_positions[w_idx] = arr;
                dirty_w_chunks.insert(w_idx / kDirtyChunkSize);
            }
        }
        if (vid.index < vertex_to_triangles.size()) {
            for (uint32_t ti : vertex_to_triangles[vid.index]) {
                affected_tris.insert(ti);
            }
        }
    }

    std::unordered_set<VertexId> affected_verts;
    size_t tri_count = indices.size() / 3;
    for (uint32_t ti : affected_tris) {
        if (ti >= tri_count) continue;
        uint32_t i0 = indices[ti * 3 + 0];
        uint32_t i1 = indices[ti * 3 + 1];
        uint32_t i2 = indices[ti * 3 + 2];
        Vec3 p0 = Vec3::from_array(positions[i0]);
        Vec3 p1 = Vec3::from_array(positions[i1]);
        Vec3 p2 = Vec3::from_array(positions[i2]);
        Vec3 n = (p1 - p0).cross(p2 - p0).normalize_or_zero();
        if (ti < triangle_normals.size()) {
            triangle_normals[ti] = n;
        }
        affected_verts.insert(corner_vertices[i0]);
        affected_verts.insert(corner_vertices[i1]);
        affected_verts.insert(corner_vertices[i2]);
    }

    if (affected_verts.size() >= 256) {
        std::vector<VertexId> aff_vec(affected_verts.begin(), affected_verts.end());
        ThreadPool::global().parallel_for(aff_vec.size(), 128, [&](size_t begin, size_t end) {
            for (size_t vi = begin; vi < end; ++vi) {
                VertexId vid = aff_vec[vi];
                if (vid.index >= vertex_to_corners.size() || vid.index >= vertex_to_triangles.size()) continue;
                const auto& corners = vertex_to_corners[vid.index];
                const auto& inc_tris = vertex_to_triangles[vid.index];
                for (uint32_t c_idx : corners) {
                    uint32_t owner_ti = corner_to_triangle[c_idx];
                    Vec3 fn_unit = (owner_ti < triangle_normals.size()) ? triangle_normals[owner_ti] : Vec3::unit_y();
                    Vec3 out_n = Vec3::unit_y();
                    if (fn_unit.length_squared() > 0.5f) {
                        Vec3 sum = Vec3::zero();
                        for (uint32_t ti : inc_tris) {
                            if (ti < triangle_normals.size()) {
                                Vec3 other = triangle_normals[ti];
                                if (other.length_squared() > 0.5f && fn_unit.dot(other) >= kSmoothCosThreshold) {
                                    sum += other;
                                }
                            }
                        }
                        out_n = (sum.length_squared() > 1.0e-12f) ? sum.normalized() : fn_unit;
                    }
                    normals[c_idx] = out_n.to_array();
                }
            }
        });
        for (VertexId vid : aff_vec) {
            if (vid.index >= vertex_to_corners.size()) continue;
            for (uint32_t c_idx : vertex_to_corners[vid.index]) {
                dirty_v_chunks.insert(c_idx / kDirtyChunkSize);
            }
        }
    } else {
        for (VertexId vid : affected_verts) {
            if (vid.index >= vertex_to_corners.size() || vid.index >= vertex_to_triangles.size()) continue;
            const auto& corners = vertex_to_corners[vid.index];
            const auto& inc_tris = vertex_to_triangles[vid.index];
            for (uint32_t c_idx : corners) {
                uint32_t owner_ti = corner_to_triangle[c_idx];
                Vec3 fn_unit = (owner_ti < triangle_normals.size()) ? triangle_normals[owner_ti] : Vec3::unit_y();
                Vec3 out_n = Vec3::unit_y();
                if (fn_unit.length_squared() > 0.5f) {
                    Vec3 sum = Vec3::zero();
                    for (uint32_t ti : inc_tris) {
                        if (ti < triangle_normals.size()) {
                            Vec3 other = triangle_normals[ti];
                            if (other.length_squared() > 0.5f && fn_unit.dot(other) >= kSmoothCosThreshold) {
                                sum += other;
                            }
                        }
                    }
                    out_n = (sum.length_squared() > 1.0e-12f) ? sum.normalized() : fn_unit;
                }
                normals[c_idx] = out_n.to_array();
                dirty_v_chunks.insert(c_idx / kDirtyChunkSize);
            }
        }
    }

    bounds = mesh.bounds();

    DirtyChunkUpdate out;
    out.vertex_chunks.assign(dirty_v_chunks.begin(), dirty_v_chunks.end());
    out.wireframe_chunks.assign(dirty_w_chunks.begin(), dirty_w_chunks.end());
    std::sort(out.vertex_chunks.begin(), out.vertex_chunks.end());
    std::sort(out.wireframe_chunks.begin(), out.wireframe_chunks.end());
    return out;
}

void RenderMeshData::update_positions_in_place(const HalfEdgeMesh& mesh) {
    Aabb aabb = Aabb::empty();
    for (size_t i = 0; i < positions.size(); ++i) {
        if (const Vertex* v = mesh.vertices.get(corner_vertices[i])) {
            positions[i] = v->position.to_array();
            aabb.grow_point(v->position);
        }
    }
    bounds = aabb;

    for (size_t i = 0; i < wireframe_positions.size(); ++i) {
        if (const Vertex* v = mesh.vertices.get(wireframe_vertices[i])) {
            wireframe_positions[i] = v->position.to_array();
        }
    }

    std::vector<std::vector<Vec3>> incident(mesh.vertices.slot_count());
    triangle_normals.clear();
    size_t tri_count = indices.size() / 3;
    triangle_normals.reserve(tri_count);

    for (size_t ti = 0; ti < tri_count; ++ti) {
        uint32_t i0 = indices[ti * 3 + 0];
        uint32_t i1 = indices[ti * 3 + 1];
        uint32_t i2 = indices[ti * 3 + 2];
        Vec3 p0 = Vec3::from_array(positions[i0]);
        Vec3 p1 = Vec3::from_array(positions[i1]);
        Vec3 p2 = Vec3::from_array(positions[i2]);
        Vec3 n = (p1 - p0).cross(p2 - p0).normalize_or_zero();
        triangle_normals.push_back(n);
        if (n.length_squared() > 0.5f) {
            incident[corner_vertices[i0].index].push_back(n);
            incident[corner_vertices[i1].index].push_back(n);
            incident[corner_vertices[i2].index].push_back(n);
        }
    }

    ThreadPool::global().parallel_for(tri_count, 1024, [&](size_t begin, size_t end) {
        for (size_t ti = begin; ti < end; ++ti) {
            Vec3 fn_unit = triangle_normals[ti];
            for (size_t k = 0; k < 3; ++k) {
                uint32_t idx = indices[ti * 3 + k];
                uint32_t v_idx = corner_vertices[idx].index;
                Vec3 out_n = Vec3::unit_y();
                if (fn_unit.length_squared() > 0.5f) {
                    Vec3 sum = Vec3::zero();
                    if (v_idx < incident.size()) {
                        for (const Vec3& other : incident[v_idx]) {
                            if (fn_unit.dot(other) >= kSmoothCosThreshold) sum += other;
                        }
                    }
                    out_n = (sum.length_squared() > 1.0e-12f) ? sum.normalized() : fn_unit;
                }
                normals[idx] = out_n.to_array();
            }
        }
    });
}

void HalfEdgeMesh::clear_dirty() {
    dirty = MeshDirtyFlags{};
    dirty_vertices.clear();
}

VertexId HalfEdgeMesh::add_vertex(const Vec3& position) {
    VertexId id = vertices.insert(Vertex{position, std::nullopt});
    bump(MeshDirtyFlags{true, false, true, false});
    return id;
}

bool HalfEdgeMesh::set_vertex_position(VertexId id, const Vec3& position) {
    Vertex* v = vertices.get(id);
    if (!v) return false;
    v->position = position;
    dirty_vertices.insert(id);
    bump(MeshDirtyFlags{true, true, false, false});
    return true;
}

HalfEdgeMesh HalfEdgeMesh::from_indexed_faces(
    const std::vector<Vec3>& positions,
    const std::vector<std::vector<size_t>>& face_indices) {
    return build_indexed_internal(positions, face_indices, true);
}

HalfEdgeMesh HalfEdgeMesh::from_indexed_faces_lenient(
    const std::vector<Vec3>& positions,
    const std::vector<std::vector<size_t>>& face_indices) {
    return build_indexed_internal(positions, face_indices, false);
}

HalfEdgeMesh HalfEdgeMesh::build_indexed_internal(
    const std::vector<Vec3>& positions,
    const std::vector<std::vector<size_t>>& face_indices,
    bool strict) {
    HalfEdgeMesh mesh;
    std::vector<VertexId> vert_ids;
    vert_ids.reserve(positions.size());
    for (const Vec3& pos : positions) {
        Vec3 safe = pos.is_finite() ? pos : Vec3::zero();
        vert_ids.push_back(mesh.vertices.insert(Vertex{safe, std::nullopt}));
    }

    size_t total_corners = 0;
    for (const auto& f : face_indices) total_corners += f.size();

    std::unordered_map<std::pair<VertexId, VertexId>, HalfEdgeId, VertexPairHash> directed;
    directed.reserve(total_corners);

    std::vector<size_t> clean_face;
    clean_face.reserve(8);

    for (const auto& f : face_indices) {
        clean_face.clear();
        for (size_t idx : f) {
            if (clean_face.empty() || clean_face.back() != idx) {
                clean_face.push_back(idx);
            }
        }
        if (clean_face.size() > 1 && clean_face.front() == clean_face.back()) {
            clean_face.pop_back();
        }
        if (clean_face.size() < 3) {
            if (strict) throw std::runtime_error("degenerate face (< 3 vertices)");
            continue;
        }

        bool valid = true;
        bool non_manifold = false;
        for (size_t i = 0; i < clean_face.size(); ++i) {
            size_t ia = clean_face[i];
            size_t ib = clean_face[(i + 1) % clean_face.size()];
            if (ia >= vert_ids.size() || ib >= vert_ids.size()) {
                valid = false;
                break;
            }
            VertexId a = vert_ids[ia];
            VertexId b = vert_ids[ib];
            if (a == b || directed.contains({a, b})) {
                non_manifold = true;
                break;
            }
        }
        if (!valid) {
            if (strict) throw std::runtime_error("invalid vertex index in face");
            continue;
        }
        if (non_manifold) {
            if (strict) throw std::runtime_error("non-manifold duplicate directed edge");
            continue;
        }

        FaceId face_id = mesh.faces.insert(Face{HalfEdgeId{}, 0});
        std::vector<HalfEdgeId> loop_ids;
        loop_ids.reserve(clean_face.size());

        for (size_t i = 0; i < clean_face.size(); ++i) {
            VertexId a = vert_ids[clean_face[i]];
            VertexId b = vert_ids[clean_face[(i + 1) % clean_face.size()]];

            auto twin_it = directed.find({b, a});
            EdgeId edge_id{};
            if (twin_it != directed.end()) {
                edge_id = mesh.half_edges[twin_it->second].edge;
            } else {
                edge_id = mesh.edges.insert(Edge{HalfEdgeId{}, 0.0f});
            }

            HalfEdgeId he_id = mesh.half_edges.insert(
                HalfEdge{a, std::nullopt, HalfEdgeId{}, HalfEdgeId{}, edge_id, face_id, Vec2{}});

            if (twin_it != directed.end()) {
                mesh.half_edges[he_id].twin = twin_it->second;
                mesh.half_edges[twin_it->second].twin = he_id;
            } else {
                mesh.edges[edge_id].half_edge = he_id;
            }

            directed.emplace(std::make_pair(a, b), he_id);

            if (Vertex* v = mesh.vertices.get(a); v && !v->outgoing.has_value()) {
                v->outgoing = he_id;
            }
            loop_ids.push_back(he_id);
        }

        size_t count = loop_ids.size();
        for (size_t i = 0; i < count; ++i) {
            HalfEdgeId cur = loop_ids[i];
            mesh.half_edges[cur].next = loop_ids[(i + 1) % count];
            mesh.half_edges[cur].prev = loop_ids[(i + count - 1) % count];
        }
        mesh.faces[face_id].half_edge = loop_ids[0];
    }

    mesh.bump(MeshDirtyFlags::all());
    return mesh;
}

FaceId HalfEdgeMesh::add_face(const std::vector<VertexId>& verts) {
    if (verts.size() < 3) throw std::runtime_error("degenerate face (< 3 vertices)");
    for (VertexId v : verts) {
        if (!vertices.contains(v)) throw std::runtime_error("invalid vertex handle");
    }

    std::unordered_map<std::pair<VertexId, VertexId>, HalfEdgeId, VertexPairHash> directed;
    directed.reserve(half_edges.size());
    half_edges.for_each([&](HalfEdgeId he_id, const HalfEdge& he) {
        if (const HalfEdge* next_he = half_edges.get(he.next)) {
            directed.emplace(std::make_pair(he.origin, next_he->origin), he_id);
        }
    });

    for (size_t i = 0; i < verts.size(); ++i) {
        VertexId a = verts[i];
        VertexId b = verts[(i + 1) % verts.size()];
        if (directed.contains({a, b})) {
            throw std::runtime_error("non-manifold duplicate directed edge");
        }
    }

    FaceId face_id = faces.insert(Face{HalfEdgeId{}, 0});
    std::vector<HalfEdgeId> loop_ids;
    loop_ids.reserve(verts.size());

    for (size_t i = 0; i < verts.size(); ++i) {
        VertexId a = verts[i];
        VertexId b = verts[(i + 1) % verts.size()];

        auto twin_it = directed.find({b, a});
        EdgeId edge_id = (twin_it != directed.end())
                             ? half_edges[twin_it->second].edge
                             : edges.insert(Edge{HalfEdgeId{}, 0.0f});

        HalfEdgeId he_id = half_edges.insert(
            HalfEdge{a, std::nullopt, HalfEdgeId{}, HalfEdgeId{}, edge_id, face_id, Vec2{}});

        if (twin_it != directed.end()) {
            half_edges[he_id].twin = twin_it->second;
            half_edges[twin_it->second].twin = he_id;
        } else {
            edges[edge_id].half_edge = he_id;
        }
        if (Vertex* v = vertices.get(a); v && !v->outgoing.has_value()) {
            v->outgoing = he_id;
        }
        loop_ids.push_back(he_id);
    }

    size_t count = loop_ids.size();
    for (size_t i = 0; i < count; ++i) {
        HalfEdgeId cur = loop_ids[i];
        half_edges[cur].next = loop_ids[(i + 1) % count];
        half_edges[cur].prev = loop_ids[(i + count - 1) % count];
    }
    faces[face_id].half_edge = loop_ids[0];

    bump(MeshDirtyFlags::all());
    return face_id;
}

std::vector<VertexId> HalfEdgeMesh::face_vertices(FaceId face_id) const {
    const Face* face = faces.get(face_id);
    if (!face) return {};
    std::vector<VertexId> out;
    HalfEdgeId cur = face->half_edge;
    size_t max_steps = std::max<size_t>(half_edges.size(), 1);
    for (size_t step = 0; step < max_steps; ++step) {
        const HalfEdge* he = half_edges.get(cur);
        if (!he) break;
        out.push_back(he->origin);
        cur = he->next;
        if (cur == face->half_edge) break;
    }
    return out;
}

std::vector<HalfEdgeId> HalfEdgeMesh::face_half_edges(FaceId face_id) const {
    const Face* face = faces.get(face_id);
    if (!face) return {};
    std::vector<HalfEdgeId> out;
    HalfEdgeId cur = face->half_edge;
    size_t max_steps = std::max<size_t>(half_edges.size(), 1);
    for (size_t step = 0; step < max_steps; ++step) {
        const HalfEdge* he = half_edges.get(cur);
        if (!he) break;
        out.push_back(cur);
        cur = he->next;
        if (cur == face->half_edge) break;
    }
    return out;
}

std::optional<std::pair<VertexId, VertexId>> HalfEdgeMesh::edge_vertices(EdgeId edge_id) const {
    const Edge* edge = edges.get(edge_id);
    if (!edge) return std::nullopt;
    const HalfEdge* he = half_edges.get(edge->half_edge);
    if (!he) return std::nullopt;
    const HalfEdge* next = half_edges.get(he->next);
    if (!next) return std::nullopt;
    return std::make_pair(he->origin, next->origin);
}

size_t HalfEdgeMesh::triangle_count() const {
    size_t he_n = half_edges.size();
    size_t sub = 2 * faces.size();
    return (he_n > sub) ? (he_n - sub) : 0;
}

Vec3 HalfEdgeMesh::face_normal(FaceId face_id) const {
    auto verts = face_vertices(face_id);
    if (verts.size() < 3) return Vec3::unit_y();
    Vec3 n = Vec3::zero();
    for (size_t i = 0; i < verts.size(); ++i) {
        Vec3 cur = vertices[verts[i]].position;
        Vec3 nxt = vertices[verts[(i + 1) % verts.size()]].position;
        n.x += (cur.y - nxt.y) * (cur.z + nxt.z);
        n.y += (cur.z - nxt.z) * (cur.x + nxt.x);
        n.z += (cur.x - nxt.x) * (cur.y + nxt.y);
    }
    return (n.length_squared() > 1.0e-12f) ? n.normalized() : Vec3::unit_y();
}

Aabb HalfEdgeMesh::bounds() const {
    Aabb aabb = Aabb::empty();
    vertices.for_each([&](VertexId, const Vertex& v) { aabb.grow_point(v.position); });
    return aabb;
}

RenderMeshData HalfEdgeMesh::triangulate() const {
    RenderMeshData data;
    size_t corner_cap = half_edges.size();
    size_t tri_cap = triangle_count();
    data.positions.reserve(corner_cap);
    data.normals.reserve(corner_cap);
    data.uvs.reserve(corner_cap);
    data.indices.reserve(tri_cap * 3);
    data.triangle_faces.reserve(tri_cap);
    data.corner_vertices.reserve(corner_cap);
    data.wireframe_positions.reserve(edges.size() * 2);
    data.wireframe_vertices.reserve(edges.size() * 2);
    data.triangle_normals.reserve(tri_cap);
    data.corner_to_triangle.reserve(corner_cap);
    size_t v_slots = vertices.slot_count();
    size_t f_slots = faces.slot_count();
    data.vertex_to_corners.resize(v_slots);
    data.vertex_to_wire.resize(v_slots);
    data.vertex_to_triangles.resize(v_slots);

    std::vector<Vec3> face_normals(f_slots, Vec3::unit_y());
    std::vector<std::vector<Vec3>> vertex_face_normals(v_slots);
    std::vector<VertexId> verts_scratch;
    verts_scratch.reserve(8);

    faces.for_each([&](FaceId face_id, const Face& face) {
        verts_scratch.clear();
        HalfEdgeId cur = face.half_edge;
        size_t max_steps = std::max<size_t>(half_edges.size(), 1);
        for (size_t step = 0; step < max_steps; ++step) {
            const HalfEdge* he = half_edges.get(cur);
            if (!he) break;
            verts_scratch.push_back(he->origin);
            cur = he->next;
            if (cur == face.half_edge) break;
        }
        if (verts_scratch.size() < 3) return;

        Vec3 raw_n = Vec3::zero();
        for (size_t i = 0; i < verts_scratch.size(); ++i) {
            Vec3 c = vertices[verts_scratch[i]].position;
            Vec3 nx = vertices[verts_scratch[(i + 1) % verts_scratch.size()]].position;
            raw_n.x += (c.y - nx.y) * (c.z + nx.z);
            raw_n.y += (c.z - nx.z) * (c.x + nx.x);
            raw_n.z += (c.x - nx.x) * (c.y + nx.y);
        }
        Vec3 unit_n = (raw_n.length_squared() > 1.0e-12f) ? raw_n.normalized() : Vec3::unit_y();
        face_normals[face_id.index] = unit_n;
        for (VertexId vid : verts_scratch) {
            vertex_face_normals[vid.index].push_back(unit_n);
        }

        uint32_t base = static_cast<uint32_t>(data.positions.size());
        uint32_t first_tri = static_cast<uint32_t>(data.triangle_faces.size());
        for (size_t local_i = 0; local_i < verts_scratch.size(); ++local_i) {
            VertexId vid = verts_scratch[local_i];
            Vec3 pos = vertices[vid].position;
            data.bounds.grow_point(pos);
            uint32_t corner_idx = base + static_cast<uint32_t>(local_i);
            data.positions.push_back(pos.to_array());
            data.corner_vertices.push_back(vid);
            data.normals.push_back(unit_n.to_array());
            data.uvs.push_back({0.0f, 0.0f});
            data.vertex_to_corners[vid.index].push_back(corner_idx);
            data.corner_to_triangle.push_back(first_tri);
        }

        for (size_t i = 1; i + 1 < verts_scratch.size(); ++i) {
            uint32_t ti = static_cast<uint32_t>(data.triangle_faces.size());
            uint32_t i0 = base;
            uint32_t i1 = base + static_cast<uint32_t>(i);
            uint32_t i2 = base + static_cast<uint32_t>(i + 1);
            data.indices.push_back(i0);
            data.indices.push_back(i1);
            data.indices.push_back(i2);
            data.triangle_faces.push_back(face_id);
            data.triangle_normals.push_back(unit_n);
            data.vertex_to_triangles[data.corner_vertices[i0].index].push_back(ti);
            data.vertex_to_triangles[data.corner_vertices[i1].index].push_back(ti);
            data.vertex_to_triangles[data.corner_vertices[i2].index].push_back(ti);
        }
    });

    size_t tri_count = data.indices.size() / 3;
    ThreadPool::global().parallel_for(tri_count, 1024, [&](size_t begin, size_t end) {
        for (size_t ti = begin; ti < end; ++ti) {
            Vec3 fn_unit = face_normals[data.triangle_faces[ti].index];
            for (size_t k = 0; k < 3; ++k) {
                uint32_t idx = data.indices[ti * 3 + k];
                const auto& list = vertex_face_normals[data.corner_vertices[idx].index];
                Vec3 sum = Vec3::zero();
                for (const Vec3& other : list) {
                    if (fn_unit.dot(other) >= kSmoothCosThreshold) sum += other;
                }
                if (sum.length_squared() > 1.0e-12f) {
                    data.normals[idx] = sum.normalized().to_array();
                }
            }
        }
    });

    std::vector<std::pair<VertexId, VertexId>> sharp_edges;
    std::vector<std::pair<VertexId, VertexId>> smooth_edges;
    sharp_edges.reserve(edges.size());
    smooth_edges.reserve(edges.size());

    edges.for_each([&](EdgeId, const Edge& edge) {
        const HalfEdge* he = half_edges.get(edge.half_edge);
        if (!he) return;
        const HalfEdge* next_he = half_edges.get(he->next);
        if (!next_he) return;
        VertexId a = he->origin;
        VertexId b = next_he->origin;

        bool is_sharp = !he->twin.has_value() || edge.crease > 0.01f;
        if (!is_sharp) {
            const HalfEdge* tw = half_edges.get(*he->twin);
            if (!tw || he->face.index >= face_normals.size() || tw->face.index >= face_normals.size()) {
                is_sharp = true;
            } else {
                const Vec3& na = face_normals[he->face.index];
                const Vec3& nb = face_normals[tw->face.index];
                if (na.dot(nb) < kSmoothCosThreshold) {
                    is_sharp = true;
                }
            }
        }
        if (is_sharp) {
            sharp_edges.emplace_back(a, b);
        } else {
            smooth_edges.emplace_back(a, b);
        }
    });

    auto push_wire_pair = [&](VertexId a, VertexId b) {
        uint32_t wa = static_cast<uint32_t>(data.wireframe_positions.size());
        uint32_t wb = wa + 1;
        data.wireframe_positions.push_back(vertices[a].position.to_array());
        data.wireframe_positions.push_back(vertices[b].position.to_array());
        data.wireframe_vertices.push_back(a);
        data.wireframe_vertices.push_back(b);
        data.vertex_to_wire[a.index].push_back(wa);
        data.vertex_to_wire[b.index].push_back(wb);
    };

    for (const auto& [a, b] : sharp_edges) push_wire_pair(a, b);
    data.sharp_wire_vertex_count = static_cast<uint32_t>(data.wireframe_positions.size());
    for (const auto& [a, b] : smooth_edges) push_wire_pair(a, b);

    return data;
}

std::optional<std::string> HalfEdgeMesh::validate() const {
    std::optional<std::string> err;

    vertices.for_each([&](VertexId vid, const Vertex& v) {
        if (err) return;
        if (!v.position.is_finite()) {
            err = "vertex has non-finite position";
            return;
        }
        if (v.outgoing.has_value()) {
            const HalfEdge* he = half_edges.get(*v.outgoing);
            if (!he) {
                err = "dangling vertex outgoing edge";
                return;
            }
            if (he->origin != vid) {
                err = "vertex outgoing half-edge origin mismatch";
            }
        }
    });
    if (err) return err;

    half_edges.for_each([&](HalfEdgeId he_id, const HalfEdge& he) {
        if (err) return;
        if (!vertices.contains(he.origin)) {
            err = "half-edge origin missing";
            return;
        }
        if (!edges.contains(he.edge)) {
            err = "half-edge edge missing";
            return;
        }
        if (!faces.contains(he.face)) {
            err = "half-edge face missing";
            return;
        }
        const HalfEdge* next = half_edges.get(he.next);
        if (!next) {
            err = "half-edge next missing";
            return;
        }
        if (next->prev != he_id) {
            err = "next/prev reciprocity broken";
            return;
        }
        if (he.twin.has_value()) {
            const HalfEdge* twin = half_edges.get(*he.twin);
            if (!twin) {
                err = "twin missing";
                return;
            }
            if (twin->twin != he_id) {
                err = "twin symmetry broken";
                return;
            }
            if (twin->origin != next->origin) {
                err = "twin orientation mismatch";
            }
        }
    });
    if (err) return err;

    faces.for_each([&](FaceId face_id, const Face& face) {
        if (err) return;
        if (!half_edges.contains(face.half_edge)) {
            err = "face entry half-edge missing";
            return;
        }
        if (face_vertices(face_id).size() < 3) {
            err = "face degree < 3";
        }
    });

    return err;
}

HalfEdgeMesh HalfEdgeMesh::unit_cube(float h) {
    std::vector<Vec3> positions = {
        {-h, -h,  h},
        { h, -h,  h},
        { h,  h,  h},
        {-h,  h,  h},
        {-h, -h, -h},
        { h, -h, -h},
        { h,  h, -h},
        {-h,  h, -h},
    };
    std::vector<std::vector<size_t>> faces = {
        {0, 1, 2, 3},
        {5, 4, 7, 6},
        {1, 5, 6, 2},
        {4, 0, 3, 7},
        {3, 2, 6, 7},
        {4, 5, 1, 0},
    };
    return from_indexed_faces(positions, faces);
}

HalfEdgeMesh HalfEdgeMesh::uv_sphere(float radius, size_t segments, size_t rings) {
    size_t segs = std::max<size_t>(segments, 6);
    size_t rngs = std::max<size_t>(rings, 4);
    std::vector<Vec3> positions;
    positions.reserve(2 + (rngs - 1) * segs);
    std::vector<std::vector<size_t>> faces;
    faces.reserve(rngs * segs);

    size_t north = 0;
    positions.push_back({0.0f, radius, 0.0f});
    for (size_t r = 1; r < rngs; ++r) {
        float phi = kPi * (static_cast<float>(r) / static_cast<float>(rngs));
        float y = radius * std::cos(phi);
        float ring_r = radius * std::sin(phi);
        for (size_t s = 0; s < segs; ++s) {
            float theta = kTau * (static_cast<float>(s) / static_cast<float>(segs));
            positions.push_back({ring_r * std::cos(theta), y, ring_r * std::sin(theta)});
        }
    }
    size_t south = positions.size();
    positions.push_back({0.0f, -radius, 0.0f});

    for (size_t s = 0; s < segs; ++s) {
        size_t s_next = (s + 1) % segs;
        faces.push_back({north, 1 + s_next, 1 + s});
    }
    for (size_t r = 0; r + 2 < rngs; ++r) {
        size_t row0 = 1 + r * segs;
        size_t row1 = row0 + segs;
        for (size_t s = 0; s < segs; ++s) {
            size_t s_next = (s + 1) % segs;
            faces.push_back({row0 + s, row0 + s_next, row1 + s_next, row1 + s});
        }
    }
    size_t last_row = 1 + (rngs - 2) * segs;
    for (size_t s = 0; s < segs; ++s) {
        size_t s_next = (s + 1) % segs;
        faces.push_back({south, last_row + s, last_row + s_next});
    }
    return from_indexed_faces(positions, faces);
}

HalfEdgeMesh HalfEdgeMesh::torus(float major_radius, float minor_radius,
                                 size_t major_segments, size_t minor_segments) {
    size_t u_cnt = std::max<size_t>(major_segments, 8);
    size_t v_cnt = std::max<size_t>(minor_segments, 6);
    std::vector<Vec3> positions;
    positions.reserve(u_cnt * v_cnt);
    std::vector<std::vector<size_t>> faces;
    faces.reserve(u_cnt * v_cnt);

    for (size_t i = 0; i < u_cnt; ++i) {
        float u = kTau * (static_cast<float>(i) / static_cast<float>(u_cnt));
        float su = std::sin(u), cu = std::cos(u);
        for (size_t j = 0; j < v_cnt; ++j) {
            float v = kTau * (static_cast<float>(j) / static_cast<float>(v_cnt));
            float sv = std::sin(v), cv = std::cos(v);
            float ring = major_radius + minor_radius * cv;
            positions.push_back({ring * cu, minor_radius * sv, ring * su});
        }
    }

    for (size_t i = 0; i < u_cnt; ++i) {
        size_t i_next = (i + 1) % u_cnt;
        for (size_t j = 0; j < v_cnt; ++j) {
            size_t j_next = (j + 1) % v_cnt;
            size_t a = i * v_cnt + j;
            size_t b = i_next * v_cnt + j;
            size_t c = i_next * v_cnt + j_next;
            size_t d = i * v_cnt + j_next;
            faces.push_back({a, d, c, b});
        }
    }
    return from_indexed_faces(positions, faces);
}

HalfEdgeMesh HalfEdgeMesh::cylinder(float radius, float height, size_t segments) {
    size_t segs = std::max<size_t>(segments, 6);
    float half_h = height * 0.5f;
    std::vector<Vec3> positions;
    positions.reserve(segs * 2);
    std::vector<std::vector<size_t>> faces;
    faces.reserve(segs + 2);

    for (size_t s = 0; s < segs; ++s) {
        float theta = kTau * (static_cast<float>(s) / static_cast<float>(segs));
        positions.push_back({radius * std::cos(theta), -half_h, radius * std::sin(theta)});
    }
    for (size_t s = 0; s < segs; ++s) {
        float theta = kTau * (static_cast<float>(s) / static_cast<float>(segs));
        positions.push_back({radius * std::cos(theta), half_h, radius * std::sin(theta)});
    }

    for (size_t s = 0; s < segs; ++s) {
        size_t sn = (s + 1) % segs;
        faces.push_back({s, segs + s, segs + sn, sn});
    }
    std::vector<size_t> top_cap(segs);
    std::vector<size_t> bottom_cap(segs);
    for (size_t s = 0; s < segs; ++s) {
        top_cap[s] = segs + (segs - 1 - s);
        bottom_cap[s] = s;
    }
    faces.push_back(std::move(top_cap));
    faces.push_back(std::move(bottom_cap));
    return from_indexed_faces(positions, faces);
}

HalfEdgeMesh HalfEdgeMesh::plane_grid(float size, size_t sub_x, size_t sub_z) {
    size_t sx = std::max<size_t>(sub_x, 1);
    size_t sz = std::max<size_t>(sub_z, 1);
    float half = size * 0.5f;
    std::vector<Vec3> positions;
    positions.reserve((sx + 1) * (sz + 1));
    std::vector<std::vector<size_t>> faces;
    faces.reserve(sx * sz);

    for (size_t iz = 0; iz <= sz; ++iz) {
        float z = -half + size * (static_cast<float>(iz) / static_cast<float>(sz));
        for (size_t ix = 0; ix <= sx; ++ix) {
            float x = -half + size * (static_cast<float>(ix) / static_cast<float>(sx));
            positions.push_back({x, 0.0f, z});
        }
    }
    size_t stride = sx + 1;
    for (size_t iz = 0; iz < sz; ++iz) {
        for (size_t ix = 0; ix < sx; ++ix) {
            size_t a = iz * stride + ix;
            size_t b = a + 1;
            size_t c = b + stride;
            size_t d = a + stride;
            faces.push_back({a, d, c, b});
        }
    }
    return from_indexed_faces(positions, faces);
}

void HalfEdgeMesh::bump(MeshDirtyFlags flags) {
    ++generation;
    dirty.positions |= flags.positions;
    dirty.normals |= flags.normals;
    dirty.topology |= flags.topology;
    dirty.uvs |= flags.uvs;
}

} // namespace matcad
