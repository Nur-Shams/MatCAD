#include "matcad/modeling.hpp"
#include "matcad/thread_pool.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <unordered_map>
#include <unordered_set>

namespace matcad {

namespace {

uint64_t edge_key(size_t a, size_t b) {
    uint64_t lo = static_cast<uint64_t>(std::min(a, b));
    uint64_t hi = static_cast<uint64_t>(std::max(a, b));
    return (lo << 32) | hi;
}

uint64_t dir_edge_key(size_t a, size_t b) {
    return (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
}

struct ExtractedMesh {
    std::vector<Vec3> positions;
    std::vector<std::vector<size_t>> faces;
    std::unordered_map<VertexId, size_t> v_to_idx;
    std::unordered_map<FaceId, size_t> f_to_idx;
    std::unordered_map<uint64_t, float> creases;
};

ExtractedMesh extract_mesh(const HalfEdgeMesh& mesh) {
    ExtractedMesh em;
    em.positions.reserve(mesh.vertices.size());
    em.faces.reserve(mesh.faces.size());

    mesh.vertices.for_each([&](VertexId vid, const Vertex& v) {
        size_t idx = em.positions.size();
        em.v_to_idx[vid] = idx;
        em.positions.push_back(v.position);
    });

    mesh.faces.for_each([&](FaceId fid, const Face&) {
        auto fvs = mesh.face_vertices(fid);
        if (fvs.size() < 3) return;
        std::vector<size_t> poly;
        poly.reserve(fvs.size());
        for (VertexId vid : fvs) {
            auto it = em.v_to_idx.find(vid);
            if (it != em.v_to_idx.end()) poly.push_back(it->second);
        }
        if (poly.size() >= 3) {
            em.f_to_idx[fid] = em.faces.size();
            em.faces.push_back(std::move(poly));
        }
    });

    mesh.edges.for_each([&](EdgeId eid, const Edge& e) {
        if (e.crease <= 1.0e-5f) return;
        if (auto vp = mesh.edge_vertices(eid)) {
            auto ita = em.v_to_idx.find(vp->first);
            auto itb = em.v_to_idx.find(vp->second);
            if (ita != em.v_to_idx.end() && itb != em.v_to_idx.end()) {
                em.creases[edge_key(ita->second, itb->second)] = e.crease;
            }
        }
    });
    return em;
}

HalfEdgeMesh build_mesh_compact(
    const std::vector<Vec3>& positions,
    const std::vector<std::vector<size_t>>& faces_in,
    const std::unordered_map<uint64_t, float>* creases = nullptr) {
    // Strip degenerate polygons & compact unused vertices
    std::vector<std::vector<size_t>> clean_faces;
    clean_faces.reserve(faces_in.size());
    std::vector<bool> used(positions.size(), false);

    for (const auto& f : faces_in) {
        std::vector<size_t> poly;
        poly.reserve(f.size());
        for (size_t idx : f) {
            if (idx >= positions.size()) continue;
            if (!poly.empty() && poly.back() == idx) continue;
            poly.push_back(idx);
        }
        if (poly.size() >= 2 && poly.front() == poly.back()) poly.pop_back();
        if (poly.size() < 3) continue;
        // Deduplicate non-adjacent identical indices
        std::unordered_set<size_t> seen;
        bool valid = true;
        for (size_t idx : poly) {
            if (!seen.insert(idx).second) { valid = false; break; }
        }
        if (!valid || poly.size() < 3) continue;
        for (size_t idx : poly) used[idx] = true;
        clean_faces.push_back(std::move(poly));
    }

    if (clean_faces.empty()) {
        return HalfEdgeMesh::unit_cube(0.5f);
    }

    std::vector<Vec3> compact_pos;
    std::vector<size_t> remap(positions.size(), SIZE_MAX);
    compact_pos.reserve(positions.size());
    for (size_t i = 0; i < positions.size(); ++i) {
        if (used[i]) {
            remap[i] = compact_pos.size();
            compact_pos.push_back(positions[i]);
        }
    }
    for (auto& f : clean_faces) {
        for (size_t& idx : f) idx = remap[idx];
    }

    HalfEdgeMesh out = HalfEdgeMesh::from_indexed_faces_lenient(compact_pos, clean_faces);
    if (creases && !creases->empty()) {
        // Re-apply edge crease weights by matching remapped vertex indices
        std::unordered_map<uint64_t, float> remapped_creases;
        for (const auto& [k, w] : *creases) {
            size_t a = static_cast<size_t>(k >> 32);
            size_t b = static_cast<size_t>(k & 0xffffffffu);
            if (a < remap.size() && b < remap.size() && remap[a] != SIZE_MAX && remap[b] != SIZE_MAX) {
                remapped_creases[edge_key(remap[a], remap[b])] = w;
            }
        }
        std::vector<VertexId> vkeys = out.vertices.keys();
        std::unordered_map<VertexId, size_t> v_idx;
        for (size_t i = 0; i < vkeys.size(); ++i) v_idx[vkeys[i]] = i;
        out.edges.for_each([&](EdgeId eid, Edge& e) {
            if (auto vp = out.edge_vertices(eid)) {
                auto ia = v_idx.find(vp->first);
                auto ib = v_idx.find(vp->second);
                if (ia != v_idx.end() && ib != v_idx.end()) {
                    auto cit = remapped_creases.find(edge_key(ia->second, ib->second));
                    if (cit != remapped_creases.end()) e.crease = cit->second;
                }
            }
        });
    }
    return out;
}

Vec3 poly_normal(const std::vector<Vec3>& pos, const std::vector<size_t>& f) {
    Vec3 n = Vec3::zero();
    for (size_t i = 0; i < f.size(); ++i) {
        const Vec3& a = pos[f[i]];
        const Vec3& b = pos[f[(i + 1) % f.size()]];
        n.x += (a.y - b.y) * (a.z + b.z);
        n.y += (a.z - b.z) * (a.x + b.x);
        n.z += (a.x - b.x) * (a.y + b.y);
    }
    return n.normalized();
}

Vec3 poly_centroid(const std::vector<Vec3>& pos, const std::vector<size_t>& f) {
    Vec3 c = Vec3::zero();
    for (size_t idx : f) c += pos[idx];
    return f.empty() ? Vec3::zero() : (c / static_cast<float>(f.size()));
}

std::vector<Vec3> compute_vertex_normals(
    const std::vector<Vec3>& pos, const std::vector<std::vector<size_t>>& faces) {
    std::vector<Vec3> vn(pos.size(), Vec3::zero());
    for (const auto& f : faces) {
        Vec3 fn = poly_normal(pos, f);
        for (size_t idx : f) vn[idx] += fn;
    }
    for (auto& n : vn) {
        Vec3 nn = n.normalized();
        n = (nn.length_squared() > 0.5f) ? nn : Vec3::unit_y();
    }
    return vn;
}

std::unordered_set<size_t> selected_face_indices(const ExtractedMesh& em, const MeshSelection& sel) {
    std::unordered_set<size_t> out;
    for (FaceId fid : sel.faces) {
        auto it = em.f_to_idx.find(fid);
        if (it != em.f_to_idx.end()) out.insert(it->second);
    }
    if (out.empty()) {
        for (size_t i = 0; i < em.faces.size(); ++i) out.insert(i);
    }
    return out;
}

std::unordered_set<size_t> selected_vert_indices(
    const HalfEdgeMesh& mesh, const ExtractedMesh& em, const MeshSelection& sel) {
    std::unordered_set<size_t> out;
    for (VertexId vid : sel.affected_vertices(mesh)) {
        auto it = em.v_to_idx.find(vid);
        if (it != em.v_to_idx.end()) out.insert(it->second);
    }
    if (out.empty()) {
        for (size_t i = 0; i < em.positions.size(); ++i) out.insert(i);
    }
    return out;
}

std::unordered_set<uint64_t> selected_edge_keys(
    const HalfEdgeMesh& mesh, const ExtractedMesh& em, const MeshSelection& sel) {
    std::unordered_set<uint64_t> out;
    for (EdgeId eid : sel.edges) {
        if (auto vp = mesh.edge_vertices(eid)) {
            auto ia = em.v_to_idx.find(vp->first);
            auto ib = em.v_to_idx.find(vp->second);
            if (ia != em.v_to_idx.end() && ib != em.v_to_idx.end()) {
                out.insert(edge_key(ia->second, ib->second));
            }
        }
    }
    if (out.empty() && !sel.faces.empty()) {
        for (FaceId fid : sel.faces) {
            auto it = em.f_to_idx.find(fid);
            if (it == em.f_to_idx.end()) continue;
            const auto& f = em.faces[it->second];
            for (size_t i = 0; i < f.size(); ++i) {
                out.insert(edge_key(f[i], f[(i + 1) % f.size()]));
            }
        }
    }
    return out;
}

} // namespace

// =========================================================================
// Parametric Primitives (Iter 11)
// =========================================================================

HalfEdgeMesh make_cone(float radius, float height, size_t segments) {
    size_t segs = std::max<size_t>(segments, 3);
    float r = std::max(radius, 0.02f);
    float h = std::max(height, 0.02f);
    std::vector<Vec3> pos;
    pos.reserve(segs + 1);
    for (size_t i = 0; i < segs; ++i) {
        float ang = kTau * static_cast<float>(i) / static_cast<float>(segs);
        pos.push_back({std::cos(ang) * r, -h * 0.5f, std::sin(ang) * r});
    }
    size_t apex = pos.size();
    pos.push_back({0.0f, h * 0.5f, 0.0f});

    std::vector<std::vector<size_t>> faces;
    faces.reserve(segs + 1);
    for (size_t i = 0; i < segs; ++i) {
        size_t j = (i + 1) % segs;
        faces.push_back({j, i, apex});
    }
    // Bottom n-gon cap
    std::vector<size_t> cap(segs);
    for (size_t i = 0; i < segs; ++i) cap[i] = i;
    faces.push_back(std::move(cap));
    return HalfEdgeMesh::from_indexed_faces_lenient(pos, faces);
}

HalfEdgeMesh make_capsule(float radius, float height, size_t segments, size_t rings) {
    size_t segs = std::max<size_t>(segments, 6);
    size_t hemi = std::max<size_t>(rings / 2, 3);
    float r = std::max(radius, 0.02f);
    float cyl_half = std::max((height - 2.0f * r) * 0.5f, 0.02f);

    std::vector<Vec3> pos;
    pos.push_back({0.0f, cyl_half + r, 0.0f}); // top pole = 0

    // Upper hemisphere rings
    for (size_t k = 1; k <= hemi; ++k) {
        float phi = (kPi * 0.5f) * static_cast<float>(k) / static_cast<float>(hemi);
        float y = cyl_half + std::cos(phi) * r;
        float rr = std::sin(phi) * r;
        for (size_t i = 0; i < segs; ++i) {
            float th = kTau * static_cast<float>(i) / static_cast<float>(segs);
            pos.push_back({std::cos(th) * rr, y, std::sin(th) * rr});
        }
    }
    // Lower hemisphere rings
    for (size_t k = 0; k < hemi; ++k) {
        float phi = (kPi * 0.5f) + (kPi * 0.5f) * static_cast<float>(k) / static_cast<float>(hemi);
        float y = -cyl_half + std::cos(phi) * r;
        float rr = std::sin(phi) * r;
        for (size_t i = 0; i < segs; ++i) {
            float th = kTau * static_cast<float>(i) / static_cast<float>(segs);
            pos.push_back({std::cos(th) * rr, y, std::sin(th) * rr});
        }
    }
    size_t bot_pole = pos.size();
    pos.push_back({0.0f, -(cyl_half + r), 0.0f});

    size_t total_rings = hemi * 2;
    auto ring_v = [&](size_t ring, size_t i) { return 1 + ring * segs + (i % segs); };

    std::vector<std::vector<size_t>> faces;
    for (size_t i = 0; i < segs; ++i) {
        faces.push_back({0, ring_v(0, i + 1), ring_v(0, i)});
    }
    for (size_t ring = 0; ring + 1 < total_rings; ++ring) {
        for (size_t i = 0; i < segs; ++i) {
            faces.push_back({
                ring_v(ring, i),
                ring_v(ring, i + 1),
                ring_v(ring + 1, i + 1),
                ring_v(ring + 1, i),
            });
        }
    }
    size_t last_ring = total_rings - 1;
    for (size_t i = 0; i < segs; ++i) {
        faces.push_back({ring_v(last_ring, i), ring_v(last_ring, i + 1), bot_pole});
    }
    return HalfEdgeMesh::from_indexed_faces_lenient(pos, faces);
}

HalfEdgeMesh make_pen_quad_strip(const std::vector<Vec3>& points, float width) {
    if (points.size() < 2) {
        return HalfEdgeMesh::plane_grid(1.2f, 2, 2);
    }
    float hw = std::max(width * 0.5f, 0.02f);
    std::vector<Vec3> pos;
    pos.reserve(points.size() * 2);
    for (size_t i = 0; i < points.size(); ++i) {
        Vec3 dir;
        if (i == 0) dir = (points[1] - points[0]).normalized();
        else if (i + 1 == points.size()) dir = (points[i] - points[i - 1]).normalized();
        else dir = (points[i + 1] - points[i - 1]).normalized();
        if (dir.length_squared() < 1.0e-5f) dir = Vec3::unit_x();
        Vec3 side = dir.cross(Vec3::unit_y()).normalized();
        if (side.length_squared() < 1.0e-5f) side = Vec3::unit_z();
        pos.push_back(points[i] - side * hw);
        pos.push_back(points[i] + side * hw);
    }
    std::vector<std::vector<size_t>> faces;
    for (size_t i = 0; i + 1 < points.size(); ++i) {
        size_t a = i * 2;
        size_t b = a + 1;
        size_t c = a + 3;
        size_t d = a + 2;
        faces.push_back({a, b, c, d});
    }
    return HalfEdgeMesh::from_indexed_faces_lenient(pos, faces);
}

// =========================================================================
// Core Modeling: Extrude, Edge Extend, Thicken, Inset, Bevel (Iters 12-14)
// =========================================================================

namespace {

Vec3 compute_miter_offset(const Vec3& p_prev, const Vec3& p, const Vec3& p_next, const Vec3& face_n, float dist) {
    Vec3 e1 = (p - p_prev);
    Vec3 e2 = (p_next - p);
    float l1 = e1.length();
    float l2 = e2.length();
    if (l1 < 1.0e-5f || l2 < 1.0e-5f) return Vec3::zero();
    e1 = e1 / l1;
    e2 = e2 / l2;
    // Inward edge normals on CCW face
    Vec3 n1 = face_n.cross(e1).normalized();
    Vec3 n2 = face_n.cross(e2).normalized();
    Vec3 bis = n1 + n2;
    float blen = bis.length();
    if (blen < 1.0e-4f) return n1 * dist;
    bis = bis / blen;
    float denom = std::max(bis.dot(n1), 0.35f);
    float miter_len = std::clamp(dist / denom, -std::min(l1, l2) * 0.48f, std::min(l1, l2) * 0.48f);
    return bis * miter_len;
}

} // namespace

ModelingResult op_bevel_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float shift, float inset,
    bool group_polys, uint32_t segments) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sel_f = selected_face_indices(em, sel);
    if (sel_f.empty()) return {false, mesh, "No polygons to bevel/extrude"};

