#include "matcad/io.hpp"

#include <exception>

namespace matcad {

AsyncMeshLoader::AsyncMeshLoader() {
    worker_ = std::thread([this]() { worker_loop(); });
}

AsyncMeshLoader::~AsyncMeshLoader() {
    {
        std::lock_guard<std::mutex> lock(job_mtx_);
        stop_ = true;
    }
    job_cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
}

uint64_t AsyncMeshLoader::enqueue_import(const std::filesystem::path& path) {
    uint64_t id = next_id_.fetch_add(1);
    pending_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(job_mtx_);
        jobs_.push(Job{id, false, path, HalfEdgeMesh{}});
    }
    job_cv_.notify_one();
    return id;
}

uint64_t AsyncMeshLoader::enqueue_export(const std::filesystem::path& path, HalfEdgeMesh mesh) {
    uint64_t id = next_id_.fetch_add(1);
    pending_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(job_mtx_);
        jobs_.push(Job{id, true, path, std::move(mesh)});
    }
    job_cv_.notify_one();
    return id;
}

std::vector<MeshImportEvent> AsyncMeshLoader::poll_imports() {
    std::lock_guard<std::mutex> lock(out_mtx_);
    std::vector<MeshImportEvent> out;
    out.swap(import_events_);
    return out;
}

std::vector<MeshExportEvent> AsyncMeshLoader::poll_exports() {
    std::lock_guard<std::mutex> lock(out_mtx_);
    std::vector<MeshExportEvent> out;
    out.swap(export_events_);
    return out;
}

void AsyncMeshLoader::worker_loop() {
    while (true) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(job_mtx_);
            job_cv_.wait(lock, [this]() { return stop_ || !jobs_.empty(); });
            if (stop_ && jobs_.empty()) return;
            job = std::move(jobs_.front());
            jobs_.pop();
        }

        if (!job.is_export) {
            MeshImportEvent evt;
            evt.job_id = job.id;
            evt.path = job.path;
            try {
                evt.mesh = import_mesh_file(job.path);
            } catch (const std::exception& e) {
                evt.error = e.what();
            }
            {
                std::lock_guard<std::mutex> lock(out_mtx_);
                import_events_.push_back(std::move(evt));
            }
        } else {
            MeshExportEvent evt;
            evt.job_id = job.id;
            evt.path = job.path;
            try {
                export_mesh_file(job.path, job.mesh);
                evt.ok = true;
            } catch (const std::exception& e) {
                evt.ok = false;
                evt.error = e.what();
            }
            {
                std::lock_guard<std::mutex> lock(out_mtx_);
                export_events_.push_back(std::move(evt));
            }
        }
        pending_.fetch_sub(1);
    }
}

} // namespace matcad
