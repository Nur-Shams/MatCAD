#pragma once

#include "matcad/bvh.hpp"
#include "matcad/math.hpp"
#include "matcad/mesh.hpp"
#include "matcad/slot_map.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace matcad {

struct MeshTag {};
struct MaterialTag {};
struct InstanceTag {};
struct LightTag {};

using MeshId = SlotKey<MeshTag>;
using MaterialId = SlotKey<MaterialTag>;
using InstanceId = SlotKey<InstanceTag>;
using LightId = SlotKey<LightTag>;

struct PbrMaterial {
    std::array<float, 4> base_color = {0.62f, 0.65f, 0.70f, 1.0f};
    float metallic = 0.05f;
    float roughness = 0.42f;
    std::array<float, 3> emissive = {0.0f, 0.0f, 0.0f};
    float clearcoat = 0.0f;
};

struct SceneInstance {
    std::string name;
    MeshId mesh{};
    MaterialId material{};
    Transform transform = Transform::identity();
    bool visible = true;
};

enum class LightKind {
    Directional,
    Point,
    Spot,
};

struct SceneLight {
    std::string name;
    LightKind kind = LightKind::Directional;
    Transform transform = Transform::identity();
    std::array<float, 3> color = {1.0f, 0.98f, 0.94f};
    float intensity = 3.2f;
    float spot_outer_angle = 0.6f;
    bool cast_shadows = true;
};

enum class CameraViewType : uint32_t {
    Perspective = 0,
    Top = 1,
    Bottom = 2,
    Front = 3,
    Back = 4,
    Right = 5,
    Left = 6,
};

struct OrbitCamera {
    Vec3 target = {0.0f, 0.5f, 0.0f};
    float yaw = 0.72f;
    float pitch = 0.42f;
    float distance = 5.5f;
    float fov_y = to_radians(42.0f);
    float near_plane = 0.01f;
    float far_plane = 2000.0f;
    CameraViewType view_type = CameraViewType::Perspective;
    bool orthographic = false;

    void set_view_type(CameraViewType type);
    Vec3 eye() const;
    Vec3 up_vector() const;
    Mat4 view_matrix() const;
    Mat4 projection_matrix(float aspect) const;
    Mat4 projection_matrix_vk(float aspect) const;
    Mat4 view_proj(float aspect) const;
    Mat4 view_proj_vk(float aspect) const;
    std::optional<Ray> screen_ray(float ndc_x, float ndc_y, float aspect) const;
    void frame_bounds(const Aabb& bounds);
    void orbit(float delta_yaw, float delta_pitch);
    void pan(float delta_x, float delta_y);
    void zoom(float delta);
};

enum class ShadingMode : uint32_t {
    Pbr = 0,
    Clay = 1,
    ShadedWireframe = 2,
    Wireframe = 3,
    Solid = 4,
};

const char* shading_mode_label(ShadingMode mode);

enum class ScenePreset : uint32_t {
    StudioShowcase = 0,
    StarterCube = 1,
    InstancedGrid100 = 2,
    StressTest1M = 3,
    StressTest10M = 4,
};

const char* scene_preset_label(ScenePreset preset);

class Scene {
public:
    SlotMap<MeshTag, HalfEdgeMesh> meshes;
    SlotMap<MaterialTag, PbrMaterial> materials;
    SlotMap<InstanceTag, SceneInstance> instances;
    SlotMap<LightTag, SceneLight> lights;
    OrbitCamera camera;
    Plane workplane = Plane::world_xz();
    std::vector<std::pair<std::string, Plane>> saved_workplanes;
    ShadingMode shading_mode = ShadingMode::Pbr;

    Scene() = default;

    static Scene from_preset(ScenePreset preset);
    static Scene with_starter_cube();
    static Scene with_studio_showcase();
    static Scene with_instanced_grid(size_t rows, size_t cols,
                                     size_t major_segments, size_t minor_segments);

    InstanceId add_imported_mesh(const std::string& name, HalfEdgeMesh mesh);
    InstanceId add_primitive(const std::string& name, HalfEdgeMesh mesh,
                             const PbrMaterial& mat = PbrMaterial{},
                             const Transform& xform = Transform::identity());

    std::pair<Tlas, std::vector<InstanceId>> build_tlas() const;
    Aabb visible_bounds() const;
    size_t total_visible_triangles() const;

private:
    void insert_default_light();
};

} // namespace matcad
