#include "matcad/io.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <stdexcept>
#include <unordered_map>
#include <variant>

namespace matcad {

namespace {

// Minimal self-contained JSON parser for glTF 2.0 documents.
struct JsonValue;
using JsonObject = std::map<std::string, JsonValue>;
using JsonArray = std::vector<JsonValue>;

struct JsonValue {
    std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject> data = nullptr;

    bool is_object() const { return std::holds_alternative<JsonObject>(data); }
    bool is_array() const { return std::holds_alternative<JsonArray>(data); }
    bool is_number() const { return std::holds_alternative<double>(data); }
    bool is_string() const { return std::holds_alternative<std::string>(data); }

    const JsonObject& as_object() const { return std::get<JsonObject>(data); }
    const JsonArray& as_array() const { return std::get<JsonArray>(data); }
    double as_number() const { return std::get<double>(data); }
    const std::string& as_string() const { return std::get<std::string>(data); }

    const JsonValue* get(const std::string& key) const {
        if (!is_object()) return nullptr;
        const auto& obj = as_object();
        auto it = obj.find(key);
        return (it != obj.end()) ? &it->second : nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    JsonValue parse() {
        skip_ws();
        JsonValue v = parse_value();
        return v;
    }

private:
    void skip_ws() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) {
            ++i_;
        }
    }

    char peek() const { return i_ < s_.size() ? s_[i_] : '\0'; }

    JsonValue parse_value() {
        skip_ws();
        char c = peek();
        if (c == '{') return parse_object();
        if (c == '[') return parse_array();
        if (c == '"') return JsonValue{parse_string()};
        if (c == 't' && s_.compare(i_, 4, "true") == 0) { i_ += 4; return JsonValue{true}; }
        if (c == 'f' && s_.compare(i_, 5, "false") == 0) { i_ += 5; return JsonValue{false}; }
        if (c == 'n' && s_.compare(i_, 4, "null") == 0) { i_ += 4; return JsonValue{nullptr}; }
        if (c == '-' || (c >= '0' && c <= '9')) return JsonValue{parse_number()};
        throw std::runtime_error("Invalid JSON token in glTF");
    }

    std::string parse_string() {
        ++i_; // skip '"'
        std::string out;
        while (i_ < s_.size() && s_[i_] != '"') {
            if (s_[i_] == '\\' && i_ + 1 < s_.size()) {
                ++i_;
                char esc = s_[i_++];
                if (esc == 'n') out.push_back('\n');
                else if (esc == 't') out.push_back('\t');
                else if (esc == 'r') out.push_back('\r');
                else out.push_back(esc);
            } else {
                out.push_back(s_[i_++]);
            }
        }
        if (i_ >= s_.size()) throw std::runtime_error("Unterminated JSON string");
        ++i_; // skip '"'
        return out;
    }

    double parse_number() {
        size_t start = i_;
        if (s_[i_] == '-') ++i_;
        while (i_ < s_.size() && ((s_[i_] >= '0' && s_[i_] <= '9') || s_[i_] == '.' ||
                                  s_[i_] == 'e' || s_[i_] == 'E' || s_[i_] == '+' || s_[i_] == '-')) {
            ++i_;
        }
        return std::stod(s_.substr(start, i_ - start));
    }

    JsonValue parse_array() {
        ++i_; // '['
        JsonArray arr;
        skip_ws();
        if (peek() == ']') { ++i_; return JsonValue{std::move(arr)}; }
        while (true) {
            arr.push_back(parse_value());
            skip_ws();
            if (peek() == ',') { ++i_; continue; }
            if (peek() == ']') { ++i_; break; }
            throw std::runtime_error("Expected ',' or ']' in JSON array");
        }
        return JsonValue{std::move(arr)};
    }

    JsonValue parse_object() {
        ++i_; // '{'
        JsonObject obj;
        skip_ws();
        if (peek() == '}') { ++i_; return JsonValue{std::move(obj)}; }
        while (true) {
            skip_ws();
            if (peek() != '"') throw std::runtime_error("Expected string key in JSON object");
            std::string key = parse_string();
            skip_ws();
            if (peek() != ':') throw std::runtime_error("Expected ':' in JSON object");
            ++i_;
            obj.emplace(std::move(key), parse_value());
            skip_ws();
            if (peek() == ',') { ++i_; continue; }
            if (peek() == '}') { ++i_; break; }
            throw std::runtime_error("Expected ',' or '}' in JSON object");
        }
        return JsonValue{std::move(obj)};
    }