    uint32_t segs = std::clamp(segments, 1u, 6u);
    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces;
    out_faces.reserve(em.faces.size() + sel_f.size() * 6 * segs);

    if (!group_polys) {
        for (size_t fi = 0; fi < em.faces.size(); ++fi) {
            const auto& f = em.faces[fi];
            if (!sel_f.count(fi)) {
                out_faces.push_back(f);
                continue;
            }
            Vec3 n = poly_normal(em.positions, f);
            Vec3 c = poly_centroid(em.positions, f);
            std::vector<Vec3> target_pts(f.size());
            for (size_t i = 0; i < f.size(); ++i) {
                size_t vp = f[(i + f.size() - 1) % f.size()];
                size_t v = f[i];
                size_t vn = f[(i + 1) % f.size()];
                Vec3 p = em.positions[v];
                Vec3 off = (std::abs(inset) > 1.0e-5f)
                               ? compute_miter_offset(em.positions[vp], p, em.positions[vn], n, inset)
                               : Vec3::zero();
                // Clamp against centroid overshoot on thin faces
                Vec3 candidate = p + off;
                Vec3 to_c = c - p;
                if (to_c.length_squared() > 1.0e-6f && inset > 0.0f) {
                    float proj = off.dot(to_c.normalized());
                    if (proj > to_c.length() * 0.92f) {
                        candidate = p + to_c * 0.92f;
                    }
                }
                target_pts[i] = candidate + n * shift;
            }

            std::vector<size_t> prev_ring = f;
            for (uint32_t s = 1; s <= segs; ++s) {
                float t = static_cast<float>(s) / static_cast<float>(segs);
                // Smooth convex profile when multi-segment
                float t_in = (segs > 1) ? std::sin(t * kPi * 0.5f) : t;
                float t_sh = (segs > 1) ? (1.0f - std::cos(t * kPi * 0.5f)) : t;
                std::vector<size_t> ring;
                ring.reserve(f.size());
                for (size_t i = 0; i < f.size(); ++i) {
                    Vec3 p0 = em.positions[f[i]];
                    Vec3 pt = target_pts[i];
                    Vec3 horiz = (pt - n * shift) - p0;
                    Vec3 np = p0 + horiz * t_in + n * (shift * t_sh);
                    ring.push_back(pos.size());
                    pos.push_back(np);
                }
                for (size_t i = 0; i < f.size(); ++i) {
                    size_t j = (i + 1) % f.size();
                    out_faces.push_back({prev_ring[i], prev_ring[j], ring[j], ring[i]});
                }
                prev_ring = std::move(ring);
            }
            out_faces.push_back(std::move(prev_ring));
        }
    } else {
        // Grouped polygon region bevel/extrude: compute mitered boundary edge-bisector offsets
        std::unordered_map<uint64_t, size_t> dir_counts;
        for (size_t fi : sel_f) {
            const auto& f = em.faces[fi];
            for (size_t i = 0; i < f.size(); ++i) {
                dir_counts[dir_edge_key(f[i], f[(i + 1) % f.size()])]++;
            }
        }
        std::unordered_map<size_t, Vec3> vert_norm;
        std::unordered_map<size_t, std::vector<std::pair<size_t, size_t>>> boundary_edges_at;
        std::unordered_set<size_t> region_verts;
        Vec3 region_center = Vec3::zero();
        for (size_t fi : sel_f) {
            const auto& f = em.faces[fi];
            Vec3 fn = poly_normal(em.positions, f);
            for (size_t i = 0; i < f.size(); ++i) {
                size_t a = f[i], b = f[(i + 1) % f.size()];
                vert_norm[a] += fn;
                region_verts.insert(a);
                if (!dir_counts.count(dir_edge_key(b, a))) {
                    boundary_edges_at[a].emplace_back(a, b);
                    boundary_edges_at[b].emplace_back(a, b);
                }
            }
        }
        for (size_t v : region_verts) region_center += em.positions[v];
        if (!region_verts.empty()) region_center = region_center / static_cast<float>(region_verts.size());

        std::unordered_map<size_t, Vec3> vert_horiz;
        std::unordered_map<size_t, Vec3> vert_n_unit;
        for (size_t v : region_verts) {
            Vec3 n = vert_norm[v].normalized();
            if (n.length_squared() < 0.25f) n = Vec3::unit_y();
            vert_n_unit[v] = n;
            Vec3 p = em.positions[v];
            Vec3 horiz = Vec3::zero();
            if (std::abs(inset) > 1.0e-5f) {
                auto bit = boundary_edges_at.find(v);
                if (bit != boundary_edges_at.end() && bit->second.size() == 2) {
                    auto [a0, b0] = bit->second[0];
                    auto [a1, b1] = bit->second[1];
                    // Identify incoming (prev -> v) and outgoing (v -> next)
                    size_t v_prev = (b0 == v) ? a0 : a1;
                    size_t v_next = (a0 == v) ? b0 : b1;
                    horiz = compute_miter_offset(em.positions[v_prev], p, em.positions[v_next], n, inset);
                } else if (!region_verts.empty()) {
                    Vec3 to_c = region_center - p;
                    to_c = to_c - n * to_c.dot(n);
                    float len = to_c.length();
                    if (len > 1.0e-4f) horiz = (to_c / len) * std::min(inset, len * 0.85f);
                }
            }
            vert_horiz[v] = horiz;
        }

        // Build per-segment duplicated vertices
        std::vector<std::unordered_map<size_t, size_t>> seg_dups(segs);
        for (uint32_t s = 1; s <= segs; ++s) {
            float t = static_cast<float>(s) / static_cast<float>(segs);
            float t_in = (segs > 1) ? std::sin(t * kPi * 0.5f) : t;
            float t_sh = (segs > 1) ? (1.0f - std::cos(t * kPi * 0.5f)) : t;
            for (size_t v : region_verts) {
                Vec3 np = em.positions[v] + vert_horiz[v] * t_in + vert_n_unit[v] * (shift * t_sh);
                seg_dups[s - 1][v] = pos.size();
                pos.push_back(np);
            }
        }

        for (size_t fi = 0; fi < em.faces.size(); ++fi) {
            const auto& f = em.faces[fi];
            if (!sel_f.count(fi)) {
                out_faces.push_back(f);
                continue;
            }
            std::vector<size_t> top;
            top.reserve(f.size());
            for (size_t v : f) top.push_back(seg_dups.back()[v]);
            out_faces.push_back(std::move(top));

            for (size_t i = 0; i < f.size(); ++i) {
                size_t a = f[i];
                size_t b = f[(i + 1) % f.size()];
                if (!dir_counts.count(dir_edge_key(b, a))) {
                    size_t pa = a, pb = b;
                    for (uint32_t s = 0; s < segs; ++s) {
                        size_t na = seg_dups[s][a];
                        size_t nb = seg_dups[s][b];
                        out_faces.push_back({pa, pb, nb, na});
                        pa = na;
                        pb = nb;
                    }
                }
            }
        }
    }

    return {true, build_mesh_compact(pos, out_faces, &em.creases),
            "Poly Bevel/Extrude (" + std::to_string(sel_f.size()) + " faces, segs=" + std::to_string(segs) + ")"};
}

ModelingResult op_extrude_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float shift, bool group_polys) {
    auto res = op_bevel_polygons(mesh, sel, shift, 0.0f, group_polys, 1);
    res.summary = "Extrude Polygons (shift=" + std::to_string(shift) + ")";
    return res;
}

ModelingResult op_inset_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float inset, bool group_polys) {
    auto res = op_bevel_polygons(mesh, sel, 0.0f, std::max(inset, 0.002f), group_polys, 1);
    res.summary = "Inset Polygons (inset=" + std::to_string(inset) + ")";
    return res;
}

ModelingResult op_edge_extend(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float offset, const Vec3& direction) {
    ExtractedMesh em = extract_mesh(mesh);
    auto ek = selected_edge_keys(mesh, em, sel);
    if (ek.empty()) return {false, mesh, "No edges selected for Edge Extend"};

    Vec3 dir = direction.normalized();
    if (dir.length_squared() < 0.5f) dir = Vec3::unit_y();

    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces = em.faces;
    std::unordered_map<size_t, size_t> dup;

    // Collect directed edges matching selected undirected edge keys
    std::set<std::pair<size_t, size_t>> done;
    for (const auto& f : em.faces) {
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            uint64_t k = edge_key(a, b);
            if (!ek.count(k)) continue;
            if (done.count({std::min(a, b), std::max(a, b)})) continue;
            done.insert({std::min(a, b), std::max(a, b)});
            if (!dup.count(a)) { dup[a] = pos.size(); pos.push_back(em.positions[a] + dir * offset); }
            if (!dup.count(b)) { dup[b] = pos.size(); pos.push_back(em.positions[b] + dir * offset); }
            out_faces.push_back({b, a, dup[a], dup[b]});
        }
    }
    return {true, build_mesh_compact(pos, out_faces, &em.creases),
            "Edge Extend (" + std::to_string(done.size()) + " edges)"};
}

ModelingResult op_thicken(const HalfEdgeMesh& mesh, float thickness) {
    ExtractedMesh em = extract_mesh(mesh);
    if (em.faces.empty()) return {false, mesh, "Empty mesh"};
    auto vn = compute_vertex_normals(em.positions, em.faces);

    size_t n = em.positions.size();
    std::vector<Vec3> pos = em.positions;
    pos.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        pos.push_back(em.positions[i] - vn[i] * thickness);
    }

    std::vector<std::vector<size_t>> out_faces;
    out_faces.reserve(em.faces.size() * 2 + n);

    // Count directed edges to find open shell boundaries
    std::unordered_map<uint64_t, int> dir_cnt;
    for (const auto& f : em.faces) {
        out_faces.push_back(f);
        std::vector<size_t> rev;
        rev.reserve(f.size());
        for (auto it = f.rbegin(); it != f.rend(); ++it) rev.push_back(*it + n);
        out_faces.push_back(std::move(rev));
        for (size_t i = 0; i < f.size(); ++i) {
            dir_cnt[dir_edge_key(f[i], f[(i + 1) % f.size()])]++;
        }
    }
    // Stitch open boundary edges into manifold side walls
    for (const auto& f : em.faces) {
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            if (!dir_cnt.count(dir_edge_key(b, a))) {
                out_faces.push_back({a, b, b + n, a + n});
            }
        }
    }
    return {true, build_mesh_compact(pos, out_faces), "Thicken shell (offset=" + std::to_string(thickness) + ")"};
}

