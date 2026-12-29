#include "matcad/math.hpp"

#include <cmath>
#include <utility>

namespace matcad {

Quat Quat::from_rotation_x(float angle) {
    float h = angle * 0.5f;
    return {std::sin(h), 0.0f, 0.0f, std::cos(h)};
}

Quat Quat::from_rotation_y(float angle) {
    float h = angle * 0.5f;
    return {0.0f, std::sin(h), 0.0f, std::cos(h)};
}

Quat Quat::from_rotation_z(float angle) {
    float h = angle * 0.5f;
    return {0.0f, 0.0f, std::sin(h), std::cos(h)};
}

Quat Quat::from_axis_angle(const Vec3& axis, float angle) {
    Vec3 n = axis.normalized();
    if (n.length_squared() <= 1.0e-8f) return identity();
    float h = angle * 0.5f;
    float s = std::sin(h);
    return Quat{n.x * s, n.y * s, n.z * s, std::cos(h)}.normalized();
}

Quat Quat::from_euler_xyz(float rx, float ry, float rz) {
    return (from_rotation_x(rx) * from_rotation_y(ry) * from_rotation_z(rz)).normalized();
}

Quat Quat::normalized() const {
    float len = std::sqrt(x * x + y * y + z * z + w * w);
    if (len <= 1.0e-8f) return identity();
    return {x / len, y / len, z / len, w / len};
}

Vec3 Quat::rotate_vec3(const Vec3& v) const {
    Vec3 qv{x, y, z};
    Vec3 t = qv.cross(v) * 2.0f;
    return v + t * w + qv.cross(t);
}

Vec3 Quat::to_euler_xyz() const {
    Quat q = normalized();
    // Matches from_euler_xyz = Rx * Ry * Rz
    float m02 = 2.0f * (q.x * q.z + q.w * q.y);
    float m12 = 2.0f * (q.y * q.z - q.w * q.x);
    float m22 = 1.0f - 2.0f * (q.x * q.x + q.y * q.y);
    float m01 = 2.0f * (q.x * q.y - q.w * q.z);
    float m00 = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
    float m21 = 2.0f * (q.y * q.z + q.w * q.x);
    float m11 = 1.0f - 2.0f * (q.x * q.x + q.z * q.z);

    float ry = std::asin(std::clamp(m02, -1.0f, 1.0f));
    float rx = 0.0f;
    float rz = 0.0f;
    if (std::abs(m02) < 0.99999f) {
        rx = std::atan2(-m12, m22);
        rz = std::atan2(-m01, m00);
    } else {
        rx = std::atan2(m21, m11);
        rz = 0.0f;
    }
    return {rx, ry, rz};
}

Quat Quat::operator*(const Quat& q) const {
    return {
        w * q.x + x * q.w + y * q.z - z * q.y,
        w * q.y - x * q.z + y * q.w + z * q.x,
        w * q.z + x * q.y - y * q.x + z * q.w,
        w * q.w - x * q.x - y * q.y - z * q.z,
    };
}

Mat4 Mat4::from_translation(const Vec3& t) {
    Mat4 m = identity();
    m.cols[3] = {t.x, t.y, t.z, 1.0f};
    return m;
}

Mat4 Mat4::from_axis_angle(const Vec3& axis, float angle) {
    return from_scale_rotation_translation(Vec3::one(), Quat::from_axis_angle(axis, angle), Vec3::zero());
}

Mat4 Mat4::from_scale_rotation_translation(const Vec3& s, const Quat& r_in, const Vec3& t) {
    Quat r = r_in.normalized();
    float x2 = r.x + r.x;
    float y2 = r.y + r.y;
    float z2 = r.z + r.z;
    float xx = r.x * x2;
    float xy = r.x * y2;
    float xz = r.x * z2;
    float yy = r.y * y2;
    float yz = r.y * z2;
    float zz = r.z * z2;
    float wx = r.w * x2;
    float wy = r.w * y2;
    float wz = r.w * z2;

    Mat4 m;
    m.cols[0] = {(1.0f - (yy + zz)) * s.x, (xy + wz) * s.x, (xz - wy) * s.x, 0.0f};
    m.cols[1] = {(xy - wz) * s.y, (1.0f - (xx + zz)) * s.y, (yz + wx) * s.y, 0.0f};
    m.cols[2] = {(xz + wy) * s.z, (yz - wx) * s.z, (1.0f - (xx + yy)) * s.z, 0.0f};
    m.cols[3] = {t.x, t.y, t.z, 1.0f};
    return m;
}

Mat4 Mat4::look_at_rh(const Vec3& eye, const Vec3& target, const Vec3& up) {
    Vec3 f = (target - eye).normalized();
    Vec3 s = f.cross(up).normalized();
    Vec3 u = s.cross(f);

    Mat4 m = identity();
    m.cols[0] = {s.x, u.x, -f.x, 0.0f};
    m.cols[1] = {s.y, u.y, -f.y, 0.0f};
    m.cols[2] = {s.z, u.z, -f.z, 0.0f};
    m.cols[3] = {-s.dot(eye), -u.dot(eye), f.dot(eye), 1.0f};
    return m;
}

Mat4 Mat4::perspective_rh_zo(float fov_y_rad, float aspect, float z_near, float z_far) {
    float tan_half = std::tan(fov_y_rad * 0.5f);
    float f = 1.0f / std::max(tan_half, 1.0e-6f);
    float a = std::max(aspect, 0.01f);
    float range = z_near - z_far;

    Mat4 m{};
    m.cols[0] = {f / a, 0.0f, 0.0f, 0.0f};
    m.cols[1] = {0.0f, f, 0.0f, 0.0f};
    m.cols[2] = {0.0f, 0.0f, z_far / range, -1.0f};
    m.cols[3] = {0.0f, 0.0f, (z_far * z_near) / range, 0.0f};
    return m;
}

Mat4 Mat4::perspective_rh_vk(float fov_y_rad, float aspect, float z_near, float z_far) {
    Mat4 m = perspective_rh_zo(fov_y_rad, aspect, z_near, z_far);
    m.cols[1].y = -m.cols[1].y;
    return m;
}

Mat4 Mat4::ortho_rh_zo(float left, float right, float bottom, float top, float z_near, float z_far) {
    float rl = std::max(right - left, 1.0e-5f);
    float tb = std::max(top - bottom, 1.0e-5f);
    float fn = std::max(z_far - z_near, 1.0e-5f);
    Mat4 m = identity();
    m.cols[0] = {2.0f / rl, 0.0f, 0.0f, 0.0f};
    m.cols[1] = {0.0f, 2.0f / tb, 0.0f, 0.0f};
    m.cols[2] = {0.0f, 0.0f, -1.0f / fn, 0.0f};
    m.cols[3] = {-(right + left) / rl, -(top + bottom) / tb, -z_near / fn, 1.0f};
    return m;
}

Mat4 Mat4::ortho_rh_vk(float left, float right, float bottom, float top, float z_near, float z_far) {
    Mat4 m = ortho_rh_zo(left, right, bottom, top, z_near, z_far);
    m.cols[1].y = -m.cols[1].y;
    return m;
}

Mat4 Mat4::operator*(const Mat4& rhs) const {
    Mat4 out{};
    for (int c = 0; c < 4; ++c) {
        out.cols[c] = (*this) * rhs.cols[c];
    }
    return out;
}

Vec4 Mat4::operator*(const Vec4& v) const {
    return cols[0] * v.x + cols[1] * v.y + cols[2] * v.z + cols[3] * v.w;
}

Vec3 Mat4::transform_point3(const Vec3& p) const {
    Vec4 r = (*this) * Vec4{p.x, p.y, p.z, 1.0f};
    if (std::abs(r.w) > 1.0e-7f && std::abs(r.w - 1.0f) > 1.0e-6f) {
        return {r.x / r.w, r.y / r.w, r.z / r.w};
    }
    return r.xyz();
}

Vec3 Mat4::transform_vector3(const Vec3& v) const {
    Vec4 r = (*this) * Vec4{v.x, v.y, v.z, 0.0f};
    return r.xyz();
}

Mat4 Mat4::transpose() const {
    Mat4 m;
    m.cols[0] = {cols[0].x, cols[1].x, cols[2].x, cols[3].x};
    m.cols[1] = {cols[0].y, cols[1].y, cols[2].y, cols[3].y};
    m.cols[2] = {cols[0].z, cols[1].z, cols[2].z, cols[3].z};
    m.cols[3] = {cols[0].w, cols[1].w, cols[2].w, cols[3].w};
    return m;
}

Mat4 Mat4::inverse() const {
    // Standard 4x4 Gauss-Jordan inverse in double precision for numerical stability.
    double a[4][8]{};
    for (int c = 0; c < 4; ++c) {
        a[0][c] = cols[c].x;
        a[1][c] = cols[c].y;
        a[2][c] = cols[c].z;
        a[3][c] = cols[c].w;
    }
    for (int r = 0; r < 4; ++r) {
        a[r][4 + r] = 1.0;
    }

    for (int col = 0; col < 4; ++col) {
        int pivot = col;
        double max_abs = std::abs(a[col][col]);
        for (int r = col + 1; r < 4; ++r) {
            if (std::abs(a[r][col]) > max_abs) {
                max_abs = std::abs(a[r][col]);
                pivot = r;
            }
        }
        if (max_abs < 1.0e-12) {
            return identity();
        }
        if (pivot != col) {
            for (int k = 0; k < 8; ++k) std::swap(a[col][k], a[pivot][k]);
        }
        double div = a[col][col];
        for (int k = 0; k < 8; ++k) a[col][k] /= div;
        for (int r = 0; r < 4; ++r) {
            if (r == col) continue;
            double factor = a[r][col];
            for (int k = 0; k < 8; ++k) a[r][k] -= factor * a[col][k];
        }
    }

    Mat4 inv;
    for (int c = 0; c < 4; ++c) {
        inv.cols[c] = {
            static_cast<float>(a[0][4 + c]),
            static_cast<float>(a[1][4 + c]),
            static_cast<float>(a[2][4 + c]),
            static_cast<float>(a[3][4 + c]),
        };
    }
    return inv;
}

std::optional<Ray> Ray::create(const Vec3& origin, const Vec3& direction) {
    float len_sq = direction.length_squared();
    if (!std::isfinite(len_sq) || len_sq <= 1.0e-12f) {
        return std::nullopt;
    }
    return Ray{origin, direction / std::sqrt(len_sq)};
}

std::optional<float> Ray::intersect_triangle(const Vec3& v0, const Vec3& v1, const Vec3& v2) const {
    constexpr float kEps = 1.0e-7f;
    Vec3 e1 = v1 - v0;
    Vec3 e2 = v2 - v0;
    Vec3 h = direction.cross(e2);
    float a = e1.dot(h);
    if (std::abs(a) < kEps) return std::nullopt;
    float f = 1.0f / a;
    Vec3 s = origin - v0;
    float u = f * s.dot(h);
    if (u < 0.0f || u > 1.0f) return std::nullopt;
    Vec3 q = s.cross(e1);
    float v = f * direction.dot(q);
    if (v < 0.0f || u + v > 1.0f) return std::nullopt;
    float t = f * e2.dot(q);
    if (t >= kEps) return t;
    return std::nullopt;
}

std::optional<float> Aabb::intersect_ray(const Ray& ray, float t_max) const {
    if (is_empty()) return std::nullopt;
    float tmin = 0.0f;
    float tmax = t_max;

    for (int axis = 0; axis < 3; ++axis) {
        float o = ray.origin[axis];
        float d = ray.direction[axis];
        float mn = min[axis];
        float mx = max[axis];

        if (std::abs(d) < 1.0e-8f) {
            if (o < mn || o > mx) return std::nullopt;
        } else {
            float inv_d = 1.0f / d;
            float t0 = (mn - o) * inv_d;
            float t1 = (mx - o) * inv_d;
            if (t0 > t1) std::swap(t0, t1);
            tmin = std::max(tmin, t0);
            tmax = std::min(tmax, t1);
            if (tmin > tmax) return std::nullopt;
        }
    }
    return tmin;
}

Aabb Aabb::transform(const Mat4& m) const {
    if (is_empty()) return empty();
    Vec3 c = center();
    Vec3 he = size() * 0.5f;
    Vec3 nc = m.transform_point3(c);
    Vec3 xc = m.cols[0].xyz().abs() * he.x;
    Vec3 yc = m.cols[1].xyz().abs() * he.y;
    Vec3 zc = m.cols[2].xyz().abs() * he.z;
    Vec3 ne = xc + yc + zc;
    return {nc - ne, nc + ne};
}

Frustum Frustum::from_view_proj(const Mat4& view_proj) {
    Mat4 m = view_proj.transpose();
    std::array<Vec4, 6> raw = {
        m.cols[3] + m.cols[0], // Left
        m.cols[3] - m.cols[0], // Right
        m.cols[3] + m.cols[1], // Bottom
        m.cols[3] - m.cols[1], // Top
        m.cols[2],             // Near: z >= 0 (Vulkan/DX12 [0,1] depth)
        m.cols[3] - m.cols[2], // Far:  z <= w
    };
    Frustum f{};
    for (size_t i = 0; i < 6; ++i) {
        float len = raw[i].xyz().length();
        f.planes[i] = (len > 1.0e-8f) ? (raw[i] / len) : raw[i];
    }
    return f;
}

bool Frustum::intersects_aabb(const Aabb& aabb) const {
    if (aabb.is_empty()) return false;
    for (const Vec4& p : planes) {
        Vec3 n = p.xyz();
        float px = (n.x >= 0.0f) ? aabb.max.x : aabb.min.x;
        float py = (n.y >= 0.0f) ? aabb.max.y : aabb.min.y;
        float pz = (n.z >= 0.0f) ? aabb.max.z : aabb.min.z;
        if (n.dot(Vec3{px, py, pz}) + p.w < 0.0f) return false;
    }
    return true;
}

std::optional<Plane> Plane::from_origin_normal(const Vec3& origin, const Vec3& normal) {
    float len_sq = normal.length_squared();
    if (!std::isfinite(len_sq) || len_sq <= 1.0e-12f) return std::nullopt;
    Vec3 n = normal / std::sqrt(len_sq);
    Vec3 ref_axis = (std::abs(n.y) < 0.99f) ? Vec3::unit_y() : Vec3::unit_z();
    Vec3 t = ref_axis.cross(n).normalized();
    return Plane{origin, n, t};
}

std::optional<Vec3> Plane::intersect_ray(const Ray& ray) const {
    float denom = normal.dot(ray.direction);
    if (std::abs(denom) < 1.0e-6f) return std::nullopt;
    float t = (origin - ray.origin).dot(normal) / denom;
    if (t >= 0.0f) return ray.at(t);
    return std::nullopt;
}

Mat4 Plane::to_matrix() const {
    Vec3 b = bitangent();
    return Mat4{
        Vec4{tangent, 0.0f},
        Vec4{normal, 0.0f},
        Vec4{b, 0.0f},
        Vec4{origin, 1.0f},
    };
}

} // namespace matcad
