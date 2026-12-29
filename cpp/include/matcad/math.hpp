#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>

namespace matcad {

inline constexpr float kPi = 3.14159265358979323846f;
inline constexpr float kTau = 6.28318530717958647692f;

inline constexpr float to_radians(float deg) noexcept {
    return deg * (kPi / 180.0f);
}

inline constexpr float to_degrees(float rad) noexcept {
    return rad * (180.0f / kPi);
}

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;

    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x(x_), y(y_) {}

    constexpr Vec2 operator+(const Vec2& o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(const Vec2& o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    constexpr bool operator==(const Vec2& o) const = default;
    std::array<float, 2> to_array() const { return {x, y}; }
};

struct Vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    constexpr Vec3() = default;
    constexpr Vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    static constexpr Vec3 splat(float v) { return {v, v, v}; }
    static constexpr Vec3 from_array(const std::array<float, 3>& a) { return {a[0], a[1], a[2]}; }
    std::array<float, 3> to_array() const { return {x, y, z}; }

    static constexpr Vec3 zero() { return {0.0f, 0.0f, 0.0f}; }
    static constexpr Vec3 one() { return {1.0f, 1.0f, 1.0f}; }
    static constexpr Vec3 unit_x() { return {1.0f, 0.0f, 0.0f}; }
    static constexpr Vec3 unit_y() { return {0.0f, 1.0f, 0.0f}; }
    static constexpr Vec3 unit_z() { return {0.0f, 0.0f, 1.0f}; }

    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : z); }
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : z); }

    constexpr Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    constexpr Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    constexpr Vec3 operator-() const { return {-x, -y, -z}; }
    constexpr Vec3 operator*(float s) const { return {x * s, y * s, z * s}; }
    constexpr Vec3 operator/(float s) const { return {x / s, y / s, z / s}; }
    Vec3& operator+=(const Vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    Vec3& operator-=(const Vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    Vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    constexpr bool operator==(const Vec3& o) const = default;

    float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    Vec3 cross(const Vec3& o) const {
        return {y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x};
    }
    float length_squared() const { return dot(*this); }
    float length() const { return std::sqrt(length_squared()); }
    float distance_squared(const Vec3& o) const { return (*this - o).length_squared(); }
    float distance(const Vec3& o) const { return (*this - o).length(); }

    Vec3 normalized() const {
        float l = length();
        return l > 1.0e-8f ? (*this / l) : zero();
    }
    Vec3 normalize_or_zero() const { return normalized(); }
    Vec3 abs() const { return {std::abs(x), std::abs(y), std::abs(z)}; }
    bool is_finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }

    static Vec3 min(const Vec3& a, const Vec3& b) {
        return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
    }
    static Vec3 max(const Vec3& a, const Vec3& b) {
        return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
    }
};

inline constexpr Vec3 operator*(float s, const Vec3& v) { return v * s; }

struct Vec4 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 0.0f;

    constexpr Vec4() = default;
    constexpr Vec4(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Vec4(const Vec3& v, float w_) : x(v.x), y(v.y), z(v.z), w(w_) {}

    constexpr Vec3 xyz() const { return {x, y, z}; }
    constexpr Vec4 operator+(const Vec4& o) const { return {x + o.x, y + o.y, z + o.z, w + o.w}; }
    constexpr Vec4 operator-(const Vec4& o) const { return {x - o.x, y - o.y, z - o.z, w - o.w}; }
    constexpr Vec4 operator*(float s) const { return {x * s, y * s, z * s, w * s}; }
    constexpr Vec4 operator/(float s) const { return {x / s, y / s, z / s, w / s}; }
    std::array<float, 4> to_array() const { return {x, y, z, w}; }
    constexpr bool operator==(const Vec4& o) const = default;
};

struct Quat {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;

    constexpr Quat() = default;
    constexpr Quat(float x_, float y_, float z_, float w_) : x(x_), y(y_), z(z_), w(w_) {}

    static constexpr Quat identity() { return {0.0f, 0.0f, 0.0f, 1.0f}; }
    static Quat from_rotation_x(float angle);
    static Quat from_rotation_y(float angle);
    static Quat from_rotation_z(float angle);
    static Quat from_axis_angle(const Vec3& axis, float angle);
    static Quat from_euler_xyz(float rx, float ry, float rz);

    Quat normalized() const;
    Quat conjugate() const { return {-x, -y, -z, w}; }
    Vec3 rotate_vec3(const Vec3& v) const;
    Vec3 to_euler_xyz() const;
    Quat operator*(const Quat& q) const;
    constexpr bool operator==(const Quat& o) const = default;
};

