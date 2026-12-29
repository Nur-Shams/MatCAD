#include "matcad/bvh.hpp"
#include "matcad/io.hpp"
#include "matcad/ops.hpp"
#include "matcad/scene.hpp"
#include "matcad/viewport_renderer.hpp"

#include <chrono>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>

using namespace matcad;

int main(int argc, char** argv) {
    ScenePreset preset = ScenePreset::StudioShowcase;
    GraphicsBackend backend = GraphicsBackend::Vulkan;
    std::filesystem::path screenshot_path;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--preset" && i + 1 < argc) {
            std::string p = argv[++i];
            if (p == "cube") preset = ScenePreset::StarterCube;
            else if (p == "100x") preset = ScenePreset::InstancedGrid100;
            else if (p == "1m") preset = ScenePreset::StressTest1M;
            else if (p == "10m") preset = ScenePreset::StressTest10M;
            else preset = ScenePreset::StudioShowcase;
        } else if (arg == "--backend" && i + 1 < argc) {
            std::string b = argv[++i];
            if (b == "dx12" || b == "directx12") backend = GraphicsBackend::DirectX12;
            else if (b == "auto") backend = GraphicsBackend::Auto;
            else backend = GraphicsBackend::Vulkan;
        } else if (arg == "--screenshot" && i + 1 < argc) {
            screenshot_path = argv[++i];
        }
    }

    std::cout << "=== MatCAD C++20 / Vulkan / DirectX 12 Headless Benchmark ===\n";
    std::cout << "Preset: " << scene_preset_label(preset) << "\n";

    auto t_scene = std::chrono::steady_clock::now();
    Scene scene = Scene::from_preset(preset);
    float scene_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t_scene).count();
    scene.meshes.for_each([](MeshId, const HalfEdgeMesh& m) {
        if (auto err = m.validate()) {
            throw std::runtime_error("Mesh invariant failed: " + *err);
        }
    });
    std::cout << "Scene built & validated: " << scene.meshes.size() << " unique mesh(es), "
              << scene.instances.size() << " instance(s), "
              << scene.total_visible_triangles() << " total triangles (" << scene_ms << " ms)\n";

    auto t_bvh = std::chrono::steady_clock::now();
    std::unordered_map<MeshId, std::pair<LinearBvh, std::vector<FaceId>>> blas_map;
    scene.meshes.for_each([&](MeshId id, const HalfEdgeMesh& m) {
        auto rd = m.triangulate();
        blas_map.emplace(id, std::make_pair(LinearBvh::from_indexed(rd.positions, rd.indices),
                                            std::move(rd.triangle_faces)));
    });
    auto [tlas, id_map] = scene.build_tlas();
    float bvh_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t_bvh).count();
    std::cout << "BLAS + TLAS built in " << bvh_ms << " ms\n";

    const float aspect = 1280.0f / 720.0f;
    std::vector<RayHit> cands;
    auto t_pick = std::chrono::steady_clock::now();
    size_t hits = 0;
    const size_t pick_count = 500;
    for (size_t i = 0; i < pick_count; ++i) {
        float u = (static_cast<float>(i % 25) / 24.0f) * 1.4f - 0.7f;
        float v = (static_cast<float>(i / 25) / 19.0f) * 1.4f - 0.7f;
        if (auto ray = scene.camera.screen_ray(u, v, aspect)) {
            tlas.intersect_ray_candidates(*ray, 4000.0f, cands);
            float closest = 4000.0f;
            bool got = false;
            for (const auto& c : cands) {
                if (c.t >= closest) break;
                InstanceId inst_id = id_map[c.prim_id];
                const auto& inst = scene.instances[inst_id];
                const auto& [blas, tf] = blas_map.at(inst.mesh);
                if (auto h = pick_instance_blas(*ray, inst_id, inst.mesh, scene.meshes[inst.mesh],
                                                inst.transform.to_matrix(), blas, tf, closest)) {
                    closest = h->t;
                    got = true;
                }
            }
            if (got) ++hits;
        }
    }
    float pick_ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t_pick).count();
    std::cout << "BVH picking: " << pick_count << " rays (" << hits << " hits) in "
              << pick_ms << " ms (" << (pick_ms / static_cast<float>(pick_count)) << " ms/ray)\n";

    if (!ViewportRenderer::is_backend_available(backend)) {
        std::cout << "Requested backend '" << graphics_backend_name(backend)
                  << "' unavailable; skipping GPU pass.\n";
        return 0;
    }

    ViewportRenderer renderer(1280, 720, backend);
    auto bi = renderer.info();
    std::cout << "GPU Backend: " << bi.backend_name << " " << bi.api_version
              << " — " << bi.adapter_name << "\n";

    RenderGraphConfig cfg;
    renderer.sync_scene(scene);
    auto insts = scene.instances.keys();
    auto s1 = renderer.render_scene(scene, insts.empty() ? std::nullopt : std::optional<InstanceId>(insts[0]), cfg);
    std::cout << "Frame 1 (full sync): " << s1.draw_calls << " draw(s), "
              << s1.triangles << "/" << s1.triangles_total << " tris, "
              << s1.visible_instances << "/" << s1.total_instances << " inst visible, "
              << "cpu_prep=" << s1.cpu_prep_ms << " ms, frame=" << s1.frame_time_ms << " ms\n";

    // Dirty-chunk 4-vertex mutation test
    auto mesh_keys = scene.meshes.keys();
    if (!mesh_keys.empty()) {
        auto& m = scene.meshes[mesh_keys[0]];
        MeshSelection sel;
        auto vkeys = m.vertices.keys();
        for (size_t i = 0; i < std::min<size_t>(4, vkeys.size()); ++i) sel.vertices.insert(vkeys[i]);
        ToolPipe pipe;
        UndoStack undo;
        if (auto d = translate_selection(m, sel, pipe, {0.0f, 0.25f, 0.0f})) {
            undo.push_applied(std::move(*d));
            renderer.sync_scene(scene);
            undo.undo(m);
            renderer.sync_scene(scene);
        }
    }
    auto s2 = renderer.render_scene(scene, insts.empty() ? std::nullopt : std::optional<InstanceId>(insts[0]), cfg);
    std::cout << "Frame 2 (dirty-chunk sync): full_up=" << s2.full_uploads
              << ", part_up=" << s2.partial_uploads
              << ", dirty_chunks=" << s2.dirty_chunks_uploaded
              << ", dirty_bytes=" << s2.dirty_bytes_uploaded
              << ", cpu_prep=" << s2.cpu_prep_ms << " ms\n";

    if (!screenshot_path.empty()) {
        renderer.save_ppm(screenshot_path);
        std::cout << "Saved screenshot: " << screenshot_path.string() << "\n";
    }
    return 0;
}
