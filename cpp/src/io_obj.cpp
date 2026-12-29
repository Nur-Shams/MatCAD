#include "matcad/io.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace matcad {

std::optional<MeshFormat> mesh_format_from_path(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    if (!ext.empty() && ext[0] == '.') ext.erase(ext.begin());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    if (ext == "obj") return MeshFormat::Obj;
    if (ext == "stl") return MeshFormat::Stl;
    if (ext == "gltf") return MeshFormat::Gltf;
    if (ext == "glb") return MeshFormat::Glb;
    return std::nullopt;
}

const char* mesh_format_extension(MeshFormat fmt) {
    switch (fmt) {
        case MeshFormat::Obj: return "obj";
        case MeshFormat::Stl: return "stl";
        case MeshFormat::Gltf: return "gltf";
        case MeshFormat::Glb: return "glb";
    }
    return "obj";
}

HalfEdgeMesh import_obj_str(const std::string& source) {
    std::vector<Vec3> positions;
    std::vector<std::vector<size_t>> faces;
    std::istringstream iss(source);
    std::string raw_line;
    size_t line_no = 0;

    while (std::getline(iss, raw_line)) {
        ++line_no;
        size_t first = raw_line.find_first_not_of(" \t\r\n");
        if (first == std::string::npos || raw_line[first] == '#') continue;

        std::istringstream ls(raw_line.substr(first));
        std::string tag;
        ls >> tag;
        if (tag == "v") {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (!(ls >> x >> y >> z)) {
                throw std::runtime_error("OBJ parse error on line " + std::to_string(line_no) + ": invalid vertex");
            }
            positions.push_back({x, y, z});
        } else if (tag == "f") {
            std::vector<size_t> fverts;
            std::string tok;
            while (ls >> tok) {
                auto slash = tok.find('/');
                std::string idx_str = (slash == std::string::npos) ? tok : tok.substr(0, slash);
                long long raw_idx = 0;
                try {
                    raw_idx = std::stoll(idx_str);
                } catch (...) {
                    throw std::runtime_error("OBJ parse error on line " + std::to_string(line_no) +
                                             ": invalid face index '" + tok + "'");
                }
                if (raw_idx == 0) {
                    throw std::runtime_error("OBJ parse error on line " + std::to_string(line_no) +
                                             ": face index cannot be 0");
                }
                size_t resolved = 0;
                if (raw_idx > 0) {
                    resolved = static_cast<size_t>(raw_idx - 1);
                } else {
                    long long p = static_cast<long long>(positions.size()) + raw_idx;
                    resolved = p < 0 ? positions.size() : static_cast<size_t>(p);
                }
                if (resolved >= positions.size()) {
                    throw std::runtime_error("OBJ parse error on line " + std::to_string(line_no) +
                                             ": vertex index out of range");
                }
                fverts.push_back(resolved);
            }
            if (fverts.size() >= 3) {
                faces.push_back(std::move(fverts));
            }
        }
    }

    HalfEdgeMesh mesh = HalfEdgeMesh::from_indexed_faces_lenient(positions, faces);
    if (auto err = mesh.validate()) {
        throw std::runtime_error("OBJ mesh validation failed: " + *err);
    }
    return mesh;
}

std::string export_obj_str(const HalfEdgeMesh& mesh) {
    std::ostringstream oss;
    oss << "# Exported by MatCAD\n";
    std::unordered_map<VertexId, size_t> index_map;
    index_map.reserve(mesh.vertices.size());

    size_t idx = 1;
    mesh.vertices.for_each([&](VertexId vid, const Vertex& v) {
        index_map.emplace(vid, idx++);
        oss << "v " << v.position.x << ' ' << v.position.y << ' ' << v.position.z << '\n';
    });

    mesh.faces.for_each([&](FaceId fid, const Face&) {
        auto verts = mesh.face_vertices(fid);
        if (verts.size() < 3) return;
        oss << 'f';
        for (VertexId vid : verts) {
            if (auto it = index_map.find(vid); it != index_map.end()) {
                oss << ' ' << it->second;
            }
        }
        oss << '\n';
    });

    return oss.str();
}

HalfEdgeMesh import_mesh_file(const std::filesystem::path& path) {
    auto fmt = mesh_format_from_path(path);
    if (!fmt) {
        throw std::runtime_error("Unsupported mesh format: " + path.string());
    }
    switch (*fmt) {
        case MeshFormat::Obj: {
            std::ifstream f(path, std::ios::binary);
            if (!f) throw std::runtime_error("Failed to open OBJ file: " + path.string());
            std::ostringstream ss;
            ss << f.rdbuf();
            return import_obj_str(ss.str());
        }
        case MeshFormat::Stl: {
            std::ifstream f(path, std::ios::binary);
            if (!f) throw std::runtime_error("Failed to open STL file: " + path.string());
            std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                       std::istreambuf_iterator<char>());
            return import_stl_bytes(bytes);
        }
        case MeshFormat::Gltf:
        case MeshFormat::Glb:
            return import_gltf_file(path);
    }
    throw std::runtime_error("Unsupported mesh format");
}

void export_mesh_file(const std::filesystem::path& path, const HalfEdgeMesh& mesh) {
    auto fmt = mesh_format_from_path(path);
    if (!fmt) {
        throw std::runtime_error("Unsupported mesh format: " + path.string());
    }
    switch (*fmt) {
        case MeshFormat::Obj: {
            std::string text = export_obj_str(mesh);
            std::ofstream f(path, std::ios::binary);
            if (!f) throw std::runtime_error("Failed to write OBJ file: " + path.string());
            f.write(text.data(), static_cast<std::streamsize>(text.size()));
            break;
        }
        case MeshFormat::Stl: {
            auto bytes = export_stl_bytes(mesh);
            std::ofstream f(path, std::ios::binary);
            if (!f) throw std::runtime_error("Failed to write STL file: " + path.string());
            f.write(reinterpret_cast<const char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size()));
            break;
        }
        case MeshFormat::Glb:
        case MeshFormat::Gltf: {
            auto bytes = export_glb_bytes(mesh);
            std::ofstream f(path, std::ios::binary);
            if (!f) throw std::runtime_error("Failed to write GLB file: " + path.string());
            f.write(reinterpret_cast<const char*>(bytes.data()),
                    static_cast<std::streamsize>(bytes.size()));
            break;
        }
    }
}

} // namespace matcad
