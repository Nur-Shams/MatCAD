#pragma once

#include "matcad/mesh.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace matcad {

enum class MeshFormat {
    Obj,
    Stl,
    Gltf,
    Glb,
};

std::optional<MeshFormat> mesh_format_from_path(const std::filesystem::path& path);
const char* mesh_format_extension(MeshFormat fmt);

// Wavefront OBJ (n-gon native)
HalfEdgeMesh import_obj_str(const std::string& source);
std::string export_obj_str(const HalfEdgeMesh& mesh);

// Binary and ASCII STL (spatial vertex welding)
HalfEdgeMesh import_stl_bytes(const std::vector<uint8_t>& bytes);
std::vector<uint8_t> export_stl_bytes(const HalfEdgeMesh& mesh);

// glTF 2.0 (.gltf / .glb)
HalfEdgeMesh import_gltf_file(const std::filesystem::path& path);
HalfEdgeMesh import_glb_bytes(const std::vector<uint8_t>& bytes);
std::vector<uint8_t> export_glb_bytes(const HalfEdgeMesh& mesh);

// Unified disk file helpers
HalfEdgeMesh import_mesh_file(const std::filesystem::path& path);
void export_mesh_file(const std::filesystem::path& path, const HalfEdgeMesh& mesh);

struct MeshImportEvent {
    uint64_t job_id = 0;
    std::filesystem::path path;
    std::optional<HalfEdgeMesh> mesh;
    std::string error;
};

struct MeshExportEvent {
    uint64_t job_id = 0;
    std::filesystem::path path;
    bool ok = false;
    std::string error;
};

/// Non-blocking background C++ thread-pool loader/exporter for OBJ/STL/glTF/GLB.
class AsyncMeshLoader {
public:
    AsyncMeshLoader();
    ~AsyncMeshLoader();

    AsyncMeshLoader(const AsyncMeshLoader&) = delete;
    AsyncMeshLoader& operator=(const AsyncMeshLoader&) = delete;

    uint64_t enqueue_import(const std::filesystem::path& path);
    uint64_t enqueue_export(const std::filesystem::path& path, HalfEdgeMesh mesh);

    std::vector<MeshImportEvent> poll_imports();
    std::vector<MeshExportEvent> poll_exports();
    size_t pending_count() const noexcept { return pending_.load(); }

private:
    struct Job {
        uint64_t id = 0;
        bool is_export = false;
        std::filesystem::path path;
        HalfEdgeMesh mesh;
    };

    void worker_loop();

    std::mutex job_mtx_;
    std::condition_variable job_cv_;
    std::queue<Job> jobs_;
    bool stop_ = false;

    std::mutex out_mtx_;
    std::vector<MeshImportEvent> import_events_;
    std::vector<MeshExportEvent> export_events_;

    std::atomic<uint64_t> next_id_{1};
    std::atomic<size_t> pending_{0};
    std::thread worker_;
};

} // namespace matcad
