#include "matcad/scene.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace matcad {

void OrbitCamera::set_view_type(CameraViewType type) {
    view_type = type;
    switch (type) {
        case CameraViewType::Perspective:
            orthographic = false;
            yaw = 0.62f;
            pitch = 0.36f;
            break;
        case CameraViewType::Top:
            orthographic = true;
            yaw = 0.0f;
            pitch = 1.5707f;
            break;
        case CameraViewType::Bottom:
            orthographic = true;
            yaw = 0.0f;
            pitch = -1.5707f;
            break;
        case CameraViewType::Front:
            orthographic = true;
            yaw = 0.0f;
            pitch = 0.0f;
            break;
        case CameraViewType::Back:
            orthographic = true;
            yaw = kPi;
            pitch = 0.0f;
            break;
        case CameraViewType::Right:
            orthographic = true;
            yaw = kPi * 0.5f;
            pitch = 0.0f;
            break;
        case CameraViewType::Left:
            orthographic = true;
            yaw = -kPi * 0.5f;
            pitch = 0.0f;
            break;
    }
}

Vec3 OrbitCamera::eye() const {
    float cp = std::cos(pitch);
    Vec3 offset = Vec3{std::sin(yaw) * cp, std::sin(pitch), std::cos(yaw) * cp} * distance;
    return target + offset;
}

Vec3 OrbitCamera::up_vector() const {
    if (std::abs(pitch) > 1.55f) {
        return pitch > 0.0f ? Vec3{0.0f, 0.0f, -1.0f} : Vec3{0.0f, 0.0f, 1.0f};
    }
    return Vec3::unit_y();
}

Mat4 OrbitCamera::view_matrix() const {
    return Mat4::look_at_rh(eye(), target, up_vector());
}

Mat4 OrbitCamera::projection_matrix(float aspect) const {
    float a = std::max(aspect, 0.01f);
    if (orthographic) {
        float half_h = std::max(distance * std::tan(fov_y * 0.5f), 0.05f);
        float half_w = half_h * a;
        float eff_far = std::max(far_plane, distance * 20.0f);
        return Mat4::ortho_rh_zo(-half_w, half_w, -half_h, half_h, -eff_far * 0.5f, eff_far);
    }
    float eff_near = std::clamp(distance * 0.006f, std::max(near_plane, 0.005f), 2.0f);
    float eff_far = std::max(far_plane, distance * 20.0f);
    return Mat4::perspective_rh_zo(fov_y, a, eff_near, eff_far);
}

Mat4 OrbitCamera::projection_matrix_vk(float aspect) const {
    float a = std::max(aspect, 0.01f);
    if (orthographic) {
        float half_h = std::max(distance * std::tan(fov_y * 0.5f), 0.05f);
        float half_w = half_h * a;
        float eff_far = std::max(far_plane, distance * 20.0f);
        return Mat4::ortho_rh_vk(-half_w, half_w, -half_h, half_h, -eff_far * 0.5f, eff_far);
    }
    float eff_near = std::clamp(distance * 0.006f, std::max(near_plane, 0.005f), 2.0f);
    float eff_far = std::max(far_plane, distance * 20.0f);
    return Mat4::perspective_rh_vk(fov_y, a, eff_near, eff_far);
}

Mat4 OrbitCamera::view_proj(float aspect) const {
    return projection_matrix(aspect) * view_matrix();
}

Mat4 OrbitCamera::view_proj_vk(float aspect) const {
    return projection_matrix_vk(aspect) * view_matrix();
}

std::optional<Ray> OrbitCamera::screen_ray(float ndc_x, float ndc_y, float aspect) const {
    Mat4 inv_vp = view_proj(aspect).inverse();
    Vec4 near_clip = inv_vp * Vec4{ndc_x, ndc_y, 0.0f, 1.0f};
    Vec4 far_clip = inv_vp * Vec4{ndc_x, ndc_y, 1.0f, 1.0f};
    if (std::abs(near_clip.w) < 1.0e-6f || std::abs(far_clip.w) < 1.0e-6f) {
        return std::nullopt;
    }
    Vec3 origin = near_clip.xyz() / near_clip.w;
    Vec3 far_pt = far_clip.xyz() / far_clip.w;
    return Ray::create(origin, far_pt - origin);
}

