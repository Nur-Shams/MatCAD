#include "matcad/bvh.hpp"
#include "matcad/io.hpp"
#include "matcad/math.hpp"
#include "matcad/mesh.hpp"
#include "matcad/modeling.hpp"
#include "matcad/ops.hpp"
#include "matcad/scene.hpp"
#include "matcad/thread_pool.hpp"
#include "matcad/viewport_renderer.hpp"

#include <cassert>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <thread>

using namespace matcad;

#define REQUIRE(cond)                                                                              \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "FAILED: " #cond " at " << __FILE__ << ":" << __LINE__ << "\n";          \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

int test_math() {
    Vec3 v0{-1.0f, 0.0f, -1.0f};
    Vec3 v1{1.0f, 0.0f, -1.0f};
    Vec3 v2{0.0f, 0.0f, 1.0f};
    auto hit_ray = Ray::create({0.0f, 2.0f, 0.0f}, {0.0f, -1.0f, 0.0f});
    REQUIRE(hit_ray.has_value());
    auto t = hit_ray->intersect_triangle(v0, v1, v2);
    REQUIRE(t.has_value());
    REQUIRE(std::abs(*t - 2.0f) < 1e-5f);

    auto miss_ray = Ray::create({5.0f, 2.0f, 0.0f}, {0.0f, -1.0f, 0.0f});
    REQUIRE(!miss_ray->intersect_triangle(v0, v1, v2).has_value());

    Mat4 view = Mat4::look_at_rh({0.0f, 0.0f, 5.0f}, Vec3::zero(), Vec3::unit_y());
    Mat4 proj = Mat4::perspective_rh_zo(to_radians(60.0f), 16.0f / 9.0f, 0.1f, 50.0f);
    Frustum f = Frustum::from_view_proj(proj * view);
    Aabb local = Aabb::from_min_max(Vec3::splat(-0.5f), Vec3::splat(0.5f));
    REQUIRE(f.intersects_aabb(local));
    REQUIRE(!f.intersects_aabb(local.transform(Mat4::from_translation({0.0f, 0.0f, 10.0f}))));
    REQUIRE(!f.intersects_aabb(local.transform(Mat4::from_translation({40.0f, 0.0f, 0.0f}))));
    REQUIRE(!f.intersects_aabb(local.transform(Mat4::from_translation({0.0f, 0.0f, -80.0f}))));
    return 0;
}

int test_mesh_and_dirty_chunks() {
    auto cube = HalfEdgeMesh::unit_cube(0.5f);
    REQUIRE(cube.vertices.size() == 8);
    REQUIRE(cube.edges.size() == 12);
    REQUIRE(cube.half_edges.size() == 24);
    REQUIRE(cube.faces.size() == 6);
    REQUIRE(!cube.validate().has_value());
    auto r = cube.triangulate();
    REQUIRE(r.indices.size() == 36);
    REQUIRE(r.triangle_faces.size() == 12);
    REQUIRE(r.wireframe_positions.size() == 24);

    auto sphere = HalfEdgeMesh::uv_sphere(1.0f, 32, 24);
    REQUIRE(!sphere.validate().has_value());
    auto cache = sphere.triangulate();
    sphere.clear_dirty();

    size_t total_chunks = (cache.positions.size() + kDirtyChunkSize - 1) / kDirtyChunkSize;
    REQUIRE(total_chunks > 6);
    auto keys = sphere.vertices.keys();
    REQUIRE(!keys.empty());
    Vec3 old_pos = sphere.vertices[keys[0]].position;
    REQUIRE(sphere.set_vertex_position(keys[0], old_pos + Vec3{0.0f, 0.25f, 0.0f}));
    REQUIRE(!sphere.dirty.topology);
    REQUIRE(sphere.dirty_vertices.size() == 1);

    auto upd = cache.update_dirty_chunks(sphere);
    REQUIRE(!upd.vertex_chunks.empty());
    REQUIRE(upd.vertex_chunks.size() < total_chunks);
    REQUIRE(std::abs(cache.bounds.max.y - 1.25f) < 1e-4f);

    REQUIRE(!HalfEdgeMesh::torus(0.75f, 0.25f, 24, 16).validate().has_value());
    REQUIRE(!HalfEdgeMesh::cylinder(0.4f, 1.0f, 16).validate().has_value());
    REQUIRE(!HalfEdgeMesh::plane_grid(4.0f, 8, 8).validate().has_value());
    return 0;
}

