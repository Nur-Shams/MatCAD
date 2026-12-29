#pragma once

#include "matcad/math.hpp"
#include "matcad/mesh.hpp"
#include "matcad/ops.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace matcad {

struct ModelingResult {
    bool modified = false;
    HalfEdgeMesh mesh;
    std::string summary;
};

// --- Parametric Primitives (Iter 11) ---
HalfEdgeMesh make_cone(float radius = 0.5f, float height = 1.0f, size_t segments = 24);
HalfEdgeMesh make_capsule(float radius = 0.35f, float height = 1.2f, size_t segments = 24, size_t rings = 8);
HalfEdgeMesh make_pen_quad_strip(const std::vector<Vec3>& points, float width = 0.35f);

// --- Core Modeling (Iters 12-14) ---
ModelingResult op_extrude_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float shift, bool group_polys = true);
ModelingResult op_edge_extend(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float offset, const Vec3& direction = Vec3::unit_y());
ModelingResult op_thicken(const HalfEdgeMesh& mesh, float thickness);
ModelingResult op_inset_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float inset, bool group_polys = true);
ModelingResult op_bevel_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float shift, float inset,
    bool group_polys = true, uint32_t segments = 1);
ModelingResult op_bevel_edges(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float width,
    uint32_t segments = 2, float profile = 0.5f);
ModelingResult op_bevel_vertices(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float width);

// --- Slice & Cut Suite (Iter 15) ---
ModelingResult op_loop_slice(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, uint32_t count = 1,
    float pinch = 0.0f, float slide_offset = 0.0f);
ModelingResult op_planar_slice(
    const HalfEdgeMesh& mesh, const Plane& plane, int clear_side = 0, bool fill_cap = false);
ModelingResult op_axis_slice(const HalfEdgeMesh& mesh, uint32_t nx, uint32_t ny, uint32_t nz);
ModelingResult op_edge_slice(const HalfEdgeMesh& mesh, const MeshSelection& sel);

// --- Topology Flow Tools (Iter 16) ---
ModelingResult op_edge_slide(const HalfEdgeMesh& mesh, const MeshSelection& sel, float factor);
ModelingResult op_spin_quads(const HalfEdgeMesh& mesh, const MeshSelection& sel);
ModelingResult op_bridge_polygons(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, uint32_t segments = 2, float twist_deg = 0.0f);
ModelingResult op_bridge_edges(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, uint32_t segments = 2);
ModelingResult op_collapse(const HalfEdgeMesh& mesh, const MeshSelection& sel);
ModelingResult op_remove_dissolve(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, SelectionMode mode);
ModelingResult op_split_disconnect(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, SelectionMode mode);
ModelingResult op_flip_normals(const HalfEdgeMesh& mesh, const MeshSelection& sel);
ModelingResult op_align_normals(const HalfEdgeMesh& mesh);
ModelingResult op_triple(const HalfEdgeMesh& mesh, const MeshSelection& sel);
ModelingResult op_spikey(const HalfEdgeMesh& mesh, const MeshSelection& sel, float spike_strength);
ModelingResult op_make_poly(const HalfEdgeMesh& mesh, const MeshSelection& sel);
ModelingResult op_tris_to_quads(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float max_angle_deg = 40.0f);
ModelingResult op_loop_circle(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float influence = 1.0f);

// --- Vertex Welding & Cleanup (Iter 17) ---
ModelingResult op_merge_vertices(const HalfEdgeMesh& mesh, float distance = 0.002f);
ModelingResult op_join_vertices(const HalfEdgeMesh& mesh, const MeshSelection& sel, bool average = true);
ModelingResult op_set_vertex_position(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, int axis, float value);
ModelingResult op_vertex_extrude(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, float shift, float width);
ModelingResult op_center_selection(const HalfEdgeMesh& mesh, const MeshSelection& sel);
ModelingResult op_mesh_cleanup(const HalfEdgeMesh& mesh, float weld_eps = 1.0e-4f);

// --- Symmetry & Radial Sweep (Iter 18) ---
ModelingResult op_mirror_mesh(
    const HalfEdgeMesh& mesh, int axis = 0, bool merge_seam = true, float offset = 0.0f);
ModelingResult op_radial_sweep(
    const HalfEdgeMesh& mesh, uint32_t steps = 16, float angle_deg = 360.0f,
    int axis = 1, float screw_offset = 0.0f);

// --- Deformers & Catmull-Clark Sub-D (Iter 19) ---
ModelingResult op_deform_push(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe, float distance);
ModelingResult op_deform_smooth(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe,
    uint32_t iterations = 4, float strength = 0.45f);
ModelingResult op_deform_bend(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe,
    float angle_deg = 45.0f, int axis = 1);
ModelingResult op_deform_twist(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe,
    float angle_deg = 60.0f, int axis = 1);
ModelingResult op_deform_taper(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe,
    float factor = -0.35f, int axis = 1);
ModelingResult op_deform_vortex(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe,
    float angle_deg = 90.0f, float radius = 2.0f);
ModelingResult op_deform_magnet(
    const HalfEdgeMesh& mesh, const MeshSelection& sel, const ToolPipe& pipe,
    const Vec3& offset);

void op_set_edge_crease(HalfEdgeMesh& mesh, const MeshSelection& sel, float weight);
ModelingResult op_subdivide_catmull_clark(
    const HalfEdgeMesh& mesh, uint32_t levels = 1, bool faceted = false);

// --- UV Projection ---
bool project_mesh_uvs(HalfEdgeMesh& mesh, const std::string& mode = "box");

} // namespace matcad