void OrbitCamera::frame_bounds(const Aabb& bounds) {
    if (bounds.is_empty()) return;
    target = bounds.center();
    float radius = std::max(bounds.size().length() * 0.5f, 0.25f);
    float half_fov = std::max(fov_y * 0.5f, 0.1f);
    distance = std::clamp(radius / std::sin(half_fov) * 1.25f, 0.1f, 800.0f);
}

void OrbitCamera::orbit(float delta_yaw, float delta_pitch) {
    if (orthographic) {
        // Orbiting an ortho view transitions smoothly to Perspective just like Modo!
        orthographic = false;
        view_type = CameraViewType::Perspective;
    }
    yaw -= delta_yaw;
    pitch = std::clamp(pitch + delta_pitch, -1.54f, 1.54f);
}

void OrbitCamera::pan(float delta_x, float delta_y) {
    Vec3 e = eye();
    Vec3 forward = (target - e).normalize_or_zero();
    Vec3 up_ref = up_vector();
    Vec3 right = forward.cross(up_ref).normalize_or_zero();
    Vec3 up = right.cross(forward).normalize_or_zero();
    float scale = distance * 0.0018f;
    target += (-right * delta_x + up * delta_y) * scale;
}

void OrbitCamera::zoom(float delta) {
    float factor = std::exp(-delta * 0.0015f);
    distance = std::clamp(distance * factor, 0.05f, 800.0f);
}

const char* shading_mode_label(ShadingMode mode) {
    switch (mode) {
        case ShadingMode::Pbr: return "PBR";
        case ShadingMode::Clay: return "Clay";
        case ShadingMode::ShadedWireframe: return "Shaded + Wire";
        case ShadingMode::Wireframe: return "Wireframe";
        case ShadingMode::Solid: return "Solid";
    }
    return "PBR";
}

const char* scene_preset_label(ScenePreset preset) {
    switch (preset) {
        case ScenePreset::StudioShowcase: return "Studio Trio";
        case ScenePreset::StarterCube: return "Starter Cube";
        case ScenePreset::InstancedGrid100: return "100x Instanced";
        case ScenePreset::StressTest1M: return "1M Tri Stress";
        case ScenePreset::StressTest10M: return "10M Tri Stress";
    }
    return "Studio Trio";
}

Scene Scene::from_preset(ScenePreset preset) {
    switch (preset) {
        case ScenePreset::StarterCube: return with_starter_cube();
        case ScenePreset::StudioShowcase: return with_studio_showcase();
        case ScenePreset::InstancedGrid100: return with_instanced_grid(10, 10, 24, 22);
        case ScenePreset::StressTest1M: return with_instanced_grid(32, 32, 32, 16);
        case ScenePreset::StressTest10M: return with_instanced_grid(50, 50, 50, 40);
    }
    return with_studio_showcase();
}

Scene Scene::with_starter_cube() {
    Scene scene;
    scene.workplane = Plane::world_xz();
    MaterialId default_mat = scene.materials.insert(PbrMaterial{});
    MeshId mesh_id = scene.meshes.insert(HalfEdgeMesh::unit_cube(0.5f));
    Transform xform = Transform::identity();
    xform.translation = {0.0f, 0.5f, 0.0f};
    scene.instances.insert(SceneInstance{"Unit Cube", mesh_id, default_mat, xform, true});
    scene.insert_default_light();
    return scene;
}