// Column-major 4x4 matrix matching GLSL / Vulkan / HLSL conventions.
struct Mat4 {
    std::array<Vec4, 4> cols = {
        Vec4{1.0f, 0.0f, 0.0f, 0.0f},
        Vec4{0.0f, 1.0f, 0.0f, 0.0f},
        Vec4{0.0f, 0.0f, 1.0f, 0.0f},
        Vec4{0.0f, 0.0f, 0.0f, 1.0f},
    };

    constexpr Mat4() = default;
    constexpr Mat4(const Vec4& c0, const Vec4& c1, const Vec4& c2, const Vec4& c3)
        : cols{c0, c1, c2, c3} {}

    static constexpr Mat4 identity() { return Mat4{}; }
    static Mat4 from_translation(const Vec3& t);
    static Mat4 from_axis_angle(const Vec3& axis, float angle);
    static Mat4 from_scale_rotation_translation(const Vec3& s, const Quat& r, const Vec3& t);
    static Mat4 look_at_rh(const Vec3& eye, const Vec3& target, const Vec3& up);
    // Right-handed perspective with [0, 1] depth range (Vulkan / DirectX 12).
    static Mat4 perspective_rh_zo(float fov_y_rad, float aspect, float z_near, float z_far);
    // Vulkan clip-space perspective (flips Y so screen-up matches right-handed world +Y).
    static Mat4 perspective_rh_vk(float fov_y_rad, float aspect, float z_near, float z_far);
    // Right-handed orthographic with [0, 1] depth range (Vulkan / DirectX 12).
    static Mat4 ortho_rh_zo(float left, float right, float bottom, float top, float z_near, float z_far);
    static Mat4 ortho_rh_vk(float left, float right, float bottom, float top, float z_near, float z_far);

    Mat4 operator*(const Mat4& rhs) const;
    Vec4 operator*(const Vec4& v) const;
    Vec3 transform_point3(const Vec3& p) const;
    Vec3 transform_vector3(const Vec3& v) const;
    Mat4 transpose() const;
    Mat4 inverse() const;

    std::array<std::array<float, 4>, 4> to_cols_array_2d() const {
        return {cols[0].to_array(), cols[1].to_array(), cols[2].to_array(), cols[3].to_array()};
    }
};

struct Ray {
    Vec3 origin;
    Vec3 direction;

    static std::optional<Ray> create(const Vec3& origin, const Vec3& direction);
    Vec3 at(float t) const { return origin + direction * t; }
    std::optional<float> intersect_triangle(const Vec3& v0, const Vec3& v1, const Vec3& v2) const;
};

struct Aabb {
    Vec3 min = Vec3::splat(std::numeric_limits<float>::infinity());
    Vec3 max = Vec3::splat(-std::numeric_limits<float>::infinity());

    static Aabb empty() { return Aabb{}; }
    static Aabb from_min_max(const Vec3& mn, const Vec3& mx) { return {mn, mx}; }

    bool is_empty() const { return min.x > max.x || min.y > max.y || min.z > max.z; }
    void grow_point(const Vec3& p) {
        min = Vec3::min(min, p);
        max = Vec3::max(max, p);
    }
    Aabb united(const Aabb& o) const {
        if (is_empty()) return o;
        if (o.is_empty()) return *this;
        return {Vec3::min(min, o.min), Vec3::max(max, o.max)};
    }
    Vec3 center() const { return (min + max) * 0.5f; }
    Vec3 size() const { return is_empty() ? Vec3::zero() : (max - min); }
    float surface_area() const {
        Vec3 s = size();
        return 2.0f * (s.x * s.y + s.y * s.z + s.z * s.x);
    }
    std::optional<float> intersect_ray(const Ray& ray, float t_max) const;
    Aabb transform(const Mat4& m) const;
};

struct Frustum {
    std::array<Vec4, 6> planes{};

    static Frustum from_view_proj(const Mat4& view_proj);
    bool intersects_aabb(const Aabb& aabb) const;
};

struct Plane {
    Vec3 origin = Vec3::zero();
    Vec3 normal = Vec3::unit_y();
    Vec3 tangent = Vec3::unit_x();

    static constexpr Plane world_xz() { return {Vec3::zero(), Vec3::unit_y(), Vec3::unit_x()}; }
    static std::optional<Plane> from_origin_normal(const Vec3& origin, const Vec3& normal);
    Vec3 bitangent() const { return normal.cross(tangent).normalized(); }
    std::optional<Vec3> intersect_ray(const Ray& ray) const;
    Mat4 to_matrix() const;
};

struct Transform {
    Vec3 translation = Vec3::zero();
    Quat rotation = Quat::identity();
    Vec3 scale = Vec3::one();

    static constexpr Transform identity() { return Transform{}; }
    Mat4 to_matrix() const {
        return Mat4::from_scale_rotation_translation(scale, rotation, translation);
    }
};

} // namespace matcad
