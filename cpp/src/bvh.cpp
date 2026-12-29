#include "matcad/bvh.hpp"

#include <algorithm>
#include <array>
#include <thread>
#include <utility>

namespace matcad {

namespace {
constexpr size_t kMaxTraversalStack = 64;
constexpr size_t kLeafThreshold = 4;
constexpr size_t kParallelTriThreshold = 8192;
} // namespace

LinearBvh LinearBvh::build(std::vector<BvhTriangle> triangles) {
    if (triangles.empty()) return {};
    LinearBvh bvh;
    bvh.triangles_ = std::move(triangles);
    bvh.nodes_.reserve(bvh.triangles_.size() * 2);
    bvh.nodes_.push_back(BvhNode{Aabb::empty(), 0, static_cast<uint32_t>(bvh.triangles_.size())});

    // For large meshes, partition the root and build left/right subtrees concurrently on two threads.
    if (bvh.triangles_.size() >= kParallelTriThreshold && std::thread::hardware_concurrency() >= 2) {
        Aabb bounds = Aabb::empty();
        Aabb centroid_bounds = Aabb::empty();
        for (const auto& tri : bvh.triangles_) {
            bounds = bounds.united(tri.bounds());
            centroid_bounds.grow_point(tri.centroid());
        }
        bvh.nodes_[0].bounds = bounds;
        Vec3 extent = centroid_bounds.size();
        int axis = (extent.x >= extent.y && extent.x >= extent.z) ? 0 : (extent.y >= extent.z ? 1 : 2);
        if (extent[axis] >= 1.0e-6f) {
            float mid_pos = centroid_bounds.center()[axis];
            auto mid_it = std::partition(bvh.triangles_.begin(), bvh.triangles_.end(),
                                         [axis, mid_pos](const BvhTriangle& t) {
                                             return t.centroid()[axis] < mid_pos;
                                         });
            size_t mid = static_cast<size_t>(mid_it - bvh.triangles_.begin());
            if (mid == 0 || mid == bvh.triangles_.size()) mid = bvh.triangles_.size() / 2;

            std::vector<BvhTriangle> left_tris(bvh.triangles_.begin(), bvh.triangles_.begin() + mid);
            std::vector<BvhTriangle> right_tris(bvh.triangles_.begin() + mid, bvh.triangles_.end());
            LinearBvh left_bvh, right_bvh;

            std::thread worker([&]() { right_bvh = LinearBvh::build(std::move(right_tris)); });
            left_bvh = LinearBvh::build(std::move(left_tris));
            worker.join();

            // Merge subtrees into flat contiguous arrays
            bvh.triangles_.clear();
            bvh.triangles_.reserve(left_bvh.triangles_.size() + right_bvh.triangles_.size());
            bvh.triangles_.insert(bvh.triangles_.end(), left_bvh.triangles_.begin(), left_bvh.triangles_.end());
            uint32_t right_tri_off = static_cast<uint32_t>(bvh.triangles_.size());
            bvh.triangles_.insert(bvh.triangles_.end(), right_bvh.triangles_.begin(), right_bvh.triangles_.end());

            bvh.nodes_.clear();
            bvh.nodes_.reserve(1 + left_bvh.nodes_.size() + right_bvh.nodes_.size());
            bvh.nodes_.push_back(BvhNode{bounds, 1, 0}); // left=1, right=2

            // Place left root at 1, right root at 2, then children cleanly remapped
            bvh.nodes_.push_back(left_bvh.nodes_[0]);
            bvh.nodes_.push_back(right_bvh.nodes_[0]);

            auto append_children = [&](const LinearBvh& sub, size_t root_dst, uint32_t tri_offset) {
                if (sub.nodes_[0].prim_count > 0) {
                    bvh.nodes_[root_dst].left_or_first += tri_offset;
                    return;
                }
                uint32_t base_node_off = static_cast<uint32_t>(bvh.nodes_.size()) - 1;
                bvh.nodes_[root_dst].left_or_first = sub.nodes_[0].left_or_first + base_node_off;
                for (size_t i = 1; i < sub.nodes_.size(); ++i) {
                    BvhNode n = sub.nodes_[i];
                    if (n.prim_count > 0) n.left_or_first += tri_offset;
                    else n.left_or_first += base_node_off;
                    bvh.nodes_.push_back(n);
                }
            };
            append_children(left_bvh, 1, 0);
            append_children(right_bvh, 2, right_tri_off);
            return bvh;
        }
    }

    bvh.subdivide(0, 0, bvh.triangles_.size());
    return bvh;
}

LinearBvh LinearBvh::from_indexed(const std::vector<std::array<float, 3>>& positions,
                                  const std::vector<uint32_t>& indices) {
    size_t tri_count = indices.size() / 3;
    std::vector<BvhTriangle> tris(tri_count);
    size_t pos_n = positions.size();
    unsigned int threads = (tri_count >= kParallelTriThreshold)
                               ? std::min(std::max(std::thread::hardware_concurrency(), 1u), 8u)
                               : 1u;

    auto fill_range = [&](size_t s, size_t e) {
        for (size_t ti = s; ti < e; ++ti) {
            uint32_t i0 = indices[ti * 3 + 0];
            uint32_t i1 = indices[ti * 3 + 1];
            uint32_t i2 = indices[ti * 3 + 2];
            if (i0 < pos_n && i1 < pos_n && i2 < pos_n) {
                tris[ti] = BvhTriangle{
                    Vec3::from_array(positions[i0]),
                    Vec3::from_array(positions[i1]),
                    Vec3::from_array(positions[i2]),
                    static_cast<uint32_t>(ti),
                };
            }
        }
    };

    if (threads <= 1) {
        fill_range(0, tri_count);
    } else {
        std::vector<std::thread> workers;
        workers.reserve(threads);
        size_t chunk = (tri_count + threads - 1) / threads;
        for (unsigned int t = 0; t < threads; ++t) {
            size_t s = t * chunk;
            size_t e = std::min(s + chunk, tri_count);
            if (s < e) workers.emplace_back(fill_range, s, e);
        }
        for (auto& w : workers) w.join();
    }
    return build(std::move(tris));
}

std::optional<RayHit> LinearBvh::intersect_ray(const Ray& ray, float max_dist) const {
    if (nodes_.empty()) return std::nullopt;
    std::optional<RayHit> closest;
    float t_max = max_dist;
    std::array<uint32_t, kMaxTraversalStack> stack{};
    size_t sp = 1;
    stack[0] = 0;

    while (sp > 0) {
        uint32_t node_idx = stack[--sp];
        const BvhNode& node = nodes_[node_idx];
        if (!node.bounds.intersect_ray(ray, t_max).has_value()) continue;

        if (node.prim_count > 0) {
            size_t start = node.left_or_first;
            size_t end = start + node.prim_count;
            for (size_t i = start; i < end; ++i) {
                const auto& tri = triangles_[i];
                if (auto t = ray.intersect_triangle(tri.v0, tri.v1, tri.v2); t && *t < t_max) {
                    t_max = *t;
                    closest = RayHit{*t, tri.prim_id};
                }
            }
        } else {
            uint32_t left = node.left_or_first;
            uint32_t right = left + 1;
            auto tl = nodes_[left].bounds.intersect_ray(ray, t_max);
            auto tr = nodes_[right].bounds.intersect_ray(ray, t_max);
            if (tl && tr && sp + 2 <= kMaxTraversalStack) {
                if (*tl <= *tr) {
                    stack[sp++] = right;
                    stack[sp++] = left;
                } else {
                    stack[sp++] = left;
                    stack[sp++] = right;
                }
            } else if (tl && sp < kMaxTraversalStack) {
                stack[sp++] = left;
            } else if (tr && sp < kMaxTraversalStack) {
                stack[sp++] = right;
            }
        }
    }
    return closest;
}

void LinearBvh::subdivide(size_t node_idx, size_t start, size_t end) {
    Aabb bounds = Aabb::empty();
    Aabb centroid_bounds = Aabb::empty();
    for (size_t i = start; i < end; ++i) {
        bounds = bounds.united(triangles_[i].bounds());
        centroid_bounds.grow_point(triangles_[i].centroid());
    }
    nodes_[node_idx].bounds = bounds;

    size_t count = end - start;
    if (count <= kLeafThreshold) {
        nodes_[node_idx].left_or_first = static_cast<uint32_t>(start);
        nodes_[node_idx].prim_count = static_cast<uint32_t>(count);
        return;
    }

    Vec3 extent = centroid_bounds.size();
    int axis = (extent.x >= extent.y && extent.x >= extent.z) ? 0 : (extent.y >= extent.z ? 1 : 2);
    if (extent[axis] < 1.0e-6f) {
        nodes_[node_idx].left_or_first = static_cast<uint32_t>(start);
        nodes_[node_idx].prim_count = static_cast<uint32_t>(count);
        return;
    }

    float mid_pos = centroid_bounds.center()[axis];
    size_t i = start;
    size_t j = end;
    while (i < j) {
        if (triangles_[i].centroid()[axis] < mid_pos) {
            ++i;
        } else {
            --j;
            std::swap(triangles_[i], triangles_[j]);
        }
    }
    size_t mid = (i == start || i == end) ? (start + count / 2) : i;

    uint32_t left_idx = static_cast<uint32_t>(nodes_.size());
    nodes_.push_back(BvhNode{});
    nodes_.push_back(BvhNode{});
    nodes_[node_idx].left_or_first = left_idx;
    nodes_[node_idx].prim_count = 0;

    subdivide(left_idx, start, mid);
    subdivide(left_idx + 1, mid, end);
}

Tlas Tlas::build(std::vector<TlasEntry> entries) {
    if (entries.empty()) return {};
    Tlas tlas;
    tlas.entries_ = std::move(entries);
    tlas.nodes_.reserve(tlas.entries_.size() * 2);
    tlas.nodes_.push_back(BvhNode{Aabb::empty(), 0, static_cast<uint32_t>(tlas.entries_.size())});
    tlas.subdivide(0, 0, tlas.entries_.size());
    return tlas;
}

void Tlas::query_frustum(const Frustum& frustum, std::vector<uint32_t>& out) const {
    out.clear();
    if (nodes_.empty()) return;
    std::array<uint32_t, kMaxTraversalStack> stack{};
    size_t sp = 1;
    stack[0] = 0;

    while (sp > 0) {
        const BvhNode& node = nodes_[stack[--sp]];
        if (!frustum.intersects_aabb(node.bounds)) continue;
        if (node.prim_count > 0) {
            size_t start = node.left_or_first;
            size_t end = start + node.prim_count;
            for (size_t i = start; i < end; ++i) {
                if (frustum.intersects_aabb(entries_[i].bounds)) {
                    out.push_back(entries_[i].item_id);
                }
            }
        } else if (sp + 2 <= kMaxTraversalStack) {
            stack[sp++] = node.left_or_first;
            stack[sp++] = node.left_or_first + 1;
        }
    }
}

void Tlas::intersect_ray_candidates(const Ray& ray, float max_dist, std::vector<RayHit>& out) const {
    out.clear();
    if (nodes_.empty()) return;
    std::array<uint32_t, kMaxTraversalStack> stack{};
    size_t sp = 1;
    stack[0] = 0;

    while (sp > 0) {
        const BvhNode& node = nodes_[stack[--sp]];
        if (!node.bounds.intersect_ray(ray, max_dist).has_value()) continue;
        if (node.prim_count > 0) {
            size_t start = node.left_or_first;
            size_t end = start + node.prim_count;
            for (size_t i = start; i < end; ++i) {
                if (auto t = entries_[i].bounds.intersect_ray(ray, max_dist)) {
                    out.push_back(RayHit{*t, entries_[i].item_id});
                }
            }
        } else if (sp + 2 <= kMaxTraversalStack) {
            stack[sp++] = node.left_or_first;
            stack[sp++] = node.left_or_first + 1;
        }
    }
    std::sort(out.begin(), out.end(), [](const RayHit& a, const RayHit& b) { return a.t < b.t; });
}

void Tlas::subdivide(size_t node_idx, size_t start, size_t end) {
    Aabb bounds = Aabb::empty();
    Aabb centroid_bounds = Aabb::empty();
    for (size_t i = start; i < end; ++i) {
        bounds = bounds.united(entries_[i].bounds);
        centroid_bounds.grow_point(entries_[i].bounds.center());
    }
    nodes_[node_idx].bounds = bounds;

    size_t count = end - start;
    if (count <= kLeafThreshold) {
        nodes_[node_idx].left_or_first = static_cast<uint32_t>(start);
        nodes_[node_idx].prim_count = static_cast<uint32_t>(count);
        return;
    }

    Vec3 extent = centroid_bounds.size();
    int axis = (extent.x >= extent.y && extent.x >= extent.z) ? 0 : (extent.y >= extent.z ? 1 : 2);
    if (extent[axis] < 1.0e-6f) {
        nodes_[node_idx].left_or_first = static_cast<uint32_t>(start);
        nodes_[node_idx].prim_count = static_cast<uint32_t>(count);
        return;
    }

    float mid_pos = centroid_bounds.center()[axis];
    size_t i = start;
    size_t j = end;
    while (i < j) {
        if (entries_[i].bounds.center()[axis] < mid_pos) {
            ++i;
        } else {
            --j;
            std::swap(entries_[i], entries_[j]);
        }
    }
    size_t mid = (i == start || i == end) ? (start + count / 2) : i;

    uint32_t left_idx = static_cast<uint32_t>(nodes_.size());
    nodes_.push_back(BvhNode{});
    nodes_.push_back(BvhNode{});
    nodes_[node_idx].left_or_first = left_idx;
    nodes_[node_idx].prim_count = 0;

    subdivide(left_idx, start, mid);
    subdivide(left_idx + 1, mid, end);
}

} // namespace matcad