Scene Scene::with_studio_showcase() {
    Scene scene;
    scene.workplane = Plane::world_xz();
    scene.camera.target = {0.0f, 0.55f, 0.0f};
    scene.camera.yaw = 0.62f;
    scene.camera.pitch = 0.36f;
    scene.camera.distance = 6.4f;

    PbrMaterial steel;
    steel.base_color = {0.76f, 0.78f, 0.82f, 1.0f};
    steel.metallic = 0.88f;
    steel.roughness = 0.24f;
    MaterialId mat_steel = scene.materials.insert(steel);

    PbrMaterial amber;
    amber.base_color = {0.88f, 0.44f, 0.16f, 1.0f};
    amber.metallic = 0.08f;
    amber.roughness = 0.34f;
    MaterialId mat_amber = scene.materials.insert(amber);

    PbrMaterial teal;
    teal.base_color = {0.16f, 0.54f, 0.66f, 1.0f};
    teal.metallic = 0.35f;
    teal.roughness = 0.28f;
    MaterialId mat_teal = scene.materials.insert(teal);

    PbrMaterial matte;
    matte.base_color = {0.58f, 0.60f, 0.65f, 1.0f};
    matte.metallic = 0.0f;
    matte.roughness = 0.62f;
    MaterialId mat_matte = scene.materials.insert(matte);

    {
        MeshId id = scene.meshes.insert(HalfEdgeMesh::unit_cube(0.55f));
        Transform t;
        t.translation = {-1.8f, 0.55f, 0.4f};
        scene.instances.insert(SceneInstance{"Bevel Block", id, mat_matte, t, true});
    }
    {
        MeshId id = scene.meshes.insert(HalfEdgeMesh::uv_sphere(0.62f, 32, 20));
        Transform t;
        t.translation = {0.0f, 0.62f, -0.2f};
        scene.instances.insert(SceneInstance{"SubD Sphere", id, mat_steel, t, true});
    }
    {
        MeshId id = scene.meshes.insert(HalfEdgeMesh::torus(0.62f, 0.22f, 36, 20));
        Transform t;
        t.translation = {1.85f, 0.65f, 0.3f};
        t.rotation = Quat::from_rotation_x(0.42f);
        scene.instances.insert(SceneInstance{"Torus Ring", id, mat_amber, t, true});
    }
    {
        MeshId id = scene.meshes.insert(HalfEdgeMesh::cylinder(0.42f, 1.15f, 24));
        Transform t;
        t.translation = {-0.8f, 0.575f, -1.75f};
        scene.instances.insert(SceneInstance{"N-gon Cylinder", id, mat_teal, t, true});
    }

    scene.insert_default_light();
    return scene;
}

Scene Scene::with_instanced_grid(size_t rows, size_t cols,
                                 size_t major_segments, size_t minor_segments) {
    Scene scene;
    scene.workplane = Plane::world_xz();
    scene.camera.target = {0.0f, 0.4f, 0.0f};
    scene.camera.yaw = 0.72f;
    scene.camera.pitch = 0.52f;
    scene.camera.distance = static_cast<float>(std::max(rows, cols)) * 1.45f;
    scene.camera.far_plane = 4000.0f;

    PbrMaterial ma;
    ma.base_color = {0.68f, 0.72f, 0.78f, 1.0f};
    ma.metallic = 0.78f;
    ma.roughness = 0.28f;
    MaterialId mat_a = scene.materials.insert(ma);

    PbrMaterial mb;
    mb.base_color = {0.85f, 0.42f, 0.18f, 1.0f};
    mb.metallic = 0.25f;
    mb.roughness = 0.36f;
    MaterialId mat_b = scene.materials.insert(mb);

    MeshId mesh_id = scene.meshes.insert(HalfEdgeMesh::torus(0.55f, 0.2f, major_segments, minor_segments));
    float spacing = 1.9f;
    float x_off = (static_cast<float>(cols) - 1.0f) * 0.5f * spacing;
    float z_off = (static_cast<float>(rows) - 1.0f) * 0.5f * spacing;

    scene.instances.reserve(rows * cols);
    for (size_t r = 0; r < rows; ++r) {
        for (size_t c = 0; c < cols; ++c) {
            float x = static_cast<float>(c) * spacing - x_off;
            float z = static_cast<float>(r) * spacing - z_off;
            float phase = static_cast<float>(r + c) * 0.35f;
            float y = 0.45f + 0.18f * std::sin(phase);
            Transform t;
            t.translation = {x, y, z};
            t.rotation = Quat::from_euler_xyz(phase * 0.6f, phase * 0.9f, 0.0f);
            scene.instances.insert(SceneInstance{
                "Torus_" + std::to_string(r) + "_" + std::to_string(c),
                mesh_id,
                ((r + c) % 2 == 0) ? mat_a : mat_b,
                t,
                true,
            });
        }
    }

    scene.insert_default_light();
    return scene;
}

void Scene::insert_default_light() {
    lights.insert(SceneLight{
        "Key Light",
        LightKind::Directional,
        Transform::identity(),
        {1.0f, 0.99f, 0.97f},
        1.85f,
        0.6f,
        true,
        1,
        true,
        true,
    });
}