    const std::string& s_;
    size_t i_ = 0;
};

uint32_t read_u32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t read_u16_le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

float read_f32_le(const uint8_t* p) {
    uint32_t bits = read_u32_le(p);
    float val = 0.0f;
    std::memcpy(&val, &bits, sizeof(float));
    return val;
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

std::vector<uint8_t> decode_base64(const std::string& input) {
    static constexpr int kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
    };
    std::vector<uint8_t> out;
    int val = 0, valb = -8;
    for (unsigned char c : input) {
        if (c == '=') break;
        int d = (c < 128) ? kDec[c] : -1;
        if (d < 0) continue;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

struct GltfWelder {
    static constexpr float kScale = 100000.0f;
    struct Key {
        int64_t x, y, z;
        bool operator==(const Key& o) const = default;
    };
    struct KeyHash {
        size_t operator()(const Key& k) const noexcept {
            return std::hash<int64_t>{}(k.x) ^ (std::hash<int64_t>{}(k.y) << 1) ^ (std::hash<int64_t>{}(k.z) << 2);
        }
    };
    std::vector<Vec3> positions;
    std::unordered_map<Key, size_t, KeyHash> map;

    size_t insert(const Vec3& p) {
        Key k{
            static_cast<int64_t>(std::llround(p.x * kScale)),
            static_cast<int64_t>(std::llround(p.y * kScale)),
            static_cast<int64_t>(std::llround(p.z * kScale)),
        };
        if (auto it = map.find(k); it != map.end()) return it->second;
        size_t idx = positions.size();
        positions.push_back(p);
        map.emplace(k, idx);
        return idx;
    }
};

HalfEdgeMesh load_gltf_doc(const JsonValue& doc, const std::vector<std::vector<uint8_t>>& buffers) {
    const auto* meshes_v = doc.get("meshes");
    const auto* accessors_v = doc.get("accessors");
    const auto* views_v = doc.get("bufferViews");
    if (!meshes_v || !meshes_v->is_array() || !accessors_v || !views_v) {
        return HalfEdgeMesh{};
    }

    auto read_accessor_bytes = [&](size_t acc_idx, size_t& count, int& comp_type, size_t& stride) -> const uint8_t* {
        if (acc_idx >= accessors_v->as_array().size()) return nullptr;
        const auto& acc = accessors_v->as_array()[acc_idx];
        const auto* bv_idx_v = acc.get("bufferView");
        const auto* cnt_v = acc.get("count");
        const auto* ct_v = acc.get("componentType");
        if (!bv_idx_v || !cnt_v || !ct_v) return nullptr;
        size_t bv_idx = static_cast<size_t>(bv_idx_v->as_number());
        if (bv_idx >= views_v->as_array().size()) return nullptr;
        const auto& bv = views_v->as_array()[bv_idx];
        size_t buf_idx = bv.get("buffer") ? static_cast<size_t>(bv.get("buffer")->as_number()) : 0;
        if (buf_idx >= buffers.size()) return nullptr;
        size_t bv_off = bv.get("byteOffset") ? static_cast<size_t>(bv.get("byteOffset")->as_number()) : 0;
        size_t acc_off = acc.get("byteOffset") ? static_cast<size_t>(acc.get("byteOffset")->as_number()) : 0;
        stride = bv.get("byteStride") ? static_cast<size_t>(bv.get("byteStride")->as_number()) : 0;
        count = static_cast<size_t>(cnt_v->as_number());
        comp_type = static_cast<int>(ct_v->as_number());
        if (bv_off + acc_off >= buffers[buf_idx].size()) return nullptr;
        return buffers[buf_idx].data() + bv_off + acc_off;
    };

    GltfWelder welder;
    std::vector<std::vector<size_t>> faces;

    auto collect_mesh = [&](size_t mesh_idx, const Mat4& world) {
        if (mesh_idx >= meshes_v->as_array().size()) return;
        const auto& mesh_obj = meshes_v->as_array()[mesh_idx];
        const auto* prims = mesh_obj.get("primitives");
        if (!prims || !prims->is_array()) return;

        for (const auto& prim : prims->as_array()) {
            int mode = prim.get("mode") ? static_cast<int>(prim.get("mode")->as_number()) : 4;
            if (mode != 4) continue;
            const auto* attrs = prim.get("attributes");
            if (!attrs) continue;
            const auto* pos_acc_v = attrs->get("POSITION");
            if (!pos_acc_v) continue;

            size_t pos_count = 0, pos_stride = 0;
            int pos_ct = 0;
            const uint8_t* pos_ptr = read_accessor_bytes(
                static_cast<size_t>(pos_acc_v->as_number()), pos_count, pos_ct, pos_stride);
            if (!pos_ptr || pos_ct != 5126) continue;
            if (pos_stride == 0) pos_stride = 12;

            std::vector<size_t> local_verts;
            local_verts.reserve(pos_count);
            for (size_t i = 0; i < pos_count; ++i) {
                const uint8_t* p = pos_ptr + i * pos_stride;
                Vec3 v{read_f32_le(p), read_f32_le(p + 4), read_f32_le(p + 8)};
                local_verts.push_back(welder.insert(world.transform_point3(v)));
            }

            if (const auto* idx_acc_v = prim.get("indices")) {
                size_t idx_count = 0, idx_stride = 0;
                int idx_ct = 0;
                const uint8_t* idx_ptr = read_accessor_bytes(
                    static_cast<size_t>(idx_acc_v->as_number()), idx_count, idx_ct, idx_stride);
                if (!idx_ptr) continue;
                size_t elem_size = (idx_ct == 5125) ? 4 : ((idx_ct == 5123) ? 2 : 1);
                if (idx_stride == 0) idx_stride = elem_size;
                auto read_idx = [&](size_t k) -> size_t {
                    const uint8_t* p = idx_ptr + k * idx_stride;
                    if (idx_ct == 5125) return read_u32_le(p);
                    if (idx_ct == 5123) return read_u16_le(p);
                    return p[0];
                };
                for (size_t t = 0; t + 2 < idx_count; t += 3) {
                    size_t i0 = read_idx(t), i1 = read_idx(t + 1), i2 = read_idx(t + 2);
                    if (i0 < local_verts.size() && i1 < local_verts.size() && i2 < local_verts.size()) {
                        size_t a = local_verts[i0], b = local_verts[i1], c = local_verts[i2];
                        if (a != b && b != c && c != a) faces.push_back({a, b, c});
                    }
                }
            } else {
                for (size_t t = 0; t + 2 < local_verts.size(); t += 3) {
                    size_t a = local_verts[t], b = local_verts[t + 1], c = local_verts[t + 2];
                    if (a != b && b != c && c != a) faces.push_back({a, b, c});
                }
            }
        }
    };

    const auto* nodes_v = doc.get("nodes");
    std::function<void(size_t, const Mat4&)> walk_node = [&](size_t node_idx, const Mat4& parent) {
        if (!nodes_v || !nodes_v->is_array() || node_idx >= nodes_v->as_array().size()) return;
        const auto& node = nodes_v->as_array()[node_idx];
        Mat4 local = Mat4::identity();
        if (const auto* mat_v = node.get("matrix"); mat_v && mat_v->is_array() && mat_v->as_array().size() == 16) {
            const auto& arr = mat_v->as_array();
            for (int c = 0; c < 4; ++c) {
                local.cols[c] = {
                    static_cast<float>(arr[c * 4 + 0].as_number()),
                    static_cast<float>(arr[c * 4 + 1].as_number()),
                    static_cast<float>(arr[c * 4 + 2].as_number()),
                    static_cast<float>(arr[c * 4 + 3].as_number()),
                };
            }
        } else {
            Vec3 t = Vec3::zero(), s = Vec3::one();
            Quat r = Quat::identity();
            if (const auto* tv = node.get("translation"); tv && tv->is_array() && tv->as_array().size() == 3) {
                t = {static_cast<float>(tv->as_array()[0].as_number()),
                     static_cast<float>(tv->as_array()[1].as_number()),
                     static_cast<float>(tv->as_array()[2].as_number())};
            }
            if (const auto* rv = node.get("rotation"); rv && rv->is_array() && rv->as_array().size() == 4) {
                r = {static_cast<float>(rv->as_array()[0].as_number()),
                     static_cast<float>(rv->as_array()[1].as_number()),
                     static_cast<float>(rv->as_array()[2].as_number()),
                     static_cast<float>(rv->as_array()[3].as_number())};
            }
            if (const auto* sv = node.get("scale"); sv && sv->is_array() && sv->as_array().size() == 3) {
                s = {static_cast<float>(sv->as_array()[0].as_number()),
                     static_cast<float>(sv->as_array()[1].as_number()),
                     static_cast<float>(sv->as_array()[2].as_number())};
            }
            local = Mat4::from_scale_rotation_translation(s, r, t);
        }
        Mat4 world = parent * local;
        if (const auto* m_v = node.get("mesh")) {
            collect_mesh(static_cast<size_t>(m_v->as_number()), world);
        }
        if (const auto* ch = node.get("children"); ch && ch->is_array()) {
            for (const auto& cid : ch->as_array()) {
                walk_node(static_cast<size_t>(cid.as_number()), world);
            }
        }
    };

    const auto* scenes_v = doc.get("scenes");
    if (scenes_v && scenes_v->is_array() && !scenes_v->as_array().empty()) {
        size_t sc_idx = doc.get("scene") ? static_cast<size_t>(doc.get("scene")->as_number()) : 0;
        if (sc_idx >= scenes_v->as_array().size()) sc_idx = 0;
        if (const auto* root_nodes = scenes_v->as_array()[sc_idx].get("nodes"); root_nodes && root_nodes->is_array()) {
            for (const auto& nid : root_nodes->as_array()) {
                walk_node(static_cast<size_t>(nid.as_number()), Mat4::identity());
            }
        }
    } else {
        for (size_t i = 0; i < meshes_v->as_array().size(); ++i) {
            collect_mesh(i, Mat4::identity());
        }
    }

    HalfEdgeMesh mesh = HalfEdgeMesh::from_indexed_faces_lenient(welder.positions, faces);
    if (auto err = mesh.validate()) {
        throw std::runtime_error("glTF mesh validation failed: " + *err);
    }
    return mesh;
}

} // namespace

HalfEdgeMesh import_glb_bytes(const std::vector<uint8_t>& bytes) {
    if (bytes.size() < 20) throw std::runtime_error("GLB buffer too short");
    uint32_t magic = read_u32_le(bytes.data());
    if (magic != 0x46546C67u) {
        // Might be plain JSON .gltf embedded in bytes.
        std::string json_str(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        JsonValue doc = JsonParser(json_str).parse();
        std::vector<std::vector<uint8_t>> buffers;
        if (const auto* bufs = doc.get("buffers"); bufs && bufs->is_array()) {
            for (const auto& b : bufs->as_array()) {
                std::vector<uint8_t> data;
                if (const auto* uri = b.get("uri"); uri && uri->is_string()) {
                    const auto& u = uri->as_string();
                    auto comma = u.find(',');
                    if (u.rfind("data:", 0) == 0 && comma != std::string::npos) {
                        data = decode_base64(u.substr(comma + 1));
                    }
                }
                buffers.push_back(std::move(data));
            }
        }
        return load_gltf_doc(doc, buffers);
    }

    size_t offset = 12;
    std::string json_chunk;
    std::vector<uint8_t> bin_chunk;
    while (offset + 8 <= bytes.size()) {
        uint32_t chunk_len = read_u32_le(bytes.data() + offset);
        uint32_t chunk_type = read_u32_le(bytes.data() + offset + 4);
        offset += 8;
        if (offset + chunk_len > bytes.size()) break;
        if (chunk_type == 0x4E4F534Au) {
            json_chunk.assign(reinterpret_cast<const char*>(bytes.data() + offset), chunk_len);
        } else if (chunk_type == 0x004E4942u) {
            bin_chunk.assign(bytes.data() + offset, bytes.data() + offset + chunk_len);
        }
        offset += chunk_len;
    }

    if (json_chunk.empty()) throw std::runtime_error("GLB missing JSON chunk");
    JsonValue doc = JsonParser(json_chunk).parse();
    std::vector<std::vector<uint8_t>> buffers;
    buffers.push_back(std::move(bin_chunk));
    return load_gltf_doc(doc, buffers);
}

HalfEdgeMesh import_gltf_file(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw std::runtime_error("Failed to open glTF file: " + path.string());
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                               std::istreambuf_iterator<char>());
    if (bytes.size() >= 4 && read_u32_le(bytes.data()) == 0x46546C67u) {
        return import_glb_bytes(bytes);
    }

    std::string json_str(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    JsonValue doc = JsonParser(json_str).parse();
    std::vector<std::vector<uint8_t>> buffers;
    auto base_dir = path.parent_path();
    if (const auto* bufs = doc.get("buffers"); bufs && bufs->is_array()) {
        for (const auto& b : bufs->as_array()) {
            std::vector<uint8_t> data;
            if (const auto* uri = b.get("uri"); uri && uri->is_string()) {
                const auto& u = uri->as_string();
                auto comma = u.find(',');
                if (u.rfind("data:", 0) == 0 && comma != std::string::npos) {
                    data = decode_base64(u.substr(comma + 1));
                } else {
                    std::ifstream bf(base_dir / u, std::ios::binary);
                    if (bf) {
                        data.assign((std::istreambuf_iterator<char>(bf)),
                                    std::istreambuf_iterator<char>());
                    }
                }
            }
            buffers.push_back(std::move(data));
        }
    }
    return load_gltf_doc(doc, buffers);
}

std::vector<uint8_t> export_glb_bytes(const HalfEdgeMesh& mesh) {
    RenderMeshData data = mesh.triangulate();
    size_t vert_count = data.positions.size();
    size_t idx_count = data.indices.size();

    std::array<float, 3> min_p = {std::numeric_limits<float>::infinity(),
                                  std::numeric_limits<float>::infinity(),
                                  std::numeric_limits<float>::infinity()};
    std::array<float, 3> max_p = {-std::numeric_limits<float>::infinity(),
                                  -std::numeric_limits<float>::infinity(),
                                  -std::numeric_limits<float>::infinity()};
    if (vert_count == 0) {
        min_p = {0.0f, 0.0f, 0.0f};
        max_p = {0.0f, 0.0f, 0.0f};
    } else {
        for (const auto& p : data.positions) {
            for (int a = 0; a < 3; ++a) {
                min_p[a] = std::min(min_p[a], p[a]);
                max_p[a] = std::max(max_p[a], p[a]);
            }
        }
    }

    size_t pos_byte_len = vert_count * 12;
    size_t norm_byte_offset = pos_byte_len;
    size_t norm_byte_len = vert_count * 12;
    size_t idx_byte_offset = norm_byte_offset + norm_byte_len;
    size_t idx_byte_len = idx_count * 4;

    std::vector<uint8_t> bin;
    bin.reserve(idx_byte_offset + idx_byte_len + 4);
    for (const auto& p : data.positions) {
        write_f32_le(bin, p[0]);
        write_f32_le(bin, p[1]);
        write_f32_le(bin, p[2]);
    }
    for (const auto& n : data.normals) {
        write_f32_le(bin, n[0]);
        write_f32_le(bin, n[1]);
        write_f32_le(bin, n[2]);
    }
    for (uint32_t i : data.indices) {
        write_u32_le(bin, i);
    }
    while (bin.size() % 4 != 0) bin.push_back(0);

    std::ostringstream j;
    j << "{\"asset\":{\"version\":\"2.0\",\"generator\":\"MatCAD\"},"
      << "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],"
      << "\"nodes\":[{\"mesh\":0,\"name\":\"MatCADMesh\"}],"
      << "\"meshes\":[{\"name\":\"MatCADMesh\",\"primitives\":[{\"attributes\":{\"POSITION\":0,\"NORMAL\":1},\"indices\":2,\"mode\":4}]}],"
      << "\"buffers\":[{\"byteLength\":" << bin.size() << "}],"
      << "\"bufferViews\":["
      << "{\"buffer\":0,\"byteOffset\":0,\"byteLength\":" << pos_byte_len << ",\"target\":34962},"
      << "{\"buffer\":0,\"byteOffset\":" << norm_byte_offset << ",\"byteLength\":" << norm_byte_len << ",\"target\":34962},"
      << "{\"buffer\":0,\"byteOffset\":" << idx_byte_offset << ",\"byteLength\":" << idx_byte_len << ",\"target\":34963}],"
      << "\"accessors\":["
      << "{\"bufferView\":0,\"componentType\":5126,\"count\":" << vert_count << ",\"type\":\"VEC3\","
      << "\"min\":[" << min_p[0] << "," << min_p[1] << "," << min_p[2] << "],"
      << "\"max\":[" << max_p[0] << "," << max_p[1] << "," << max_p[2] << "]},"
      << "{\"bufferView\":1,\"componentType\":5126,\"count\":" << vert_count << ",\"type\":\"VEC3\"},"
      << "{\"bufferView\":2,\"componentType\":5125,\"count\":" << idx_count << ",\"type\":\"SCALAR\"}]}";

    std::string json_str = j.str();
    while (json_str.size() % 4 != 0) json_str.push_back(' ');

    size_t total_len = 12 + 8 + json_str.size() + 8 + bin.size();
    std::vector<uint8_t> out;
    out.reserve(total_len);
    write_u32_le(out, 0x46546C67u);
    write_u32_le(out, 2u);
    write_u32_le(out, static_cast<uint32_t>(total_len));
    write_u32_le(out, static_cast<uint32_t>(json_str.size()));
    write_u32_le(out, 0x4E4F534Au);
    out.insert(out.end(), json_str.begin(), json_str.end());
    write_u32_le(out, static_cast<uint32_t>(bin.size()));
    write_u32_le(out, 0x004E4942u);
    out.insert(out.end(), bin.begin(), bin.end());
    return out;
}

} // namespace matcad
