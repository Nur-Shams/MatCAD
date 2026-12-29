#pragma once

#include "matcad/math.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace matcad {

struct BvhTriangle {
    Vec3 v0{};
    Vec3 v1{};
    Vec3 v2{};
    uint32_t prim_id = 0;

    Aabb bounds() const {
        Aabb b = Aabb::empty();
        b.grow_point(v0);
        b.grow_point(v1);
        b.grow_point(v2);
        return b;
    }

    Vec3 centroid() const { return (v0 + v1 + v2) * (1.0f / 3.0f); }
};

struct RayHit {
    float t = 0.0f;
    uint32_t prim_id = 0;
};

struct BvhNode {
    Aabb bounds = Aabb::empty();
    uint32_t left_or_first = 0;
    uint32_t prim_count = 0;
};

/// Flat cache-friendly Bottom-Level Acceleration Structure (BLAS) with zero-allocation stack traversal.
class LinearBvh {
public:
    LinearBvh() = default;

    static LinearBvh build(std::vector<BvhTriangle> triangles);
    static LinearBvh from_indexed(const std::vector<std::array<float, 3>>& positions,
                                  const std::vector<uint32_t>& indices);

    size_t size() const noexcept { return triangles_.size(); }
    bool empty() const noexcept { return triangles_.empty(); }
    Aabb root_bounds() const noexcept {
        return nodes_.empty() ? Aabb::empty() : nodes_[0].bounds;
    }

    std::optional<RayHit> intersect_ray(const Ray& ray, float max_dist) const;

private:
    void subdivide(size_t node_idx, size_t start, size_t end);

    std::vector<BvhNode> nodes_;
    std::vector<BvhTriangle> triangles_;
};

struct TlasEntry {
    Aabb bounds = Aabb::empty();
    uint32_t item_id = 0;
};

/// Flat Top-Level Acceleration Structure (TLAS) over scene instance AABBs.
class Tlas {
public:
    Tlas() = default;

    static Tlas build(std::vector<TlasEntry> entries);

    size_t size() const noexcept { return entries_.size(); }
    bool empty() const noexcept { return entries_.empty(); }

    void query_frustum(const Frustum& frustum, std::vector<uint32_t>& out) const;
    void intersect_ray_candidates(const Ray& ray, float max_dist, std::vector<RayHit>& out) const;

private:
    void subdivide(size_t node_idx, size_t start, size_t end);

    std::vector<BvhNode> nodes_;
    std::vector<TlasEntry> entries_;
};

} // namespace matcad