SceneCollection* Scene::find_collection(uint32_t id) {
    for (auto& c : collections) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

const SceneCollection* Scene::find_collection(uint32_t id) const {
    for (const auto& c : collections) {
        if (c.id == id) return &c;
    }
    return nullptr;
}

uint32_t Scene::add_collection(const std::string& name) {
    uint32_t id = next_collection_id++;
    collections.push_back(SceneCollection{id, name.empty() ? ("Collection " + std::to_string(id)) : name, true, true, true});
    return id;
}

bool Scene::is_instance_viewport_visible(const SceneInstance& inst) const {
    if (!inst.visible) return false;
    if (const SceneCollection* col = find_collection(inst.collection_id)) {
        return col->active && col->visible;
    }
    return true;
}

bool Scene::is_instance_render_visible(const SceneInstance& inst) const {
    if (!inst.render_enabled) return false;
    if (const SceneCollection* col = find_collection(inst.collection_id)) {
        return col->active && col->render_enabled;
    }
    return true;
}

bool Scene::is_light_viewport_visible(const SceneLight& light) const {
    if (!light.visible) return false;
    if (const SceneCollection* col = find_collection(light.collection_id)) {
        return col->active && col->visible;
    }
    return true;
}

InstanceId Scene::add_imported_mesh(const std::string& name, HalfEdgeMesh mesh) {
    PbrMaterial mat;
    mat.base_color = {0.68f, 0.72f, 0.78f, 1.0f};
    mat.metallic = 0.12f;
    mat.roughness = 0.38f;
    return add_primitive(name, std::move(mesh), mat, Transform::identity());
}

InstanceId Scene::add_primitive(const std::string& name, HalfEdgeMesh mesh,
                                const PbrMaterial& mat, const Transform& xform) {
    MaterialId mat_id = materials.insert(mat);
    MeshId mesh_id = meshes.insert(std::move(mesh));
    uint32_t cid = find_collection(active_collection_id) ? active_collection_id : (collections.empty() ? 1u : collections.front().id);
    return instances.insert(SceneInstance{name, mesh_id, mat_id, xform, true, cid, true});
}

std::pair<Tlas, std::vector<InstanceId>> Scene::build_tlas() const {
    std::unordered_map<MeshId, Aabb> mesh_bounds;
    mesh_bounds.reserve(meshes.size());
    meshes.for_each([&](MeshId id, const HalfEdgeMesh& m) {
        mesh_bounds.emplace(id, m.bounds());
    });

    std::vector<TlasEntry> entries;
    std::vector<InstanceId> id_map;
    entries.reserve(instances.size());
    id_map.reserve(instances.size());

    instances.for_each([&](InstanceId inst_id, const SceneInstance& inst) {
        if (!is_instance_viewport_visible(inst)) return;
        auto it = mesh_bounds.find(inst.mesh);
        if (it == mesh_bounds.end()) return;
        uint32_t item_id = static_cast<uint32_t>(id_map.size());
        entries.push_back(TlasEntry{it->second.transform(inst.transform.to_matrix()), item_id});
        id_map.push_back(inst_id);
    });

    return {Tlas::build(std::move(entries)), std::move(id_map)};
}

Aabb Scene::visible_bounds() const {
    std::unordered_map<MeshId, Aabb> mesh_bounds;
    mesh_bounds.reserve(meshes.size());
    meshes.for_each([&](MeshId id, const HalfEdgeMesh& m) {
        mesh_bounds.emplace(id, m.bounds());
    });
    Aabb out = Aabb::empty();
    instances.for_each([&](InstanceId, const SceneInstance& inst) {
        if (!is_instance_viewport_visible(inst)) return;
        if (auto it = mesh_bounds.find(inst.mesh); it != mesh_bounds.end()) {
            out = out.united(it->second.transform(inst.transform.to_matrix()));
        }
    });
    return out;
}

size_t Scene::total_visible_triangles() const {
    std::unordered_map<MeshId, size_t> mesh_tris;
    mesh_tris.reserve(meshes.size());
    meshes.for_each([&](MeshId id, const HalfEdgeMesh& m) {
        mesh_tris.emplace(id, m.triangle_count());
    });
    size_t total = 0;
    instances.for_each([&](InstanceId, const SceneInstance& inst) {
        if (!is_instance_viewport_visible(inst)) return;
        if (auto it = mesh_tris.find(inst.mesh); it != mesh_tris.end()) {
            total += it->second;
        }
    });
    return total;
}

} // namespace matcad
