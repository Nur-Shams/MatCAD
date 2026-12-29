#include "matcad/io.hpp"

#include <cmath>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace matcad {

namespace {

constexpr float kWeldScale = 100000.0f;

struct QuantKey {
    int64_t x, y, z;
    bool operator==(const QuantKey& o) const = default;
};

struct QuantKeyHash {
    size_t operator()(const QuantKey& k) const noexcept {
        size_t h1 = std::hash<int64_t>{}(k.x);
        size_t h2 = std::hash<int64_t>{}(k.y);
        size_t h3 = std::hash<int64_t>{}(k.z);
        return h1 ^ (h2 * 0x9e3779b97f4a7c15ull + 0x9e3779b9 + (h1 << 6) + (h1 >> 2)) ^ (h3 << 1);
    }
};

class VertexWelder {
public:
    explicit VertexWelder(size_t cap) {
        positions_.reserve(cap);
        map_.reserve(cap);
    }

    size_t insert(const Vec3& p) {
        QuantKey key{
            static_cast<int64_t>(std::llround(p.x * kWeldScale)),
            static_cast<int64_t>(std::llround(p.y * kWeldScale)),
            static_cast<int64_t>(std::llround(p.z * kWeldScale)),
        };
        if (auto it = map_.find(key); it != map_.end()) {
            return it->second;
        }
        size_t idx = positions_.size();
        positions_.push_back(p);
        map_.emplace(key, idx);
        return idx;
    }

    std::vector<Vec3> take_positions() { return std::move(positions_); }

private:
    std::vector<Vec3> positions_;
    std::unordered_map<QuantKey, size_t, QuantKeyHash> map_;
};

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

float read_f32_le(const uint8_t* p) {
    uint32_t bits = read_u32_le(p);
    float val = 0.0f;
    std::memcpy(&val, &bits, sizeof(float));
    return val;
}

Vec3 read_vec3_le(const uint8_t* p) {
    return {read_f32_le(p), read_f32_le(p + 4), read_f32_le(p + 8)};
}

void write_u16_le(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

void write_u32_le(std::vector<uint8_t>& out, uint32_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

void write_f32_le(std::vector<uint8_t>& out, float v) {
    uint32_t bits = 0;
    std::memcpy(&bits, &v, sizeof(float));
    write_u32_le(out, bits);
}

void write_vec3_le(std::vector<uint8_t>& out, const Vec3& v) {
    write_f32_le(out, v.x);
    write_f32_le(out, v.y);
    write_f32_le(out, v.z);
}

bool is_binary_stl(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < 84) return false;
    uint32_t count = read_u32_le(bytes.data() + 80);
    size_t expected = 84ull + static_cast<size_t>(count) * 50ull;
    if (expected == bytes.size()) return true;
    return !(bytes.size() >= 5 && std::memcmp(bytes.data(), "solid", 5) == 0);
}

HalfEdgeMesh import_binary_stl(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < 84) throw std::runtime_error("Binary STL shorter than 84-byte header");
    size_t count = read_u32_le(bytes.data() + 80);
    size_t required = 84ull + count * 50ull;
    if (bytes.size() < required) {
        throw std::runtime_error("Binary STL truncated");
    }

    VertexWelder welder(count / 2 + 16);
    std::vector<std::vector<size_t>> faces;
    faces.reserve(count);

    for (size_t t = 0; t < count; ++t) {
        const uint8_t* ptr = bytes.data() + 84 + t * 50;
        Vec3 v0 = read_vec3_le(ptr + 12);
        Vec3 v1 = read_vec3_le(ptr + 24);
        Vec3 v2 = read_vec3_le(ptr + 36);
        size_t i0 = welder.insert(v0);
        size_t i1 = welder.insert(v1);
        size_t i2 = welder.insert(v2);
        if (i0 != i1 && i1 != i2 && i2 != i0) {
            faces.push_back({i0, i1, i2});
        }
    }

    HalfEdgeMesh mesh = HalfEdgeMesh::from_indexed_faces_lenient(welder.take_positions(), faces);
    if (auto err = mesh.validate()) {
        throw std::runtime_error("Binary STL validation failed: " + *err);
    }
    return mesh;
}

HalfEdgeMesh import_ascii_stl(const std::string& text) {
    VertexWelder welder(256);
    std::vector<std::vector<size_t>> faces;
    std::vector<size_t> cur;
    cur.reserve(3);

    std::istringstream iss(text);
    std::string line;
    size_t line_no = 0;
    while (std::getline(iss, line)) {
        ++line_no;
        size_t first = line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) continue;
        std::string trimmed = line.substr(first);
        if (trimmed.rfind("vertex", 0) == 0) {
            std::istringstream ls(trimmed.substr(6));
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (!(ls >> x >> y >> z)) {
                throw std::runtime_error("ASCII STL parse error on line " + std::to_string(line_no));
            }
            cur.push_back(welder.insert({x, y, z}));
            if (cur.size() == 3) {
                if (cur[0] != cur[1] && cur[1] != cur[2] && cur[2] != cur[0]) {
                    faces.push_back({cur[0], cur[1], cur[2]});
                }
                cur.clear();
            }
        }
    }

    HalfEdgeMesh mesh = HalfEdgeMesh::from_indexed_faces_lenient(welder.take_positions(), faces);
    if (auto err = mesh.validate()) {
        throw std::runtime_error("ASCII STL validation failed: " + *err);
    }
    return mesh;
}

} // namespace

HalfEdgeMesh import_stl_bytes(const std::vector<uint8_t>& bytes) {
    if (is_binary_stl(bytes)) {
        return import_binary_stl(bytes);
    }
    std::string text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return import_ascii_stl(text);
}

std::vector<uint8_t> export_stl_bytes(const HalfEdgeMesh& mesh) {
    RenderMeshData data = mesh.triangulate();
    size_t tri_count = data.indices.size() / 3;

    std::vector<uint8_t> out;
    out.reserve(84 + tri_count * 50);

    std::array<uint8_t, 80> header{};
    const char* banner = "Exported by MatCAD";
    std::memcpy(header.data(), banner, std::strlen(banner));
    out.insert(out.end(), header.begin(), header.end());
    write_u32_le(out, static_cast<uint32_t>(tri_count));

    for (size_t ti = 0; ti < tri_count; ++ti) {
        Vec3 v0 = Vec3::from_array(data.positions[data.indices[ti * 3 + 0]]);
        Vec3 v1 = Vec3::from_array(data.positions[data.indices[ti * 3 + 1]]);
        Vec3 v2 = Vec3::from_array(data.positions[data.indices[ti * 3 + 2]]);
        Vec3 n = (v1 - v0).cross(v2 - v0).normalize_or_zero();
        write_vec3_le(out, n);
        write_vec3_le(out, v0);
        write_vec3_le(out, v1);
        write_vec3_le(out, v2);
        write_u16_le(out, 0);
    }
    return out;
}

} // namespace matcad