ModelingResult op_bevel_edges(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float width, uint32_t segments, float profile) {
    ExtractedMesh em = extract_mesh(mesh);
    auto ek = selected_edge_keys(mesh, em, sel);
    if (ek.empty()) {
        // Default: bevel all edges when none explicitly selected
        for (const auto& f : em.faces) {
            for (size_t i = 0; i < f.size(); ++i) ek.insert(edge_key(f[i], f[(i + 1) % f.size()]));
        }
    }
    float w = std::clamp(width, 0.005f, 0.45f);
    uint32_t segs = std::clamp(segments, 1u, 6u);
    float prof = std::clamp(profile, 0.0f, 1.0f);

    // Track per-(face, vertex) inset corners so every face shrinks cleanly away from beveled edges
    std::vector<Vec3> pos;
    std::vector<std::vector<size_t>> out_faces;
    std::map<std::pair<size_t, size_t>, size_t> corner_vid; // (face_idx, orig_v) -> new_v
    std::unordered_set<size_t> touched_verts;
    for (uint64_t k : ek) {
        touched_verts.insert(static_cast<size_t>(k >> 32));
        touched_verts.insert(static_cast<size_t>(k & 0xffffffffu));
    }

    // Build edge -> incident faces map
    std::unordered_map<uint64_t, std::vector<size_t>> e_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        for (size_t i = 0; i < f.size(); ++i) {
            e_faces[edge_key(f[i], f[(i + 1) % f.size()])].push_back(fi);
        }
    }

    // Untouched vertices reuse their original slot
    std::unordered_map<size_t, size_t> untouched_map;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        Vec3 fc = poly_centroid(em.positions, f);
        std::vector<size_t> nf;
        nf.reserve(f.size());
        for (size_t i = 0; i < f.size(); ++i) {
            size_t v = f[i];
            size_t vp = f[(i + f.size() - 1) % f.size()];
            size_t vn = f[(i + 1) % f.size()];
            bool e_prev = ek.count(edge_key(vp, v)) > 0;
            bool e_next = ek.count(edge_key(v, vn)) > 0;
            if (!touched_verts.count(v)) {
                if (!untouched_map.count(v)) {
                    untouched_map[v] = pos.size();
                    pos.push_back(em.positions[v]);
                }
                nf.push_back(untouched_map[v]);
                continue;
            }
            Vec3 p = em.positions[v];
            Vec3 shift = Vec3::zero();
            if (e_prev && e_next) {
                Vec3 d1 = (em.positions[vp] - p);
                Vec3 d2 = (em.positions[vn] - p);
                float t1 = std::min(w, d1.length() * 0.42f);
                float t2 = std::min(w, d2.length() * 0.42f);
                shift = d1.normalized() * t1 + d2.normalized() * t2;
            } else if (e_prev) {
                Vec3 d2 = (em.positions[vn] - p);
                shift = d2.normalized() * std::min(w, d2.length() * 0.42f);
            } else if (e_next) {
                Vec3 d1 = (em.positions[vp] - p);
                shift = d1.normalized() * std::min(w, d1.length() * 0.42f);
            } else {
                Vec3 dc = (fc - p);
                shift = dc.normalized() * std::min(w * 0.5f, dc.length() * 0.35f);
            }
            size_t nid = pos.size();
            pos.push_back(p + shift);
            corner_vid[{fi, v}] = nid;
            nf.push_back(nid);
        }
        out_faces.push_back(std::move(nf));
    }

    // Track intermediate arc vertices per original touched vertex for watertight corner caps!
    std::unordered_map<size_t, std::vector<size_t>> v_extra_cap_verts;

    // Stitch beveled edge strips (with profile: 0.0=concave, 0.5=round, 1.0=sharp/flat chamfer)
    for (uint64_t k : ek) {
        auto it = e_faces.find(k);
        if (it == e_faces.end() || it->second.size() != 2) continue;
        size_t f0 = it->second[0];
        size_t f1 = it->second[1];
        size_t a = static_cast<size_t>(k >> 32);
        size_t b = static_cast<size_t>(k & 0xffffffffu);
        const auto& poly0 = em.faces[f0];
        bool f0_ab = false;
        for (size_t i = 0; i < poly0.size(); ++i) {
            if (poly0[i] == a && poly0[(i + 1) % poly0.size()] == b) { f0_ab = true; break; }
        }
        if (!f0_ab) std::swap(a, b);
        if (!corner_vid.count({f0, a}) || !corner_vid.count({f0, b}) ||
            !corner_vid.count({f1, a}) || !corner_vid.count({f1, b})) continue;

        size_t a0 = corner_vid[{f0, a}];
        size_t b0 = corner_vid[{f0, b}];
        size_t a1 = corner_vid[{f1, a}];
        size_t b1 = corner_vid[{f1, b}];

        if (segs == 1) {
            out_faces.push_back({b0, a0, a1, b1});
        } else {
            Vec3 pa = em.positions[a];
            Vec3 pb = em.positions[b];
            Vec3 pa0 = pos[a0], pa1 = pos[a1];
            Vec3 pb0 = pos[b0], pb1 = pos[b1];
            Vec3 mid_a = (pa0 + pa1) * 0.5f;
            Vec3 mid_b = (pb0 + pb1) * 0.5f;
            // Profile maps 0.0 -> concave inward, 0.5 -> convex Bezier at sharp edge, 1.0 -> flat chord
            Vec3 ctrl_a, ctrl_b;
            if (prof <= 0.5f) {
                float s = prof * 2.0f; // 0 -> concave, 1 -> round
                ctrl_a = (mid_a * 2.0f - pa) * (1.0f - s) + pa * s;
                ctrl_b = (mid_b * 2.0f - pb) * (1.0f - s) + pb * s;
            } else {
                float s = (prof - 0.5f) * 2.0f; // 0 -> round, 1 -> flat
                ctrl_a = pa * (1.0f - s) + mid_a * s;
                ctrl_b = pb * (1.0f - s) + mid_b * s;
            }

            std::vector<size_t> strip_a = {a0};
            std::vector<size_t> strip_b = {b0};
            for (uint32_t s = 1; s < segs; ++s) {
                float t = static_cast<float>(s) / static_cast<float>(segs);
                float u = 1.0f - t;
                Vec3 qa = pa0 * (u * u) + ctrl_a * (2.0f * u * t) + pa1 * (t * t);
                Vec3 qb = pb0 * (u * u) + ctrl_b * (2.0f * u * t) + pb1 * (t * t);
                size_t id_a = pos.size();
                pos.push_back(qa);
                size_t id_b = pos.size();
                pos.push_back(qb);
                strip_a.push_back(id_a);
                strip_b.push_back(id_b);
                v_extra_cap_verts[a].push_back(id_a);
                v_extra_cap_verts[b].push_back(id_b);
            }
            strip_a.push_back(a1);
            strip_b.push_back(b1);
            for (uint32_t s = 0; s < segs; ++s) {
                out_faces.push_back({strip_b[s], strip_a[s], strip_a[s + 1], strip_b[s + 1]});
            }
        }
    }

    // Add watertight corner vertex caps stitching ALL corner + intermediate arc vertices!
    std::unordered_map<size_t, std::vector<size_t>> v_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        for (size_t v : em.faces[fi]) v_faces[v].push_back(fi);
    }
    auto vn_orig = compute_vertex_normals(em.positions, em.faces);
    for (size_t v : touched_verts) {
        std::vector<size_t> ring;
        std::unordered_set<size_t> seen;
        for (size_t fi : v_faces[v]) {
            auto cit = corner_vid.find({fi, v});
            if (cit != corner_vid.end() && seen.insert(cit->second).second) {
                ring.push_back(cit->second);
            }
        }
        auto eit = v_extra_cap_verts.find(v);
        if (eit != v_extra_cap_verts.end()) {
            for (size_t eid : eit->second) {
                if (seen.insert(eid).second) ring.push_back(eid);
            }
        }
        if (ring.size() < 3) continue;
        Vec3 n = vn_orig[v];
        Vec3 ref = (std::abs(n.y) < 0.9f) ? Vec3::unit_y() : Vec3::unit_x();
        Vec3 tx = ref.cross(n).normalized();
        Vec3 ty = n.cross(tx).normalized();
        Vec3 c = Vec3::zero();
        for (size_t id : ring) c += pos[id];
        c = c / static_cast<float>(ring.size());
        std::sort(ring.begin(), ring.end(), [&](size_t i1, size_t i2) {
            Vec3 d1 = pos[i1] - c;
            Vec3 d2 = pos[i2] - c;
            return std::atan2(d1.dot(ty), d1.dot(tx)) < std::atan2(d2.dot(ty), d2.dot(tx));
        });
        out_faces.push_back(std::move(ring));
    }

    return {true, build_mesh_compact(pos, out_faces),
            "Edge Bevel (" + std::to_string(ek.size()) + " edges, segs=" + std::to_string(segs) + ")"};
}

ModelingResult op_bevel_vertices(const HalfEdgeMesh& mesh, const MeshSelection& sel, float width) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    if (sv.empty()) return {false, mesh, "No vertices to bevel"};
    float w = std::clamp(width, 0.01f, 0.45f);

    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces;
    std::map<std::pair<size_t, size_t>, size_t> edge_split_v; // (v, neighbor) -> new_v
    auto get_split = [&](size_t v, size_t nb) {
        auto it = edge_split_v.find({v, nb});
        if (it != edge_split_v.end()) return it->second;
        Vec3 d = em.positions[nb] - em.positions[v];
        float t = std::min(w, d.length() * 0.42f);
        size_t nid = pos.size();
        pos.push_back(em.positions[v] + d.normalized() * t);
        edge_split_v[{v, nb}] = nid;
        return nid;
    };

    std::unordered_map<size_t, std::unordered_set<size_t>> cap_verts;
    for (const auto& f : em.faces) {
        std::vector<size_t> nf;
        for (size_t i = 0; i < f.size(); ++i) {
            size_t v = f[i];
            if (!sv.count(v)) {
                nf.push_back(v);
                continue;
            }
            size_t vp = f[(i + f.size() - 1) % f.size()];
            size_t vn = f[(i + 1) % f.size()];
            size_t s1 = get_split(v, vp);
            size_t s2 = get_split(v, vn);
            nf.push_back(s1);
            nf.push_back(s2);
            cap_verts[v].insert(s1);
            cap_verts[v].insert(s2);
        }
        out_faces.push_back(std::move(nf));
    }

    auto vn_orig = compute_vertex_normals(em.positions, em.faces);
    for (const auto& [v, cset] : cap_verts) {
        std::vector<size_t> ring(cset.begin(), cset.end());
        if (ring.size() < 3) continue;
        Vec3 n = vn_orig[v];
        Vec3 ref = (std::abs(n.y) < 0.9f) ? Vec3::unit_y() : Vec3::unit_x();
        Vec3 tx = ref.cross(n).normalized();
        Vec3 ty = n.cross(tx).normalized();
        Vec3 c = Vec3::zero();
        for (size_t id : ring) c += pos[id];
        c = c / static_cast<float>(ring.size());
        std::sort(ring.begin(), ring.end(), [&](size_t i1, size_t i2) {
            Vec3 d1 = pos[i1] - c;
            Vec3 d2 = pos[i2] - c;
            return std::atan2(d1.dot(ty), d1.dot(tx)) < std::atan2(d2.dot(ty), d2.dot(tx));
        });
        out_faces.push_back(std::move(ring));
    }
    return {true, build_mesh_compact(pos, out_faces),
            "Vertex Bevel (" + std::to_string(sv.size()) + " verts)"};
}

// =========================================================================
// Slice & Cut Suite (Iter 15)
// =========================================================================

ModelingResult op_loop_slice(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, uint32_t count, float pinch, float slide_offset) {
    uint32_t cuts = std::clamp(count, 1u, 12u);
    float slide = std::clamp(slide_offset, -0.46f, 0.46f);
    ExtractedMesh em = extract_mesh(mesh);

    MeshSelection ring_sel = sel;
    if (ring_sel.edges.empty()) {
        if (!mesh.edges.empty()) ring_sel.edges.insert(mesh.edges.keys()[0]);
    }
    select_edge_ring(mesh, ring_sel);
    auto ring_edges = selected_edge_keys(mesh, em, ring_sel);
    if (ring_edges.empty()) return {false, mesh, "No quad edge ring found for Loop Slice"};

    // BFS across quads sharing ring edges to assign a consistent canonical direction (u -> v)
    std::unordered_map<uint64_t, std::pair<size_t, size_t>> edge_dir;
    std::unordered_map<uint64_t, std::vector<size_t>> e_quads;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        if (f.size() != 4) continue;
        for (size_t i = 0; i < 4; ++i) {
            uint64_t k = edge_key(f[i], f[(i + 1) % 4]);
            if (ring_edges.count(k)) e_quads[k].push_back(fi);
        }
    }
    if (!ring_edges.empty()) {
        uint64_t seed = *ring_edges.begin();
        size_t sa = static_cast<size_t>(seed >> 32);
        size_t sb = static_cast<size_t>(seed & 0xffffffffu);
        edge_dir[seed] = {sa, sb};
        std::queue<uint64_t> q;
        q.push(seed);
        while (!q.empty()) {
            uint64_t cur = q.front(); q.pop();
            auto [ca, cb] = edge_dir[cur];
            for (size_t fi : e_quads[cur]) {
                const auto& f = em.faces[fi];
                for (int pair_i = 0; pair_i < 2; ++pair_i) {
                    size_t i0 = (pair_i == 0) ? 0 : 1;
                    size_t i1 = (pair_i == 0) ? 1 : 2;
                    size_t i2 = (pair_i == 0) ? 2 : 3;
                    size_t i3 = (pair_i == 0) ? 3 : 0;
                    uint64_t kA = edge_key(f[i0], f[i1]);
                    uint64_t kB = edge_key(f[i3], f[i2]);
                    if (kA == cur && ring_edges.count(kB) && !edge_dir.count(kB)) {
                        bool same = (f[i0] == ca && f[i1] == cb);
                        edge_dir[kB] = same ? std::pair<size_t, size_t>{f[i3], f[i2]}
                                            : std::pair<size_t, size_t>{f[i2], f[i3]};
                        q.push(kB);
                    } else if (kB == cur && ring_edges.count(kA) && !edge_dir.count(kA)) {
                        bool same = (f[i3] == ca && f[i2] == cb);
                        edge_dir[kA] = same ? std::pair<size_t, size_t>{f[i0], f[i1]}
                                            : std::pair<size_t, size_t>{f[i1], f[i0]};
                        q.push(kA);
                    }
                }
            }
        }
    }

    std::vector<Vec3> pos = em.positions;
    std::unordered_map<uint64_t, std::vector<size_t>> cuts_on_edge;
    auto get_edge_cuts = [&](size_t a, size_t b) -> std::vector<size_t> {
        uint64_t k = edge_key(a, b);
        size_t lo = std::min(a, b), hi = std::max(a, b);
        auto dit = edge_dir.find(k);
        if (dit != edge_dir.end()) {
            lo = dit->second.first;
            hi = dit->second.second;
        }
        bool reversed = (a != lo || b != hi);
        auto it = cuts_on_edge.find(k);
        if (it == cuts_on_edge.end()) {
            std::vector<size_t> ids;
            ids.reserve(cuts);
            for (uint32_t i = 1; i <= cuts; ++i) {
                float t = static_cast<float>(i) / static_cast<float>(cuts + 1);
                if (cuts >= 2 && std::abs(pinch) > 1.0e-4f) {
                    t = 0.5f + (t - 0.5f) * std::clamp(1.0f - pinch * 0.8f, 0.1f, 1.8f);
                }
                t = std::clamp(t + slide, 0.02f, 0.98f);
                ids.push_back(pos.size());
                pos.push_back(em.positions[lo] * (1.0f - t) + em.positions[hi] * t);
            }
            it = cuts_on_edge.emplace(k, std::move(ids)).first;
        }
        std::vector<size_t> res = it->second;
        if (reversed) std::reverse(res.begin(), res.end());
        return res;
    };

    std::vector<std::vector<size_t>> out_faces;
    for (const auto& f : em.faces) {
        if (f.size() == 4) {
            bool e0 = ring_edges.count(edge_key(f[0], f[1])) > 0;
            bool e2 = ring_edges.count(edge_key(f[2], f[3])) > 0;
            bool e1 = ring_edges.count(edge_key(f[1], f[2])) > 0;
            bool e3 = ring_edges.count(edge_key(f[3], f[0])) > 0;
            if (e0 && e2) {
                auto c01 = get_edge_cuts(f[0], f[1]);
                auto c32 = get_edge_cuts(f[3], f[2]);
                std::vector<size_t> top = {f[0]};
                top.insert(top.end(), c01.begin(), c01.end());
                top.push_back(f[1]);
                std::vector<size_t> bot = {f[3]};
                bot.insert(bot.end(), c32.begin(), c32.end());
                bot.push_back(f[2]);
                for (size_t i = 0; i + 1 < top.size(); ++i) {
                    out_faces.push_back({top[i], top[i + 1], bot[i + 1], bot[i]});
                }
                continue;
            }
            if (e1 && e3) {
                auto c12 = get_edge_cuts(f[1], f[2]);
                auto c03 = get_edge_cuts(f[0], f[3]);
                std::vector<size_t> right = {f[1]};
                right.insert(right.end(), c12.begin(), c12.end());
                right.push_back(f[2]);
                std::vector<size_t> left = {f[0]};
                left.insert(left.end(), c03.begin(), c03.end());
                left.push_back(f[3]);
                for (size_t i = 0; i + 1 < left.size(); ++i) {
                    out_faces.push_back({left[i], right[i], right[i + 1], left[i + 1]});
                }
                continue;
            }
        }
        std::vector<size_t> nf;
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            nf.push_back(a);
            if (ring_edges.count(edge_key(a, b))) {
                auto cs = get_edge_cuts(a, b);
                nf.insert(nf.end(), cs.begin(), cs.end());
            }
        }
        out_faces.push_back(std::move(nf));
    }

    return {true, build_mesh_compact(pos, out_faces, &em.creases),
            "Loop Slice (" + std::to_string(cuts) + " cuts)"};
}