int test_bvh_and_ops() {
    auto scene = Scene::with_starter_cube();
    auto keys = scene.instances.keys();
    REQUIRE(keys.size() == 1);
    const auto& inst = scene.instances[keys[0]];
    const auto& mesh = scene.meshes[inst.mesh];
    auto data = mesh.triangulate();
    auto blas = LinearBvh::from_indexed(data.positions, data.indices);

    auto ray = Ray::create({0.45f, 0.92f, 3.0f}, {0.0f, 0.0f, -1.0f});
    REQUIRE(ray.has_value());
    auto hit = pick_instance_blas(*ray, keys[0], inst.mesh, mesh,
                                  inst.transform.to_matrix(), blas, data.triangle_faces, 100.0f);
    REQUIRE(hit.has_value());
    REQUIRE(hit->face_id.has_value());
    REQUIRE(hit->edge_id.has_value());
    REQUIRE(hit->vertex_id.has_value());
    REQUIRE(std::abs(hit->world_point.z - 0.5f) < 1e-4f);

    // Undo / Redo roundtrip
    auto cube = HalfEdgeMesh::unit_cube(0.5f);
    MeshSelection sel;
    for (auto v : cube.vertices.keys()) sel.vertices.insert(v);
    std::vector<std::pair<VertexId, Vec3>> orig;
    cube.vertices.for_each([&](VertexId id, const Vertex& v) { orig.emplace_back(id, v.position); });

    ToolPipe pipe;
    pipe.falloff = Falloff::linear({0.0f, 0.5f, 0.0f}, {0.0f, -0.5f, 0.0f});
    UndoStack undo;
    auto delta = translate_selection(cube, sel, pipe, {0.0f, 1.0f, 0.0f});
    REQUIRE(delta.has_value());
    undo.push_applied(std::move(*delta));
    REQUIRE(!cube.validate().has_value());
    REQUIRE(undo.undo(cube));
    for (const auto& [vid, pos] : orig) {
        REQUIRE((cube.vertices[vid].position - pos).length() < 1e-5f);
    }
    REQUIRE(undo.redo(cube));
    REQUIRE(!cube.validate().has_value());
    return 0;
}