ModelingResult op_planar_slice(const HalfEdgeMesh& mesh, const Plane& plane, int clear_side, bool fill_cap) {
    ExtractedMesh em = extract_mesh(mesh);
    Vec3 n = plane.normal.normalized();
    if (n.length_squared() < 0.5f) n = Vec3::unit_y();

    std::vector<Vec3> pos = em.positions;
    std::vector<float> dist(pos.size(), 0.0f);
    for (size_t i = 0; i < pos.size(); ++i) {
        dist[i] = (pos[i] - plane.origin).dot(n);
    }

    std::unordered_map<uint64_t, size_t> edge_hit;
    std::unordered_set<size_t> cap_vert_set;
    auto intersect_edge = [&](size_t a, size_t b) -> size_t {
        uint64_t k = edge_key(a, b);
        auto it = edge_hit.find(k);
        if (it != edge_hit.end()) return it->second;
        float da = dist[a], db = dist[b];
        float t = std::clamp(da / (da - db), 0.0f, 1.0f);
        size_t nid = pos.size();
        pos.push_back(pos[a] * (1.0f - t) + pos[b] * t);
        edge_hit[k] = nid;
        cap_vert_set.insert(nid);
        return nid;
    };

    std::vector<std::vector<size_t>> out_faces;
    size_t split_count = 0;
    constexpr float kEps = 1.0e-5f;

    for (const auto& f : em.faces) {
        bool has_pos = false, has_neg = false;
        for (size_t v : f) {
            if (dist[v] > kEps) has_pos = true;
            if (dist[v] < -kEps) has_neg = true;
        }
        if (!has_pos || !has_neg) {
            if (clear_side == 1 && !has_neg) continue; // clear positive side
            if (clear_side == 2 && !has_pos) continue; // clear negative side
            out_faces.push_back(f);
            continue;
        }
        std::vector<size_t> pos_poly, neg_poly;
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            float da = dist[a], db = dist[b];
            if (da >= -kEps) pos_poly.push_back(a);
            if (da <= kEps) neg_poly.push_back(a);
            if (std::abs(da) <= kEps) cap_vert_set.insert(a);
            if ((da > kEps && db < -kEps) || (da < -kEps && db > kEps)) {
                size_t mid = intersect_edge(a, b);
                pos_poly.push_back(mid);
                neg_poly.push_back(mid);
            }
        }
        if (clear_side != 1 && pos_poly.size() >= 3) out_faces.push_back(std::move(pos_poly));
        if (clear_side != 2 && neg_poly.size() >= 3) out_faces.push_back(std::move(neg_poly));
        ++split_count;
    }

    if (split_count == 0 && clear_side == 0) {
        return {false, mesh, "Planar Slice did not intersect geometry"};
    }
    if (fill_cap && clear_side != 0 && cap_vert_set.size() >= 3) {
        std::vector<size_t> cap(cap_vert_set.begin(), cap_vert_set.end());
        Vec3 cap_n = (clear_side == 1) ? n : -n;
        Vec3 ref = (std::abs(cap_n.y) < 0.9f) ? Vec3::unit_y() : Vec3::unit_x();
        Vec3 tx = ref.cross(cap_n).normalized();
        Vec3 ty = cap_n.cross(tx).normalized();
        Vec3 c = Vec3::zero();
        for (size_t id : cap) c += pos[id];
        c = c / static_cast<float>(cap.size());
        std::sort(cap.begin(), cap.end(), [&](size_t i1, size_t i2) {
            Vec3 d1 = pos[i1] - c, d2 = pos[i2] - c;
            return std::atan2(d1.dot(ty), d1.dot(tx)) < std::atan2(d2.dot(ty), d2.dot(tx));
        });
        out_faces.push_back(std::move(cap));
    }
    if (out_faces.empty()) return {false, mesh, "Bisect cleared entire mesh"};
    return {true, build_mesh_compact(pos, out_faces, &em.creases),
            "Planar Slice (" + std::to_string(split_count) + " polygons split)"};
}

ModelingResult op_axis_slice(const HalfEdgeMesh& mesh, uint32_t nx, uint32_t ny, uint32_t nz) {
    Aabb b = mesh.bounds();
    if (b.is_empty()) return {false, mesh, "Empty mesh"};
    HalfEdgeMesh cur = mesh;
    bool any = false;
    Vec3 sz = b.size();

    auto slice_axis = [&](uint32_t cnt, int axis, const Vec3& normal) {
        uint32_t c = std::min(cnt, 12u);
        for (uint32_t i = 1; i <= c; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(c + 1);
            Vec3 origin = b.center();
            origin[axis] = b.min[axis] + sz[axis] * t;
            auto pl = Plane::from_origin_normal(origin, normal);
            if (!pl) continue;
            auto r = op_planar_slice(cur, *pl);
            if (r.modified) {
                cur = std::move(r.mesh);
                any = true;
            }
        }
    };
    slice_axis(nx, 0, Vec3::unit_x());
    slice_axis(ny, 1, Vec3::unit_y());
    slice_axis(nz, 2, Vec3::unit_z());
    return {any, std::move(cur), "Axis Slice (" + std::to_string(nx) + "x" + std::to_string(ny) + "x" + std::to_string(nz) + ")"};
}

ModelingResult op_edge_slice(const HalfEdgeMesh& mesh, const MeshSelection& sel) {
    ExtractedMesh em = extract_mesh(mesh);
    auto ek = selected_edge_keys(mesh, em, sel);
    if (ek.empty()) return {false, mesh, "Select 2+ edges to bisect with Edge Slice"};

    std::vector<Vec3> pos = em.positions;
    std::unordered_map<uint64_t, size_t> mid_map;
    auto get_mid = [&](size_t a, size_t b) {
        uint64_t k = edge_key(a, b);
        auto it = mid_map.find(k);
        if (it != mid_map.end()) return it->second;
        size_t id = pos.size();
        pos.push_back((em.positions[a] + em.positions[b]) * 0.5f);
        mid_map[k] = id;
        return id;
    };

    std::vector<std::vector<size_t>> out_faces;
    for (const auto& f : em.faces) {
        std::vector<size_t> expanded;
        std::vector<size_t> cut_positions;
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            expanded.push_back(a);
            if (ek.count(edge_key(a, b))) {
                cut_positions.push_back(expanded.size());
                expanded.push_back(get_mid(a, b));
            }
        }
        if (cut_positions.size() == 2) {
            size_t i0 = cut_positions[0], i1 = cut_positions[1];
            std::vector<size_t> p1, p2;
            for (size_t i = i0; i <= i1; ++i) p1.push_back(expanded[i]);
            for (size_t i = i1; i < expanded.size(); ++i) p2.push_back(expanded[i]);
            for (size_t i = 0; i <= i0; ++i) p2.push_back(expanded[i]);
            out_faces.push_back(std::move(p1));
            out_faces.push_back(std::move(p2));
        } else {
            out_faces.push_back(std::move(expanded));
        }
    }
    return {true, build_mesh_compact(pos, out_faces, &em.creases), "Edge Slice"};
}

// =========================================================================
// Topology Flow Tools (Iter 16)
// =========================================================================

ModelingResult op_edge_slide(const HalfEdgeMesh& mesh, const MeshSelection& sel, float factor) {
    ExtractedMesh em = extract_mesh(mesh);
    auto ek = selected_edge_keys(mesh, em, sel);
    if (ek.empty()) return {false, mesh, "Select edges for Edge Slide"};
    float f = std::clamp(factor, -0.95f, 0.95f);

    std::unordered_set<size_t> sel_v;
    for (uint64_t k : ek) {
        sel_v.insert(static_cast<size_t>(k >> 32));
        sel_v.insert(static_cast<size_t>(k & 0xffffffffu));
    }

    // Assign each vertex a consistent slide direction using face-consistent side classification
    std::unordered_map<size_t, std::vector<size_t>> pos_nbs, neg_nbs;
    // Reference loop tangent per selected edge computed from first face containing it
    std::unordered_map<size_t, Vec3> ref_dir;
    for (const auto& face : em.faces) {
        Vec3 fn = poly_normal(em.positions, face);
        // Find if this face contains a selected edge
        int sel_ei = -1;
        for (size_t i = 0; i < face.size(); ++i) {
            if (ek.count(edge_key(face[i], face[(i + 1) % face.size()]))) {
                sel_ei = static_cast<int>(i);
                break;
            }
        }
        if (sel_ei < 0) continue;
        size_t a = face[static_cast<size_t>(sel_ei)];
        size_t b = face[(static_cast<size_t>(sel_ei) + 1) % face.size()];
        Vec3 fc = poly_centroid(em.positions, face);
        Vec3 emid = (em.positions[a] + em.positions[b]) * 0.5f;
        Vec3 side_vec = (fc - emid).normalized();
        if (side_vec.length_squared() < 0.1f) side_vec = fn.cross(em.positions[b] - em.positions[a]).normalized();

        for (size_t i = 0; i < face.size(); ++i) {
            size_t u = face[i], v = face[(i + 1) % face.size()];
            if (ek.count(edge_key(u, v))) continue;
            size_t sv = 0, nb = 0;
            if (sel_v.count(u) && !sel_v.count(v)) { sv = u; nb = v; }
            else if (sel_v.count(v) && !sel_v.count(u)) { sv = v; nb = u; }
            else continue;
            Vec3 d = (em.positions[nb] - em.positions[sv]).normalized();
            if (!ref_dir.count(sv)) {
                ref_dir[sv] = side_vec;
                pos_nbs[sv].push_back(nb);
            } else {
                if (d.dot(ref_dir[sv]) >= 0.0f) pos_nbs[sv].push_back(nb);
                else neg_nbs[sv].push_back(nb);
            }
        }
    }

    // Harmonize ref_dir globally across connected selected vertices so the loop never zigzags
    std::unordered_map<size_t, int> flip_sign;
    std::unordered_map<size_t, std::vector<size_t>> sel_adj;
    for (uint64_t k : ek) {
        size_t a = static_cast<size_t>(k >> 32), b = static_cast<size_t>(k & 0xffffffffu);
        sel_adj[a].push_back(b);
        sel_adj[b].push_back(a);
    }
    for (size_t seed : sel_v) {
        if (flip_sign.count(seed) || !ref_dir.count(seed)) continue;
        flip_sign[seed] = 1;
        std::queue<size_t> q;
        q.push(seed);
        while (!q.empty()) {
            size_t u = q.front(); q.pop();
            Vec3 du = ref_dir[u] * static_cast<float>(flip_sign[u]);
            for (size_t v : sel_adj[u]) {
                if (flip_sign.count(v) || !ref_dir.count(v)) continue;
                flip_sign[v] = (ref_dir[v].dot(du) >= 0.0f) ? 1 : -1;
                q.push(v);
            }
        }
    }

    std::vector<Vec3> pos = em.positions;
    for (size_t v : sel_v) {
        int sgn = flip_sign.count(v) ? flip_sign[v] : 1;
        bool use_pos = (f * sgn >= 0.0f);
        auto& list = use_pos ? pos_nbs[v] : neg_nbs[v];
        if (list.empty()) list = use_pos ? neg_nbs[v] : pos_nbs[v];
        if (list.empty()) continue;
        Vec3 target = Vec3::zero();
        for (size_t nb : list) target += em.positions[nb];
        target = target / static_cast<float>(list.size());
        pos[v] = em.positions[v] + (target - em.positions[v]) * std::abs(f);
    }
    return {true, build_mesh_compact(pos, em.faces, &em.creases), "Edge Slide"};
}

ModelingResult op_spin_quads(const HalfEdgeMesh& mesh, const MeshSelection& sel) {
    ExtractedMesh em = extract_mesh(mesh);
    auto ek = selected_edge_keys(mesh, em, sel);
    if (ek.empty()) return {false, mesh, "Select interior quad edges for Spin Quads"};

    std::unordered_map<uint64_t, std::vector<size_t>> e_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        for (size_t i = 0; i < f.size(); ++i) {
            e_faces[edge_key(f[i], f[(i + 1) % f.size()])].push_back(fi);
        }
    }

    auto out_faces = em.faces;
    std::unordered_set<size_t> used_faces;
    size_t spun = 0;
    for (uint64_t k : ek) {
        auto it = e_faces.find(k);
        if (it == e_faces.end() || it->second.size() != 2) continue;
        size_t f0 = it->second[0], f1 = it->second[1];
        if (used_faces.count(f0) || used_faces.count(f1)) continue;
        if (out_faces[f0].size() != 4 || out_faces[f1].size() != 4) continue;
        size_t a = static_cast<size_t>(k >> 32);
        size_t b = static_cast<size_t>(k & 0xffffffffu);

        // Rotate both quads so shared edge is at index 0->1 (f0) and 0->1 reversed (f1)
        auto rot_to = [](std::vector<size_t> q, size_t u, size_t v) -> std::optional<std::vector<size_t>> {
            for (size_t i = 0; i < 4; ++i) {
                if (q[i] == u && q[(i + 1) % 4] == v) {
                    std::rotate(q.begin(), q.begin() + static_cast<ptrdiff_t>(i), q.end());
                    return q;
                }
            }
            return std::nullopt;
        };
        auto q0 = rot_to(out_faces[f0], a, b);
        auto q1 = rot_to(out_faces[f1], b, a);
        if (!q0 || !q1) {
            q0 = rot_to(out_faces[f0], b, a);
            q1 = rot_to(out_faces[f1], a, b);
        }
        if (!q0 || !q1) continue;
        // 6-vertex perimeter around the merged hexagon: q0[0], q1[2], q1[3], q0[1], q0[2], q0[3]
        size_t p[6] = {(*q0)[0], (*q1)[2], (*q1)[3], (*q0)[1], (*q0)[2], (*q0)[3]};
        // Spin shared diagonal by 1 vertex step: connect p[1] <-> p[4]
        out_faces[f0] = {p[1], p[2], p[3], p[4]};
        out_faces[f1] = {p[4], p[5], p[0], p[1]};
        used_faces.insert(f0);
        used_faces.insert(f1);
        ++spun;
    }
    if (spun == 0) return {false, mesh, "No adjacent quad pairs found on selected edges"};
    return {true, build_mesh_compact(em.positions, out_faces, &em.creases),
            "Spin Quads (" + std::to_string(spun) + " pairs)"};
}

ModelingResult op_bridge_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, uint32_t segments, float twist_deg) {
    ExtractedMesh em = extract_mesh(mesh);
    if (sel.faces.size() < 2) return {false, mesh, "Select 2 polygons to Bridge"};
    std::vector<size_t> fis;
    for (FaceId fid : sel.faces) {
        auto it = em.f_to_idx.find(fid);
        if (it != em.f_to_idx.end()) fis.push_back(it->second);
    }
    if (fis.size() < 2) return {false, mesh, "Select 2 polygons to Bridge"};
    size_t f0_idx = fis[0], f1_idx = fis[1];
    const auto& f0 = em.faces[f0_idx];
    const auto& f1_orig = em.faces[f1_idx];
    if (f0.size() != f1_orig.size()) {
        return {false, mesh, "Bridge requires 2 polygons with matching vertex count"};
    }

    size_t n = f0.size();
    uint32_t segs = std::clamp(segments, 1u, 16u);

    // Reverse f1 so its loop winds opposite f0, then pick rotation minimizing total bridge edge length
    std::vector<size_t> f1(f1_orig.rbegin(), f1_orig.rend());
    size_t best_shift = 0;
    float best_cost = 1.0e30f;
    for (size_t sh = 0; sh < n; ++sh) {
        float cost = 0.0f;
        for (size_t i = 0; i < n; ++i) {
            cost += em.positions[f0[i]].distance_squared(em.positions[f1[(i + sh) % n]]);
        }
        if (cost < best_cost) { best_cost = cost; best_shift = sh; }
    }
    std::rotate(f1.begin(), f1.begin() + static_cast<ptrdiff_t>(best_shift), f1.end());

    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        if (fi == f0_idx || fi == f1_idx) continue; // Remove bridged end-caps
        out_faces.push_back(em.faces[fi]);
    }

    Vec3 c0 = poly_centroid(em.positions, f0);
    Vec3 c1 = poly_centroid(em.positions, f1);
    Vec3 axis = (c1 - c0).normalized();
    float twist_rad = to_radians(twist_deg);

    std::vector<std::vector<size_t>> rings;
    rings.push_back(f0);
    for (uint32_t s = 1; s < segs; ++s) {
        float t = static_cast<float>(s) / static_cast<float>(segs);
        Vec3 rc = c0 * (1.0f - t) + c1 * t;
        Quat q = Quat::from_axis_angle(axis, twist_rad * t);
        std::vector<size_t> ring;
        ring.reserve(n);
        for (size_t i = 0; i < n; ++i) {
            Vec3 p = em.positions[f0[i]] * (1.0f - t) + em.positions[f1[i]] * t;
            if (std::abs(twist_rad) > 1.0e-4f) p = rc + q.rotate_vec3(p - rc);
            ring.push_back(pos.size());
            pos.push_back(p);
        }
        rings.push_back(std::move(ring));
    }
    rings.push_back(f1);

    for (size_t r = 0; r + 1 < rings.size(); ++r) {
        for (size_t i = 0; i < n; ++i) {
            size_t j = (i + 1) % n;
            out_faces.push_back({rings[r][i], rings[r][j], rings[r + 1][j], rings[r + 1][i]});
        }
    }
    return {true, build_mesh_compact(pos, out_faces, &em.creases),
            "Polygon Bridge (" + std::to_string(segs) + " spans)"};
}

ModelingResult op_bridge_edges(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, uint32_t segments) {
    ExtractedMesh em = extract_mesh(mesh);
    if (sel.edges.size() < 2) return {false, mesh, "Select 2 edges to Bridge"};
    std::vector<std::pair<size_t, size_t>> eps;
    for (EdgeId eid : sel.edges) {
        if (auto vp = mesh.edge_vertices(eid)) {
            eps.emplace_back(em.v_to_idx[vp->first], em.v_to_idx[vp->second]);
        }
    }
    if (eps.size() < 2) return {false, mesh, "Select 2 edges to Bridge"};
    auto [a0, b0] = eps[0];
    auto [a1, b1] = eps[1];
    // Align edge orientation to avoid bow-tie twist
    float d_same = em.positions[a0].distance_squared(em.positions[a1]) +
                   em.positions[b0].distance_squared(em.positions[b1]);
    float d_flip = em.positions[a0].distance_squared(em.positions[b1]) +
                   em.positions[b0].distance_squared(em.positions[a1]);
    if (d_flip < d_same) std::swap(a1, b1);

    uint32_t segs = std::clamp(segments, 1u, 16u);
    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces = em.faces;
    std::vector<std::pair<size_t, size_t>> spans;
    spans.push_back({a0, b0});
    for (uint32_t s = 1; s < segs; ++s) {
        float t = static_cast<float>(s) / static_cast<float>(segs);
        size_t pa = pos.size(); pos.push_back(em.positions[a0] * (1.0f - t) + em.positions[a1] * t);
        size_t pb = pos.size(); pos.push_back(em.positions[b0] * (1.0f - t) + em.positions[b1] * t);
        spans.push_back({pa, pb});
    }
    spans.push_back({a1, b1});
    for (size_t i = 0; i + 1 < spans.size(); ++i) {
        out_faces.push_back({spans[i].first, spans[i].second, spans[i + 1].second, spans[i + 1].first});
    }
    return {true, build_mesh_compact(pos, out_faces, &em.creases), "Edge Bridge"};
}

ModelingResult op_collapse(const HalfEdgeMesh& mesh, const MeshSelection& sel) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    if (sv.size() < 2 || sv.size() >= em.positions.size()) {
        return {false, mesh, "Select component(s) to Collapse"};
    }
    Vec3 center = Vec3::zero();
    for (size_t v : sv) center += em.positions[v];
    center = center / static_cast<float>(sv.size());

    size_t target = *sv.begin();
    std::vector<Vec3> pos = em.positions;
    pos[target] = center;

    std::vector<std::vector<size_t>> out_faces;
    for (const auto& f : em.faces) {
        std::vector<size_t> nf;
        for (size_t v : f) {
            size_t mv = sv.count(v) ? target : v;
            if (nf.empty() || nf.back() != mv) nf.push_back(mv);
        }
        if (nf.size() >= 2 && nf.front() == nf.back()) nf.pop_back();
        if (nf.size() >= 3) out_faces.push_back(std::move(nf));
    }
    return {true, build_mesh_compact(pos, out_faces, &em.creases),
            "Collapsed " + std::to_string(sv.size()) + " vertices"};
}

ModelingResult op_remove_dissolve(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, SelectionMode mode) {
    ExtractedMesh em = extract_mesh(mesh);
    if (mode == SelectionMode::Polygon && !sel.faces.empty()) {
        auto sf = selected_face_indices(em, sel);
        std::vector<std::vector<size_t>> out_faces;
        for (size_t i = 0; i < em.faces.size(); ++i) {
            if (!sf.count(i)) out_faces.push_back(em.faces[i]);
        }
        if (out_faces.empty()) return {false, mesh, "Cannot remove all polygons"};
        return {true, build_mesh_compact(em.positions, out_faces, &em.creases),
                "Removed " + std::to_string(sf.size()) + " polygons"};
    }
    if (mode == SelectionMode::Edge && !sel.edges.empty()) {
        auto ek = selected_edge_keys(mesh, em, sel);
        // Dissolve each selected interior edge by merging its two adjacent faces
        std::vector<std::vector<size_t>> faces = em.faces;
        size_t dissolved = 0;
        for (uint64_t k : ek) {
            size_t a = static_cast<size_t>(k >> 32);
            size_t b = static_cast<size_t>(k & 0xffffffffu);
            std::vector<size_t> adj;
            for (size_t fi = 0; fi < faces.size(); ++fi) {
                const auto& f = faces[fi];
                for (size_t i = 0; i < f.size(); ++i) {
                    if (edge_key(f[i], f[(i + 1) % f.size()]) == k) {
                        adj.push_back(fi);
                        break;
                    }
                }
            }
            if (adj.size() != 2) continue;
            auto f0 = faces[adj[0]];
            auto f1 = faces[adj[1]];
            // Splice f1 into f0 removing shared edge (a, b)
            auto find_dir = [](const std::vector<size_t>& f, size_t u, size_t v) -> int {
                for (size_t i = 0; i < f.size(); ++i) {
                    if (f[i] == u && f[(i + 1) % f.size()] == v) return static_cast<int>(i);
                }
                return -1;
            };
            int i0 = find_dir(f0, a, b);
            int i1 = find_dir(f1, b, a);
            if (i0 < 0 || i1 < 0) {
                i0 = find_dir(f0, b, a);
                i1 = find_dir(f1, a, b);
            }
            if (i0 < 0 || i1 < 0) continue;
            std::vector<size_t> merged;
            for (size_t k0 = 1; k0 < f0.size(); ++k0) merged.push_back(f0[(i0 + k0) % f0.size()]);
            for (size_t k1 = 1; k1 < f1.size(); ++k1) merged.push_back(f1[(i1 + k1) % f1.size()]);
            faces[adj[0]] = std::move(merged);
            faces[adj[1]].clear();
            ++dissolved;
        }
        if (dissolved == 0) return {false, mesh, "No dissolvable interior edges"};
        return {true, build_mesh_compact(em.positions, faces, &em.creases),
                "Dissolved " + std::to_string(dissolved) + " edges"};
    }
    if (mode == SelectionMode::Vertex && !sel.vertices.empty()) {
        auto sv = selected_vert_indices(mesh, em, sel);
        std::vector<std::vector<size_t>> out_faces;
        for (const auto& f : em.faces) {
            bool hit = false;
            for (size_t v : f) if (sv.count(v)) { hit = true; break; }
            if (!hit) out_faces.push_back(f);
        }
        if (out_faces.empty()) return {false, mesh, "Cannot remove all vertices"};
        return {true, build_mesh_compact(em.positions, out_faces, &em.creases), "Removed selected vertices"};
    }
    return {false, mesh, "Nothing selected to remove"};
}

ModelingResult op_split_disconnect(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, SelectionMode mode) {
    ExtractedMesh em = extract_mesh(mesh);
    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces = em.faces;

    if (mode == SelectionMode::Polygon && !sel.faces.empty()) {
        auto sf = selected_face_indices(em, sel);
        std::unordered_map<size_t, size_t> dup;
        for (size_t fi : sf) {
            for (size_t& v : out_faces[fi]) {
                if (!dup.count(v)) {
                    dup[v] = pos.size();
                    pos.push_back(em.positions[v]);
                }
                v = dup[v];
            }
        }
        return {true, build_mesh_compact(pos, out_faces), "Split selected polygons"};
    }
    // Split every face incident to selected vertices/edges into separate corners
    auto sv = selected_vert_indices(mesh, em, sel);
    for (auto& f : out_faces) {
        for (size_t& v : f) {
            if (sv.count(v)) {
                size_t nv = pos.size();
                pos.push_back(em.positions[v]);
                v = nv;
            }
        }
    }
    return {true, build_mesh_compact(pos, out_faces), "Split / Disconnect"};
}

ModelingResult op_flip_normals(const HalfEdgeMesh& mesh, const MeshSelection& sel) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sf = selected_face_indices(em, sel);
    for (size_t fi : sf) {
        std::reverse(em.faces[fi].begin(), em.faces[fi].end());
    }
    return {true, build_mesh_compact(em.positions, em.faces, &em.creases),
            "Flipped " + std::to_string(sf.size()) + " polygon normals"};
}