int test_io_and_async() {
    auto cube = HalfEdgeMesh::unit_cube(1.0f);
    std::string obj = export_obj_str(cube);
    auto cube_obj = import_obj_str(obj);
    REQUIRE(cube_obj.vertices.size() == 8);
    REQUIRE(cube_obj.faces.size() == 6);
    REQUIRE(!cube_obj.validate().has_value());

    auto stl_bytes = export_stl_bytes(cube);
    REQUIRE(stl_bytes.size() == 84 + 12 * 50);
    auto cube_stl = import_stl_bytes(stl_bytes);
    REQUIRE(cube_stl.vertices.size() == 8);
    REQUIRE(cube_stl.faces.size() == 12);
    REQUIRE(!cube_stl.validate().has_value());

    auto torus = HalfEdgeMesh::torus(0.7f, 0.2f, 16, 12);
    auto glb = export_glb_bytes(torus);
    REQUIRE(glb.size() > 20 && glb[0] == 'g' && glb[1] == 'l' && glb[2] == 'T' && glb[3] == 'F');
    auto torus_glb = import_glb_bytes(glb);
    REQUIRE(torus_glb.vertices.size() == torus.vertices.size());
    REQUIRE(torus_glb.triangle_count() == torus.triangle_count());
    REQUIRE(!torus_glb.validate().has_value());

    auto tmp = std::filesystem::temp_directory_path() / "matcad_cpp_async_test.glb";
    AsyncMeshLoader loader;
    uint64_t exp_id = loader.enqueue_export(tmp, cube);
    bool exported = false;
    for (int i = 0; i < 200 && !exported; ++i) {
        for (const auto& ev : loader.poll_exports()) {
            REQUIRE(ev.job_id == exp_id);
            REQUIRE(ev.ok);
            exported = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    REQUIRE(exported);

    uint64_t imp_id = loader.enqueue_import(tmp);
    bool imported = false;
    for (int i = 0; i < 200 && !imported; ++i) {
        for (const auto& ev : loader.poll_imports()) {
            REQUIRE(ev.job_id == imp_id);
            REQUIRE(ev.mesh.has_value());
            REQUIRE(ev.mesh->vertices.size() == 8);
            imported = true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::filesystem::remove(tmp);
    REQUIRE(imported);
    REQUIRE(loader.pending_count() == 0);
    return 0;
}

int test_gpu_backend(GraphicsBackend backend, const char* label) {
    if (!ViewportRenderer::is_backend_available(backend)) {
        std::cout << "[SKIP] " << label << " adapter not available in environment\n";
        return 0;
    }
    ViewportRenderer renderer(320, 180, backend);
    auto info = renderer.info();
    std::cout << "[INFO] " << label << " adapter: " << info.adapter_name
              << " (" << info.backend_name << " " << info.api_version << ")\n";

    Scene scene = Scene::with_studio_showcase();
    RenderGraphConfig cfg;
    renderer.sync_scene(scene);
    auto insts = scene.instances.keys();
    auto stats1 = renderer.render_scene(scene, insts[0], cfg);
    REQUIRE(stats1.draw_calls == 4);
    REQUIRE(stats1.full_uploads == 4);
    REQUIRE(stats1.triangles > 1000);

    // Check non-empty rendered output
    const uint8_t* rgba = renderer.readback_rgba();
    REQUIRE(rgba != nullptr);
    size_t non_black = 0;
    for (size_t i = 0; i < 320 * 180; ++i) {
        if (rgba[i * 4 + 0] > 20 || rgba[i * 4 + 1] > 20 || rgba[i * 4 + 2] > 20) ++non_black;
    }
    REQUIRE(non_black > 500);

    // Verify dirty-chunk partial upload on 1-vertex edit
    auto mesh_id = scene.instances[insts[1]].mesh; // SubD sphere
    auto& sphere = scene.meshes[mesh_id];
    auto vkeys = sphere.vertices.keys();
    sphere.set_vertex_position(vkeys[0], sphere.vertices[vkeys[0]].position + Vec3{0.0f, 0.2f, 0.0f});
    renderer.sync_scene(scene);
    auto stats2 = renderer.render_scene(scene, insts[1], cfg);
    REQUIRE(stats2.full_uploads == 0);
    REQUIRE(stats2.partial_uploads == 1);
    REQUIRE(stats2.dirty_chunks_uploaded > 0);
    return 0;
}

int test_phase2_modeling_and_selection() {
    // 1. Primitives Cone & Capsule
    auto cone = make_cone(0.5f, 1.0f, 16);
    REQUIRE(cone.faces.size() == 17);
    auto cap = make_capsule(0.35f, 1.2f, 16, 8);
    REQUIRE(cap.faces.size() > 64);

    // 2. Selection Engine: Loop, Ring, Grow, Shrink, Invert, Convert
    auto cube = HalfEdgeMesh::unit_cube(0.5f);
    MeshSelection sel;
    sel.faces.insert(cube.faces.keys()[0]);
    grow_component_selection(cube, SelectionMode::Polygon, sel);
    REQUIRE(sel.faces.size() >= 5);
    invert_component_selection(cube, SelectionMode::Polygon, sel);
    REQUIRE(sel.faces.size() <= 1);
    select_all_components(cube, SelectionMode::Polygon, sel);
    REQUIRE(sel.faces.size() == 6);
    convert_component_selection(cube, SelectionMode::Polygon, SelectionMode::Edge, sel);
    REQUIRE(sel.edges.size() == 12);
    convert_component_selection(cube, SelectionMode::Edge, SelectionMode::Vertex, sel);
    REQUIRE(sel.vertices.size() == 8);

    // 3. Modeling ops: Extrude, Inset, Edge Bevel, Loop Slice, Planar Slice, Catmull-Clark Sub-D
    MeshSelection f1;
    f1.faces.insert(cube.faces.keys()[0]);
    auto ext = op_extrude_polygons(cube, f1, 0.3f, true);
    REQUIRE(ext.modified && ext.mesh.faces.size() == 10);

    auto ins = op_inset_polygons(cube, f1, 0.1f, true);
    REQUIRE(ins.modified && ins.mesh.faces.size() == 10);

    MeshSelection e1;
    e1.edges.insert(cube.edges.keys()[0]);
    auto bev = op_bevel_edges(cube, e1, 0.08f, 2);
    REQUIRE(bev.modified && bev.mesh.faces.size() > cube.faces.size());

    auto ls = op_loop_slice(cube, e1, 2, 0.0f);
    REQUIRE(ls.modified && ls.mesh.faces.size() > cube.faces.size());

    auto ps = op_planar_slice(cube, Plane::world_xz());
    REQUIRE(ps.modified && ps.mesh.faces.size() > cube.faces.size());

    auto subd = op_subdivide_catmull_clark(cube, 2, false);
    REQUIRE(subd.modified && subd.mesh.faces.size() == 6 * 16);

    // 4. Deformers & Mirror
    ToolPipe pipe;
    MeshSelection all_sel;
    auto bent = op_deform_bend(subd.mesh, all_sel, pipe, 45.0f, 1);
    REQUIRE(bent.modified);
    auto sm = op_deform_smooth(subd.mesh, all_sel, pipe, 2, 0.4f);
    REQUIRE(sm.modified);
    auto mir_weld = op_mirror_mesh(cube, 0, true, 0.5f);
    REQUIRE(mir_weld.modified && mir_weld.mesh.faces.size() == 10 && !mir_weld.mesh.validate().has_value());
    auto mir_sep = op_mirror_mesh(cube, 0, false, 1.0f);
    REQUIRE(mir_sep.modified && mir_sep.mesh.faces.size() == 12);

    // 5. Upgraded Modo/Blender modeling ops & UV projection
    auto bev_prof = op_bevel_edges(cube, e1, 0.08f, 3, 0.8f);
    REQUIRE(bev_prof.modified && bev_prof.mesh.faces.size() > bev.mesh.faces.size());
    REQUIRE(!bev_prof.mesh.validate().has_value());

    auto ls_slide = op_loop_slice(cube, e1, 1, 0.0f, 0.2f);
    REQUIRE(ls_slide.modified && !ls_slide.mesh.validate().has_value());

    MeshSelection es_sel;
    es_sel.edges.insert(ls_slide.mesh.edges.keys()[0]);
    auto es_res = op_edge_slide(ls_slide.mesh, es_sel, 0.3f);
    REQUIRE(es_res.modified);

    auto bisect = op_planar_slice(cube, Plane::world_xz(), 1, true);
    REQUIRE(bisect.modified && bisect.mesh.faces.size() >= 5);

    auto tri_cube = op_triple(cube, MeshSelection{});
    REQUIRE(tri_cube.modified && tri_cube.mesh.faces.size() == 12);
    auto t2q = op_tris_to_quads(tri_cube.mesh, MeshSelection{}, 45.0f);
    REQUIRE(t2q.modified && t2q.mesh.faces.size() == 6);

    MeshSelection v_sel;
    for (auto vid : cube.vertices.keys()) {
        if (cube.vertices[vid].position.y > 0.0f) v_sel.vertices.insert(vid);
    }
    auto lc = op_loop_circle(cube, v_sel, 1.0f);
    REQUIRE(lc.modified);

    HalfEdgeMesh uv_cube = cube;
    REQUIRE(project_mesh_uvs(uv_cube, "box"));
    bool has_nonzero_uv = false;
    uv_cube.half_edges.for_each([&](HalfEdgeId, const HalfEdge& he) {
        if (std::abs(he.uv.x) > 1e-4f || std::abs(he.uv.y) > 1e-4f) has_nonzero_uv = true;
    });
    REQUIRE(has_nonzero_uv);
    return 0;
}

int test_thread_pool_collections_and_lighting() {
    // 1. ThreadPool parallel_for determinism across 10,000 items
    constexpr size_t kN = 10000;
    std::vector<int> vals(kN, 0);
    ThreadPool::global().parallel_for(kN, 256, [&](size_t begin, size_t end) {
        for (size_t i = begin; i < end; ++i) {
            vals[i] = static_cast<int>(i * 3 + 7);
        }
    });
    for (size_t i = 0; i < kN; ++i) {
        REQUIRE(vals[i] == static_cast<int>(i * 3 + 7));
    }

    // 2. SceneCollection active/visible/render visibility flags
    Scene scene = Scene::with_studio_showcase();
    REQUIRE(!scene.collections.empty());
    uint32_t c1 = scene.collections[0].id;
    uint32_t c2 = scene.add_collection("Props");
    auto keys = scene.instances.keys();
    REQUIRE(!keys.empty());
    SceneInstance& inst = scene.instances[keys[0]];
    inst.collection_id = c2;
    REQUIRE(scene.is_instance_viewport_visible(inst));
    REQUIRE(scene.is_instance_render_visible(inst));

    scene.find_collection(c2)->visible = false;
    REQUIRE(!scene.is_instance_viewport_visible(inst));
    REQUIRE(scene.is_instance_render_visible(inst));

    scene.find_collection(c2)->visible = true;
    scene.find_collection(c2)->render_enabled = false;
    REQUIRE(scene.is_instance_viewport_visible(inst));
    REQUIRE(!scene.is_instance_render_visible(inst));

    scene.find_collection(c2)->render_enabled = true;
    scene.find_collection(c2)->active = false;
    REQUIRE(!scene.is_instance_viewport_visible(inst));
    REQUIRE(!scene.is_instance_render_visible(inst));

    // Light viewport visibility obeys owning collection
    auto lkeys = scene.lights.keys();
    REQUIRE(!lkeys.empty());
    SceneLight& l = scene.lights[lkeys[0]];
    l.collection_id = c1;
    REQUIRE(scene.is_light_viewport_visible(l));
    l.visible = false;
    REQUIRE(!scene.is_light_viewport_visible(l));
    l.visible = true;
    scene.find_collection(c1)->visible = false;
    REQUIRE(!scene.is_light_viewport_visible(l));

    // 3. OrbitCamera adaptive near plane scales up when zoomed far out
    OrbitCamera cam_near;
    cam_near.distance = 2.0f;
    OrbitCamera cam_far;
    cam_far.distance = 120.0f;
    Mat4 p_near = cam_near.projection_matrix(16.0f / 9.0f);
    Mat4 p_far = cam_far.projection_matrix(16.0f / 9.0f);
    REQUIRE(p_far.cols[3].z < p_near.cols[3].z); // larger effective near plane => more negative tz in perspective_rh_zo

    // 4. ViewportLightingSettings balanced defaults
    ViewportLightingSettings ls{};
    REQUIRE(ls.key_intensity > 0.5f && ls.key_intensity < 3.0f);
    REQUIRE(ls.specular_strength > 0.0f && ls.specular_strength < 0.8f);
    return 0;
}

int test_item_delete_undo_redo() {
    Scene scene = Scene::with_studio_showcase();
    auto initial_keys = scene.instances.keys();
    REQUIRE(initial_keys.size() >= 2);
    InstanceId target_id = initial_keys[0];
    SceneInstance snapshot = scene.instances[target_id];
    size_t initial_count = scene.instances.size();

    UndoStack stack;
    InstanceDeleteDelta del;
    del.entries.push_back(DeletedInstanceEntry{target_id, snapshot});
    REQUIRE(del.apply(scene));
    REQUIRE(scene.instances.size() == initial_count - 1);
    REQUIRE(!scene.instances.contains(target_id));
    stack.push_instance_delete(std::move(del));

    REQUIRE(stack.undo_scene(scene, std::nullopt));
    REQUIRE(scene.instances.size() == initial_count);
    REQUIRE(scene.instances.contains(target_id));
    REQUIRE(scene.instances[target_id].name == snapshot.name);

    REQUIRE(stack.redo_scene(scene, std::nullopt));
    REQUIRE(scene.instances.size() == initial_count - 1);
    REQUIRE(!scene.instances.contains(target_id));

    REQUIRE(stack.undo_scene(scene, std::nullopt));
    REQUIRE(scene.instances.size() == initial_count);
    REQUIRE(scene.instances.contains(target_id));
    return 0;
}

int main() {
    if (test_math() != 0) return 1;
    std::cout << "[PASS] math\n";
    if (test_mesh_and_dirty_chunks() != 0) return 1;
    std::cout << "[PASS] mesh + dirty_chunks\n";
    if (test_bvh_and_ops() != 0) return 1;
    std::cout << "[PASS] bvh + ops + undo\n";
    if (test_phase2_modeling_and_selection() != 0) return 1;
    std::cout << "[PASS] phase2_modeling + selection + catmull_clark\n";
    if (test_thread_pool_collections_and_lighting() != 0) return 1;
    std::cout << "[PASS] thread_pool + collections + lighting + adaptive_near\n";
    if (test_item_delete_undo_redo() != 0) return 1;
    std::cout << "[PASS] item_delete + slotmap_restore + undo_redo\n";
    if (test_io_and_async() != 0) return 1;
    std::cout << "[PASS] io (OBJ/STL/GLB/async)\n";
    if (test_gpu_backend(GraphicsBackend::Vulkan, "Vulkan") != 0) return 1;
    std::cout << "[PASS] vulkan_render + dirty_chunk_upload\n";
    if (test_gpu_backend(GraphicsBackend::DirectX12, "DirectX 12") != 0) return 1;
    std::cout << "[PASS] d3d12_render + dirty_chunk_upload\n";
    std::cout << "All MatCAD C++20 core & GPU backend tests passed!\n";
    return 0;
}