ModelingResult op_align_normals(const HalfEdgeMesh& mesh) {
    ExtractedMesh em = extract_mesh(mesh);
    if (em.faces.empty()) return {false, mesh, "Empty mesh"};

    // Build edge -> incident faces
    std::unordered_map<uint64_t, std::vector<size_t>> e_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        for (size_t i = 0; i < f.size(); ++i) {
            e_faces[edge_key(f[i], f[(i + 1) % f.size()])].push_back(fi);
        }
    }

    auto has_dir_edge = [](const std::vector<size_t>& f, size_t a, size_t b) {
        for (size_t i = 0; i < f.size(); ++i) {
            if (f[i] == a && f[(i + 1) % f.size()] == b) return true;
        }
        return false;
    };

    std::vector<bool> visited(em.faces.size(), false);
    for (size_t seed = 0; seed < em.faces.size(); ++seed) {
        if (visited[seed]) continue;
        std::vector<size_t> island;
        std::queue<size_t> q;
        visited[seed] = true;
        q.push(seed);
        while (!q.empty()) {
            size_t fi = q.front(); q.pop();
            island.push_back(fi);
            const auto& f = em.faces[fi];
            for (size_t i = 0; i < f.size(); ++i) {
                size_t a = f[i], b = f[(i + 1) % f.size()];
                for (size_t nb : e_faces[edge_key(a, b)]) {
                    if (visited[nb]) continue;
                    // Consistent winding requires neighbor to traverse b -> a
                    if (has_dir_edge(em.faces[nb], a, b)) {
                        std::reverse(em.faces[nb].begin(), em.faces[nb].end());
                    }
                    visited[nb] = true;
                    q.push(nb);
                }
            }
        }
        // Check signed volume of island; flip if negative
        double vol6 = 0.0;
        for (size_t fi : island) {
            const auto& f = em.faces[fi];
            const Vec3& p0 = em.positions[f[0]];
            for (size_t i = 1; i + 1 < f.size(); ++i) {
                const Vec3& p1 = em.positions[f[i]];
                const Vec3& p2 = em.positions[f[i + 1]];
                vol6 += static_cast<double>(p0.dot(p1.cross(p2)));
            }
        }
        if (vol6 < -1.0e-5) {
            for (size_t fi : island) std::reverse(em.faces[fi].begin(), em.faces[fi].end());
        }
    }
    return {true, build_mesh_compact(em.positions, em.faces, &em.creases), "Aligned outward normals"};
}

ModelingResult op_triple(const HalfEdgeMesh& mesh, const MeshSelection& sel) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sf = selected_face_indices(em, sel);
    std::vector<std::vector<size_t>> out_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        if (!sf.count(fi) || f.size() <= 3) {
            out_faces.push_back(f);
            continue;
        }
        for (size_t i = 1; i + 1 < f.size(); ++i) {
            out_faces.push_back({f[0], f[i], f[i + 1]});
        }
    }
    return {true, build_mesh_compact(em.positions, out_faces, &em.creases), "Triangulated polygons"};
}

ModelingResult op_spikey(const HalfEdgeMesh& mesh, const MeshSelection& sel, float spike_strength) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sf = selected_face_indices(em, sel);
    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        if (!sf.count(fi)) {
            out_faces.push_back(f);
            continue;
        }
        Vec3 c = poly_centroid(em.positions, f);
        Vec3 n = poly_normal(em.positions, f);
        size_t cid = pos.size();
        pos.push_back(c + n * spike_strength);
        for (size_t i = 0; i < f.size(); ++i) {
            out_faces.push_back({f[i], f[(i + 1) % f.size()], cid});
        }
    }
    return {true, build_mesh_compact(pos, out_faces, &em.creases), "Spikey poke"};
}

ModelingResult op_make_poly(const HalfEdgeMesh& mesh, const MeshSelection& sel) {
    ExtractedMesh em = extract_mesh(mesh);
    std::vector<size_t> vs;
    for (VertexId vid : sel.vertices) {
        auto it = em.v_to_idx.find(vid);
        if (it != em.v_to_idx.end()) vs.push_back(it->second);
    }
    if (vs.size() < 3) return {false, mesh, "Select at least 3 vertices for Make Poly"};

    Vec3 c = Vec3::zero();
    for (size_t v : vs) c += em.positions[v];
    c = c / static_cast<float>(vs.size());
    Vec3 n = (em.positions[vs[1]] - em.positions[vs[0]]).cross(em.positions[vs[2]] - em.positions[vs[0]]).normalized();
    if (n.length_squared() < 0.5f) n = Vec3::unit_y();
    Vec3 ref = (std::abs(n.y) < 0.9f) ? Vec3::unit_y() : Vec3::unit_x();
    Vec3 tx = ref.cross(n).normalized();
    Vec3 ty = n.cross(tx).normalized();
    std::sort(vs.begin(), vs.end(), [&](size_t a, size_t b) {
        Vec3 da = em.positions[a] - c, db = em.positions[b] - c;
        return std::atan2(da.dot(ty), da.dot(tx)) < std::atan2(db.dot(ty), db.dot(tx));
    });
    em.faces.push_back(std::move(vs));
    return {true, build_mesh_compact(em.positions, em.faces, &em.creases), "Created new polygon"};
}

// =========================================================================
// Vertex Welding & Mesh Cleanup (Iter 17)
// =========================================================================

ModelingResult op_merge_vertices(const HalfEdgeMesh& mesh, float distance) {
    ExtractedMesh em = extract_mesh(mesh);
    float eps = std::max(distance, 1.0e-6f);
    float eps_sq = eps * eps;
    std::vector<size_t> remap(em.positions.size());
    std::vector<Vec3> merged_pos;
    merged_pos.reserve(em.positions.size());

    // Spatial cell hashing for fast O(N) distance weld
    struct CellKey {
        int64_t x, y, z;
        bool operator==(const CellKey& o) const = default;
    };
    struct CellHash {
        size_t operator()(const CellKey& k) const noexcept {
            return static_cast<size_t>(k.x * 73856093ll ^ k.y * 19349663ll ^ k.z * 83492791ll);
        }
    };
    std::unordered_map<CellKey, std::vector<size_t>, CellHash> grid;
    size_t merged_count = 0;

    for (size_t i = 0; i < em.positions.size(); ++i) {
        const Vec3& p = em.positions[i];
        int64_t gx = static_cast<int64_t>(std::floor(p.x / eps));
        int64_t gy = static_cast<int64_t>(std::floor(p.y / eps));
        int64_t gz = static_cast<int64_t>(std::floor(p.z / eps));
        size_t found = SIZE_MAX;
        for (int dx = -1; dx <= 1 && found == SIZE_MAX; ++dx) {
            for (int dy = -1; dy <= 1 && found == SIZE_MAX; ++dy) {
                for (int dz = -1; dz <= 1 && found == SIZE_MAX; ++dz) {
                    auto it = grid.find({gx + dx, gy + dy, gz + dz});
                    if (it == grid.end()) continue;
                    for (size_t cand : it->second) {
                        if (merged_pos[cand].distance_squared(p) <= eps_sq) {
                            found = cand;
                            break;
                        }
                    }
                }
            }
        }
        if (found != SIZE_MAX) {
            remap[i] = found;
            ++merged_count;
        } else {
            size_t nid = merged_pos.size();
            remap[i] = nid;
            merged_pos.push_back(p);
            grid[{gx, gy, gz}].push_back(nid);
        }
    }

    if (merged_count == 0) return {false, mesh, "No vertices within weld tolerance"};
    for (auto& f : em.faces) {
        for (size_t& v : f) v = remap[v];
    }
    return {true, build_mesh_compact(merged_pos, em.faces),
            "Merged " + std::to_string(merged_count) + " vertices"};
}

ModelingResult op_join_vertices(const HalfEdgeMesh& mesh, const MeshSelection& sel, bool average) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    if (sv.size() < 2) return {false, mesh, "Select at least 2 vertices to Join"};

    size_t target = *sv.begin();
    Vec3 dest = em.positions[target];
    if (average) {
        Vec3 sum = Vec3::zero();
        for (size_t v : sv) sum += em.positions[v];
        dest = sum / static_cast<float>(sv.size());
    }
    em.positions[target] = dest;
    for (auto& f : em.faces) {
        for (size_t& v : f) {
            if (sv.count(v)) v = target;
        }
    }
    return {true, build_mesh_compact(em.positions, em.faces, &em.creases),
            average ? "Join Average vertices" : "Join vertices"};
}

ModelingResult op_set_vertex_position(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, int axis, float value) {
    HalfEdgeMesh out = mesh;
    int ax = std::clamp(axis, 0, 2);
    auto verts = sel.affected_vertices(out);
    if (verts.empty()) {
        for (VertexId v : out.vertices.keys()) verts.insert(v);
    }
    for (VertexId vid : verts) {
        if (const Vertex* v = out.vertices.get(vid)) {
            Vec3 p = v->position;
            p[ax] = value;
            out.set_vertex_position(vid, p);
        }
    }
    return {true, std::move(out), "Set Vertex Position"};
}

ModelingResult op_vertex_extrude(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float shift, float width) {
    auto bev = op_bevel_vertices(mesh, sel, width);
    if (!bev.modified) return bev;
    ExtractedMesh em = extract_mesh(bev.mesh);
    // Poke newly added bevel cap(s) outward
    size_t orig_faces = mesh.faces.size();
    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> out_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        if (fi < orig_faces) {
            out_faces.push_back(f);
            continue;
        }
        Vec3 c = poly_centroid(em.positions, f);
        Vec3 n = poly_normal(em.positions, f);
        size_t tip = pos.size();
        pos.push_back(c + n * shift);
        for (size_t i = 0; i < f.size(); ++i) {
            out_faces.push_back({f[i], f[(i + 1) % f.size()], tip});
        }
    }
    return {true, build_mesh_compact(pos, out_faces), "Vertex Extrude"};
}

ModelingResult op_center_selection(const HalfEdgeMesh& mesh, const MeshSelection& sel) {
    HalfEdgeMesh out = mesh;
    auto verts = sel.affected_vertices(out);
    if (verts.empty()) {
        for (VertexId v : out.vertices.keys()) verts.insert(v);
    }
    if (verts.empty()) return {false, mesh, "Empty mesh"};
    Aabb b = Aabb::empty();
    for (VertexId vid : verts) {
        if (const Vertex* v = out.vertices.get(vid)) b.grow_point(v->position);
    }
    Vec3 offset = -b.center();
    for (VertexId vid : verts) {
        if (const Vertex* v = out.vertices.get(vid)) out.set_vertex_position(vid, v->position + offset);
    }
    return {true, std::move(out), "Centered selection to Origin"};
}

ModelingResult op_mesh_cleanup(const HalfEdgeMesh& mesh, float weld_eps) {
    auto m1 = op_merge_vertices(mesh, weld_eps);
    HalfEdgeMesh cur = m1.modified ? std::move(m1.mesh) : mesh;
    auto m2 = op_align_normals(cur);
    HalfEdgeMesh final_mesh = m2.modified ? std::move(m2.mesh) : std::move(cur);
    return {true, std::move(final_mesh), "Mesh Cleanup (welded & unified normals)"};
}

// =========================================================================
// Symmetry Mirror & Radial Sweep (Iter 18)
// =========================================================================

ModelingResult op_mirror_mesh(const HalfEdgeMesh& mesh, int axis, bool merge_seam, float offset) {
    ExtractedMesh em = extract_mesh(mesh);
    int ax = std::clamp(axis, 0, 2);
    size_t n = em.positions.size();
    std::vector<Vec3> pos = em.positions;
    pos.reserve(n * 2);
    for (size_t i = 0; i < n; ++i) {
        Vec3 p = em.positions[i];
        p[ax] = 2.0f * offset - p[ax];
        pos.push_back(p);
    }
    auto on_seam = [&](const std::vector<size_t>& f) {
        for (size_t v : f) {
            if (std::abs(em.positions[v][ax] - offset) > 0.005f) return false;
        }
        return true;
    };
    std::vector<std::vector<size_t>> faces;
    faces.reserve(em.faces.size() * 2);
    for (const auto& f : em.faces) {
        if (merge_seam && on_seam(f)) continue;
        faces.push_back(f);
        std::vector<size_t> mf;
        mf.reserve(f.size());
        for (auto it = f.rbegin(); it != f.rend(); ++it) mf.push_back(*it + n);
        faces.push_back(std::move(mf));
    }
    HalfEdgeMesh out = build_mesh_compact(pos, faces);
    if (merge_seam) {
        auto welded = op_merge_vertices(out, 0.005f);
        if (welded.modified) out = std::move(welded.mesh);
    }
    return {true, std::move(out), "Mirrored mesh"};
}

ModelingResult op_radial_sweep(
    const HalfEdgeMesh& mesh, uint32_t steps, float angle_deg, int axis, float screw_offset) {
    uint32_t st = std::clamp(steps, 3u, 64u);
    int ax = std::clamp(axis, 0, 2);
    Vec3 rot_axis = (ax == 0) ? Vec3::unit_x() : ((ax == 2) ? Vec3::unit_z() : Vec3::unit_y());
    ExtractedMesh em = extract_mesh(mesh);
    if (em.positions.empty()) return {false, mesh, "Empty mesh"};

    float total_rad = to_radians(angle_deg);
    bool closed = (std::abs(std::abs(angle_deg) - 360.0f) < 1.0f) && (std::abs(screw_offset) < 1.0e-5f);

    // Find directed boundary edges for lathe stitching on open profiles
    std::map<std::pair<size_t, size_t>, int> edge_counts;
    for (const auto& f : em.faces) {
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            edge_counts[{std::min(a, b), std::max(a, b)}]++;
        }
    }
    std::vector<std::pair<size_t, size_t>> boundary_edges;
    for (const auto& f : em.faces) {
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            if (edge_counts[{std::min(a, b), std::max(a, b)}] == 1) {
                boundary_edges.emplace_back(a, b);
            }
        }
    }

    std::vector<Vec3> pos;
    std::vector<std::vector<size_t>> faces;
    size_t m = em.positions.size();
    size_t copies = closed ? st : (st + 1);
    pos.reserve(m * copies);
    for (size_t c = 0; c < copies; ++c) {
        float t = static_cast<float>(c) / static_cast<float>(st);
        float ang = total_rad * t;
        Vec3 shift = rot_axis * (screw_offset * t);
        Quat q = Quat::from_axis_angle(rot_axis, ang);
        for (const Vec3& p : em.positions) pos.push_back(q.rotate_vec3(p) + shift);
    }

    if (!boundary_edges.empty()) {
        // Lathe-stitch boundary profile edges across consecutive radial steps
        for (size_t c = 0; c < st; ++c) {
            size_t next_c = closed ? ((c + 1) % st) : (c + 1);
            for (const auto& [a, b] : boundary_edges) {
                faces.push_back({c * m + a, c * m + b, next_c * m + b, next_c * m + a});
            }
        }
        if (!closed) {
            for (const auto& f : em.faces) {
                std::vector<size_t> f0, f1;
                f0.reserve(f.size());
                f1.reserve(f.size());
                for (size_t i = f.size(); i-- > 0;) f0.push_back(f[i]);
                for (size_t v : f) f1.push_back(st * m + v);
                faces.push_back(std::move(f0));
                faces.push_back(std::move(f1));
            }
        }
    } else {
        // Closed solid mesh: duplicate radially with helical pitch
        for (size_t c = 0; c < copies; ++c) {
            for (const auto& f : em.faces) {
                std::vector<size_t> nf;
                nf.reserve(f.size());
                for (size_t v : f) nf.push_back(c * m + v);
                faces.push_back(std::move(nf));
            }
        }
    }
    return {true, build_mesh_compact(pos, faces), "Radial Sweep (" + std::to_string(st) + " steps)"};
}

// =========================================================================
// Deformers & Catmull-Clark Sub-D with Edge Creases (Iter 19)
// =========================================================================

ModelingResult op_deform_push(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe, float distance) {
    ExtractedMesh em = extract_mesh(mesh);
    auto vn = compute_vertex_normals(em.positions, em.faces);
    auto sv = selected_vert_indices(mesh, em, sel);
    size_t n = em.positions.size();
    std::vector<Vec3> next_pos = em.positions;
    ThreadPool::global().parallel_for(n, 2048, [&](size_t begin, size_t end) {
        for (size_t idx = begin; idx < end; ++idx) {
            if (!sv.count(idx)) continue;
            float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(em.positions[idx]);
            next_pos[idx] = em.positions[idx] + vn[idx] * (distance * w);
        }
    });
    HalfEdgeMesh out = mesh;
    for (const auto& [vid, idx] : em.v_to_idx) {
        if (!sv.count(idx)) continue;
        out.set_vertex_position(vid, next_pos[idx]);
    }
    return {true, std::move(out), "Deform Push (" + std::to_string(distance) + "m)"};
}

ModelingResult op_deform_smooth(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe,
    uint32_t iterations, float strength) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    size_t n = em.positions.size();
    std::vector<std::vector<size_t>> nbs(n);
    for (const auto& f : em.faces) {
        for (size_t i = 0; i < f.size(); ++i) {
            size_t a = f[i], b = f[(i + 1) % f.size()];
            nbs[a].push_back(b);
            nbs[b].push_back(a);
        }
    }
    ThreadPool::global().parallel_for(n, 1024, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            auto& list = nbs[i];
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
        }
    });

    // Taubin lambda / mu volume-preserving Laplacian smoothing
    float lam = std::clamp(strength, 0.05f, 0.7f);
    float mu = -lam * 1.04f;
    std::vector<Vec3> cur = em.positions;
    std::vector<Vec3> next = cur;

    auto step = [&](float k) {
        ThreadPool::global().parallel_for(n, 2048, [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                if (!sv.count(i) || nbs[i].empty()) { next[i] = cur[i]; continue; }
                Vec3 avg = Vec3::zero();
                for (size_t nb : nbs[i]) avg += cur[nb];
                avg = avg / static_cast<float>(nbs[i].size());
                float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(em.positions[i]);
                next[i] = cur[i] + (avg - cur[i]) * (k * w);
            }
        });
        cur.swap(next);
    };

    uint32_t iters = std::clamp(iterations, 1u, 32u);
    for (uint32_t it = 0; it < iters; ++it) {
        step(lam);
        step(mu);
    }

    HalfEdgeMesh out = mesh;
    for (const auto& [vid, idx] : em.v_to_idx) {
        out.set_vertex_position(vid, cur[idx]);
    }
    return {true, std::move(out), "Taubin Smooth (" + std::to_string(iters) + " iters)"};
}

ModelingResult op_deform_bend(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe, float angle_deg, int axis) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    Aabb b = mesh.bounds();
    int ax = std::clamp(axis, 0, 2);
    int bend_ax = (ax == 0) ? 1 : 0;
    float span = std::max(b.size()[ax], 0.05f);
    float rad = to_radians(angle_deg);
    if (std::abs(rad) < 1.0e-4f) return {false, mesh, "Zero bend angle"};
    float R = span / rad;

    size_t n = em.positions.size();
    std::vector<Vec3> next_pos = em.positions;
    Vec3 bcenter = b.center();
    ThreadPool::global().parallel_for(n, 2048, [&](size_t begin, size_t end) {
        for (size_t idx = begin; idx < end; ++idx) {
            if (!sv.count(idx)) continue;
            Vec3 p = em.positions[idx];
            float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(p);
            float t = (p[ax] - b.min[ax]) / span;
            float theta = rad * t;
            float r_local = R - (p[bend_ax] - bcenter[bend_ax]);
            Vec3 q = p;
            q[ax] = b.min[ax] + std::sin(theta) * r_local;
            q[bend_ax] = bcenter[bend_ax] + (R - std::cos(theta) * r_local);
            next_pos[idx] = p * (1.0f - w) + q * w;
        }
    });
    HalfEdgeMesh out = mesh;
    for (const auto& [vid, idx] : em.v_to_idx) {
        if (!sv.count(idx)) continue;
        out.set_vertex_position(vid, next_pos[idx]);
    }
    return {true, std::move(out), "Deform Bend (" + std::to_string(angle_deg) + " deg)"};
}

ModelingResult op_deform_twist(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe, float angle_deg, int axis) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    Aabb b = mesh.bounds();
    int ax = std::clamp(axis, 0, 2);
    float span = std::max(b.size()[ax], 0.05f);
    Vec3 rot_axis = (ax == 0) ? Vec3::unit_x() : ((ax == 2) ? Vec3::unit_z() : Vec3::unit_y());
    Vec3 center = b.center();
    float rad = to_radians(angle_deg);

    size_t n = em.positions.size();
    std::vector<Vec3> next_pos = em.positions;
    ThreadPool::global().parallel_for(n, 2048, [&](size_t begin, size_t end) {
        for (size_t idx = begin; idx < end; ++idx) {
            if (!sv.count(idx)) continue;
            Vec3 p = em.positions[idx];
            float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(p);
            float t = ((p[ax] - b.min[ax]) / span) - 0.5f;
            Quat q = Quat::from_axis_angle(rot_axis, rad * t * w);
            Vec3 rel = p - center;
            next_pos[idx] = center + q.rotate_vec3(rel);
        }
    });
    HalfEdgeMesh out = mesh;
    for (const auto& [vid, idx] : em.v_to_idx) {
        if (!sv.count(idx)) continue;
        out.set_vertex_position(vid, next_pos[idx]);
    }
    return {true, std::move(out), "Deform Twist (" + std::to_string(angle_deg) + " deg)"};
}

ModelingResult op_deform_taper(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe, float factor, int axis) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    Aabb b = mesh.bounds();
    int ax = std::clamp(axis, 0, 2);
    float span = std::max(b.size()[ax], 0.05f);
    Vec3 center = b.center();

    size_t n = em.positions.size();
    std::vector<Vec3> next_pos = em.positions;
    ThreadPool::global().parallel_for(n, 2048, [&](size_t begin, size_t end) {
        for (size_t idx = begin; idx < end; ++idx) {
            if (!sv.count(idx)) continue;
            Vec3 p = em.positions[idx];
            float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(p);
            float t = (p[ax] - b.min[ax]) / span;
            float sc = std::max(1.0f + factor * t * w, 0.05f);
            Vec3 q = p;
            for (int k = 0; k < 3; ++k) {
                if (k != ax) q[k] = center[k] + (p[k] - center[k]) * sc;
            }
            next_pos[idx] = q;
        }
    });
    HalfEdgeMesh out = mesh;
    for (const auto& [vid, idx] : em.v_to_idx) {
        if (!sv.count(idx)) continue;
        out.set_vertex_position(vid, next_pos[idx]);
    }
    return {true, std::move(out), "Deform Taper"};
}

ModelingResult op_deform_vortex(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe, float angle_deg, float radius) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    Vec3 center = mesh.bounds().center();
    float rad = to_radians(angle_deg);
    float R = std::max(radius, 0.05f);

    size_t n = em.positions.size();
    std::vector<Vec3> next_pos = em.positions;
    ThreadPool::global().parallel_for(n, 2048, [&](size_t begin, size_t end) {
        for (size_t idx = begin; idx < end; ++idx) {
            if (!sv.count(idx)) continue;
            Vec3 p = em.positions[idx];
            float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(p);
            float d = p.distance(center);
            float sw = std::clamp(1.0f - d / R, 0.0f, 1.0f);
            Quat q = Quat::from_axis_angle(Vec3::unit_y(), rad * sw * sw * w);
            next_pos[idx] = center + q.rotate_vec3(p - center);
        }
    });
    HalfEdgeMesh out = mesh;
    for (const auto& [vid, idx] : em.v_to_idx) {
        if (!sv.count(idx)) continue;
        out.set_vertex_position(vid, next_pos[idx]);
    }
    return {true, std::move(out), "Deform Vortex"};
}

ModelingResult op_deform_magnet(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe, const Vec3& offset) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv = selected_vert_indices(mesh, em, sel);
    size_t n = em.positions.size();
    std::vector<Vec3> next_pos = em.positions;
    ThreadPool::global().parallel_for(n, 2048, [&](size_t begin, size_t end) {
        for (size_t idx = begin; idx < end; ++idx) {
            if (!sv.count(idx)) continue;
            Vec3 p = em.positions[idx];
            float w = (pipe.falloff.kind == FalloffKind::None) ? 1.0f : pipe.falloff.weight(p);
            next_pos[idx] = p + offset * w;
        }
    });
    HalfEdgeMesh out = mesh;
    for (const auto& [vid, idx] : em.v_to_idx) {
        if (!sv.count(idx)) continue;
        out.set_vertex_position(vid, next_pos[idx]);
    }
    return {true, std::move(out), "Deform Magnet"};
}

void op_set_edge_crease(HalfEdgeMesh& mesh, const MeshSelection& sel, float weight) {
    float w = std::clamp(weight, 0.0f, 1.0f);
    if (sel.edges.empty()) {
        mesh.edges.for_each([&](EdgeId, Edge& e) { e.crease = w; });
    } else {
        for (EdgeId eid : sel.edges) {
            if (Edge* e = mesh.edges.get(eid)) e->crease = w;
        }
    }
}

ModelingResult op_subdivide_catmull_clark(const HalfEdgeMesh& mesh, uint32_t levels, bool faceted) {
    uint32_t lv = std::clamp(levels, 1u, 4u);
    ExtractedMesh em = extract_mesh(mesh);
    if (em.faces.empty()) return {false, mesh, "Empty mesh"};

    std::vector<Vec3> pos = em.positions;
    std::vector<std::vector<size_t>> faces = em.faces;
    std::unordered_map<uint64_t, float> creases = em.creases;

    for (uint32_t step = 0; step < lv; ++step) {
        size_t n_verts = pos.size();
        size_t n_faces = faces.size();

        // 1. Face points = centroid of each face (parallel)
        std::vector<Vec3> face_pts(n_faces);
        ThreadPool::global().parallel_for(n_faces, 1024, [&](size_t begin, size_t end) {
            for (size_t fi = begin; fi < end; ++fi) {
                face_pts[fi] = poly_centroid(pos, faces[fi]);
            }
        });

        // 2. Build edge -> incident faces and vertex -> incident faces/edges
        std::unordered_map<uint64_t, std::vector<size_t>> e_faces;
        std::vector<std::vector<size_t>> v_faces(n_verts);
        std::vector<std::vector<uint64_t>> v_edges(n_verts);
        for (size_t fi = 0; fi < n_faces; ++fi) {
            const auto& f = faces[fi];
            for (size_t i = 0; i < f.size(); ++i) {
                size_t a = f[i], b = f[(i + 1) % f.size()];
                uint64_t k = edge_key(a, b);
                e_faces[k].push_back(fi);
                v_faces[a].push_back(fi);
            }
        }
        std::vector<std::pair<uint64_t, const std::vector<size_t>*>> edge_entries;
        edge_entries.reserve(e_faces.size());
        for (const auto& [k, flist] : e_faces) {
            size_t a = static_cast<size_t>(k >> 32);
            size_t b = static_cast<size_t>(k & 0xffffffffu);
            v_edges[a].push_back(k);
            v_edges[b].push_back(k);
            edge_entries.emplace_back(k, &flist);
        }

        // 3. Allocate new positions: [0..n_verts-1] updated verts, [n_verts..n_verts+n_faces-1] face pts, then edge pts
        size_t n_edges = edge_entries.size();
        size_t edge_base = n_verts + n_faces;
        std::vector<Vec3> next_pos(edge_base + n_edges);
        for (size_t fi = 0; fi < n_faces; ++fi) next_pos[n_verts + fi] = face_pts[fi];

        // Parallel edge-point evaluation into pre-allocated slots
        ThreadPool::global().parallel_for(n_edges, 1024, [&](size_t begin, size_t end) {
            for (size_t ei = begin; ei < end; ++ei) {
                uint64_t k = edge_entries[ei].first;
                const auto& flist = *edge_entries[ei].second;
                size_t a = static_cast<size_t>(k >> 32);
                size_t b = static_cast<size_t>(k & 0xffffffffu);
                Vec3 mid = (pos[a] + pos[b]) * 0.5f;
                auto cit = creases.find(k);
                float cr = (cit != creases.end()) ? cit->second : 0.0f;
                Vec3 ep = mid;
                if (!faceted && flist.size() == 2) {
                    Vec3 smooth_ep = (pos[a] + pos[b] + face_pts[flist[0]] + face_pts[flist[1]]) * 0.25f;
                    ep = smooth_ep * (1.0f - cr) + mid * cr;
                }
                next_pos[edge_base + ei] = ep;
            }
        });

        std::unordered_map<uint64_t, size_t> edge_pt_idx;
        std::unordered_map<uint64_t, float> next_creases;
        edge_pt_idx.reserve(n_edges);
        for (size_t ei = 0; ei < n_edges; ++ei) {
            uint64_t k = edge_entries[ei].first;
            size_t eid = edge_base + ei;
            edge_pt_idx[k] = eid;
            auto cit = creases.find(k);
            if (cit != creases.end() && cit->second > 0.01f) {
                float dec = std::max(cit->second - 0.25f, 0.0f);
                if (dec > 0.01f) {
                    size_t a = static_cast<size_t>(k >> 32);
                    size_t b = static_cast<size_t>(k & 0xffffffffu);
                    next_creases[edge_key(a, eid)] = dec;
                    next_creases[edge_key(eid, b)] = dec;
                }
            }
        }

        // 4. Update original vertex positions using Pixar Catmull-Clark + boundary/crease rules (parallel)
        ThreadPool::global().parallel_for(n_verts, 1024, [&](size_t begin, size_t end) {
            for (size_t vi = begin; vi < end; ++vi) {
                if (faceted) {
                    next_pos[vi] = pos[vi];
                    continue;
                }
                // Count sharp/boundary edges incident to vi
                std::vector<size_t> sharp_nbs;
                float max_cr = 0.0f;
                for (uint64_t k : v_edges[vi]) {
                    size_t a = static_cast<size_t>(k >> 32);
                    size_t b = static_cast<size_t>(k & 0xffffffffu);
                    size_t nb = (a == vi) ? b : a;
                    auto efit = e_faces.find(k);
                    bool is_boundary = (efit == e_faces.end()) || (efit->second.size() < 2);
                    auto cit = creases.find(k);
                    float cr = (cit != creases.end()) ? cit->second : 0.0f;
                    if (is_boundary || cr > 0.01f) {
                        sharp_nbs.push_back(nb);
                        max_cr = std::max(max_cr, is_boundary ? 1.0f : cr);
                    }
                }
                if (sharp_nbs.size() >= 3 && max_cr >= 0.99f) {
                    next_pos[vi] = pos[vi]; // Corner rule
                    continue;
                }

                // Smooth Catmull-Clark position
                float n = static_cast<float>(v_faces[vi].size());
                Vec3 smooth_v = pos[vi];
                if (n >= 1.0f && !v_edges[vi].empty()) {
                    Vec3 F = Vec3::zero();
                    for (size_t fi : v_faces[vi]) F += face_pts[fi];
                    F = F / n;
                    Vec3 R = Vec3::zero();
                    for (uint64_t k : v_edges[vi]) {
                        size_t a = static_cast<size_t>(k >> 32);
                        size_t b = static_cast<size_t>(k & 0xffffffffu);
                        R += (pos[a] + pos[b]) * 0.5f;
                    }
                    R = R / static_cast<float>(v_edges[vi].size());
                    smooth_v = (F + R * 2.0f + pos[vi] * (n - 3.0f)) / n;
                }

                if (sharp_nbs.size() == 2) {
                    Vec3 crease_v = pos[vi] * 0.75f + (pos[sharp_nbs[0]] + pos[sharp_nbs[1]]) * 0.125f;
                    next_pos[vi] = smooth_v * (1.0f - max_cr) + crease_v * max_cr;
                } else {
                    next_pos[vi] = smooth_v;
                }
            }
        });

        // 5. Emit subdivided quads (every n-gon produces n quads!)
        std::vector<std::vector<size_t>> next_faces;
        next_faces.reserve(n_faces * 4);
        for (size_t fi = 0; fi < n_faces; ++fi) {
            const auto& f = faces[fi];
            size_t fp = n_verts + fi;
            for (size_t i = 0; i < f.size(); ++i) {
                size_t v = f[i];
                size_t vp = f[(i + f.size() - 1) % f.size()];
                size_t vn = f[(i + 1) % f.size()];
                size_t e_prev = edge_pt_idx[edge_key(vp, v)];
                size_t e_next = edge_pt_idx[edge_key(v, vn)];
                next_faces.push_back({v, e_next, fp, e_prev});
            }
        }

        pos = std::move(next_pos);
        faces = std::move(next_faces);
        creases = std::move(next_creases);
    }

    return {true, build_mesh_compact(pos, faces, &creases),
            "Catmull-Clark Subdivide (level=" + std::to_string(lv) + ", " + std::to_string(faces.size()) + " quads)"};
}

// =========================================================================
// Blender-Inspired Topology & UV Tools: Tris to Quads, Loop Circle, UV Projection
// =========================================================================

ModelingResult op_tris_to_quads(const HalfEdgeMesh& mesh, const MeshSelection& sel, float max_angle_deg) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sf = selected_face_indices(em, sel);
    float cos_thresh = std::cos(to_radians(std::clamp(max_angle_deg, 1.0f, 179.0f)));

    std::unordered_map<uint64_t, std::vector<size_t>> e_faces;
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        const auto& f = em.faces[fi];
        if (f.size() != 3 || !sf.count(fi)) continue;
        for (size_t i = 0; i < 3; ++i) {
            e_faces[edge_key(f[i], f[(i + 1) % 3])].push_back(fi);
        }
    }

    struct CandPair {
        size_t f0;
        size_t f1;
        uint64_t ek;
        float score;
    };
    std::vector<CandPair> cands;
    for (const auto& [k, fl] : e_faces) {
        if (fl.size() != 2) continue;
        size_t f0 = fl[0], f1 = fl[1];
        Vec3 n0 = poly_normal(em.positions, em.faces[f0]);
        Vec3 n1 = poly_normal(em.positions, em.faces[f1]);
        float dot = n0.dot(n1);
        if (dot < cos_thresh) continue;
        cands.push_back({f0, f1, k, dot});
    }
    std::sort(cands.begin(), cands.end(), [](const CandPair& a, const CandPair& b) {
        return a.score > b.score;
    });

    std::vector<bool> used(em.faces.size(), false);
    std::vector<std::vector<size_t>> out_faces;
    size_t merged = 0;

    for (const auto& cp : cands) {
        if (used[cp.f0] || used[cp.f1]) continue;
        const auto& t0 = em.faces[cp.f0];
        const auto& t1 = em.faces[cp.f1];
        size_t a = static_cast<size_t>(cp.ek >> 32);
        size_t b = static_cast<size_t>(cp.ek & 0xffffffffu);

        auto find_dir = [](const std::vector<size_t>& f, size_t u, size_t v) -> int {
            for (size_t i = 0; i < f.size(); ++i) {
                if (f[i] == u && f[(i + 1) % f.size()] == v) return static_cast<int>(i);
            }
            return -1;
        };
        int i0 = find_dir(t0, a, b);
        int i1 = find_dir(t1, b, a);
        if (i0 < 0 || i1 < 0) {
            i0 = find_dir(t0, b, a);
            i1 = find_dir(t1, a, b);
        }
        if (i0 < 0 || i1 < 0) continue;
        size_t v_opp0 = t0[(i0 + 2) % 3];
        size_t v_opp1 = t1[(i1 + 2) % 3];
        size_t u = t0[static_cast<size_t>(i0)];
        size_t v = t0[(i0 + 1) % 3];
        out_faces.push_back({u, v_opp1, v, v_opp0});
        used[cp.f0] = used[cp.f1] = true;
        ++merged;
    }

    if (merged == 0) {
        return {false, mesh, "No coplanar triangle pairs found within angle threshold"};
    }
    for (size_t fi = 0; fi < em.faces.size(); ++fi) {
        if (!used[fi]) out_faces.push_back(em.faces[fi]);
    }
    return {true, build_mesh_compact(em.positions, out_faces, &em.creases),
            "Tris to Quads (" + std::to_string(merged) + " quads created)"};
}

ModelingResult op_loop_circle(const HalfEdgeMesh& mesh, const MeshSelection& sel, float influence) {
    ExtractedMesh em = extract_mesh(mesh);
    auto sv_set = selected_vert_indices(mesh, em, sel);
    if (sv_set.size() < 3) {
        return {false, mesh, "Select a loop of 3+ vertices or edges for Loop Circle"};
    }
    float inf = std::clamp(influence, 0.0f, 1.0f);

    std::vector<size_t> verts(sv_set.begin(), sv_set.end());
    Vec3 center = Vec3::zero();
    for (size_t v : verts) center += em.positions[v];
    center = center / static_cast<float>(verts.size());

    // Best-fit plane normal via Newell-style / averaged triangle cross products around centroid
    Vec3 normal = Vec3::zero();
    for (size_t i = 0; i < verts.size(); ++i) {
        for (size_t j = i + 1; j < std::min(verts.size(), i + 4); ++j) {
            normal += (em.positions[verts[i]] - center).cross(em.positions[verts[j]] - center);
        }
    }
    if (normal.length_squared() < 1.0e-6f) normal = Vec3::unit_y();
    else normal = normal.normalized();

    Vec3 ref = (std::abs(normal.y) < 0.9f) ? Vec3::unit_y() : Vec3::unit_x();
    Vec3 tx = ref.cross(normal).normalized();
    Vec3 ty = normal.cross(tx).normalized();

    float avg_r = 0.0f;
    for (size_t v : verts) {
        Vec3 d = em.positions[v] - center;
        d = d - normal * d.dot(normal);
        avg_r += d.length();
    }
    avg_r = std::max(avg_r / static_cast<float>(verts.size()), 0.05f);

    std::sort(verts.begin(), verts.end(), [&](size_t a, size_t b) {
        Vec3 da = em.positions[a] - center;
        Vec3 db = em.positions[b] - center;
        return std::atan2(da.dot(ty), da.dot(tx)) < std::atan2(db.dot(ty), db.dot(tx));
    });

    // Keep phase anchored at first vertex
    Vec3 d0 = em.positions[verts[0]] - center;
    float base_ang = std::atan2(d0.dot(ty), d0.dot(tx));

    std::vector<Vec3> pos = em.positions;
    for (size_t i = 0; i < verts.size(); ++i) {
        float ang = base_ang + kTau * static_cast<float>(i) / static_cast<float>(verts.size());
        Vec3 target = center + (tx * std::cos(ang) + ty * std::sin(ang)) * avg_r;
        pos[verts[i]] = em.positions[verts[i]] * (1.0f - inf) + target * inf;
    }

    return {true, build_mesh_compact(pos, em.faces, &em.creases),
            "Loop Circle (" + std::to_string(verts.size()) + " verts)"};
}

bool project_mesh_uvs(HalfEdgeMesh& mesh, const std::string& mode) {
    Aabb b = mesh.bounds();
    if (b.is_empty()) return false;
    Vec3 sz = b.size();
    Vec3 center = b.center();

    std::string lower = mode;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

    mesh.faces.for_each([&](FaceId fid, const Face&) {
        Vec3 fn = mesh.face_normal(fid);
        auto hes = mesh.face_half_edges(fid);
        for (HalfEdgeId hid : hes) {
            HalfEdge* he = mesh.half_edges.get(hid);
            if (!he) continue;
            const Vertex* v = mesh.vertices.get(he->origin);
            if (!v) continue;
            Vec3 p = v->position;
            float u = 0.0f, tv = 0.0f;
            if (lower == "planar_y" || lower == "planar") {
                u = (p.x - b.min.x) / std::max(sz.x, 1.0e-4f);
                tv = (p.z - b.min.z) / std::max(sz.z, 1.0e-4f);
            } else if (lower == "planar_z" || lower == "front") {
                u = (p.x - b.min.x) / std::max(sz.x, 1.0e-4f);
                tv = (p.y - b.min.y) / std::max(sz.y, 1.0e-4f);
            } else if (lower == "spherical") {
                Vec3 d = (p - center).normalized();
                u = 0.5f + std::atan2(d.z, d.x) / kTau;
                tv = 0.5f - std::asin(std::clamp(d.y, -1.0f, 1.0f)) / kPi;
            } else {
                // Box projection packed into a clean 3x2 non-overlapping UV atlas
                float ax = std::abs(fn.x), ay = std::abs(fn.y), az = std::abs(fn.z);
                int col = 0, row = 0;
                float lu = 0.0f, lv = 0.0f;
                if (ay >= ax && ay >= az) {
                    col = 0; row = (fn.y >= 0.0f) ? 1 : 0;
                    lu = (p.x - b.min.x) / std::max(sz.x, 1.0e-4f);
                    lv = (p.z - b.min.z) / std::max(sz.z, 1.0e-4f);
                } else if (ax >= ay && ax >= az) {
                    col = 1; row = (fn.x >= 0.0f) ? 1 : 0;
                    lu = (p.z - b.min.z) / std::max(sz.z, 1.0e-4f);
                    lv = (p.y - b.min.y) / std::max(sz.y, 1.0e-4f);
                } else {
                    col = 2; row = (fn.z >= 0.0f) ? 1 : 0;
                    lu = (p.x - b.min.x) / std::max(sz.x, 1.0e-4f);
                    lv = (p.y - b.min.y) / std::max(sz.y, 1.0e-4f);
                }
                const float cw = 1.0f / 3.0f;
                const float ch = 0.5f;
                const float pad = 0.03f;
                u = (static_cast<float>(col) * cw) + pad + lu * (cw - 2.0f * pad);
                tv = (static_cast<float>(row) * ch) + pad + lv * (ch - 2.0f * pad);
            }
            he->uv = {u, tv};
        }
    });
    mesh.dirty.uvs = true;
    mesh.dirty.topology = true;
    mesh.generation += 1;
    return true;
}

} // namespace matcad
