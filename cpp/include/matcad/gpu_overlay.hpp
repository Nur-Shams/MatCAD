#pragma once

#include "matcad/ops.hpp"
#include "matcad/render_types.hpp"
#include "matcad/scene.hpp"

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace matcad {

struct PaneOverlayUiState {
    std::string active_tool_id;
    std::string active_tool_label;
    std::string active_tool_param_label;
    std::string active_tool_param_value;
    std::string active_handle_part;
    bool tool_has_handle = false;
    Vec3 handle_origin = Vec3::zero();
    Vec3 handle_axis = Vec3::unit_y();
    float handle_distance = 0.0f;

    std::string gizmo_mode = "none"; // "none", "move", "rotate", "scale", "combine"
    std::string hovered_gizmo_axis;
    std::string active_gizmo_axis;

    bool marquee_active = false;
    float marquee_x0 = 0.0f;
    float marquee_y0 = 0.0f;
    float marquee_x1 = 0.0f;
    float marquee_y1 = 0.0f;

    bool show_hud = true;
    std::string hud_mode_label;
    std::string hud_stats_text;
    std::string hud_backend_label;
    std::string hud_banner_text;
};

void append_gpu_transform_gizmo(
    std::vector<OverlayVertex>& tris,
    std::vector<OverlayVertex>& lines,
    const OrbitCamera& cam,
    int view_w,
    int view_h,
    const GizmoFrame& gizmo,
    const PaneOverlayUiState& ui);

void append_gpu_tool_handle(
    std::vector<OverlayVertex>& tris,
    std::vector<OverlayVertex>& lines,
    const OrbitCamera& cam,
    int view_w,
    int view_h,
    const PaneOverlayUiState& ui);

void append_gpu_marquee_and_hud(
    std::vector<OverlayVertex>& tris,
    std::vector<OverlayVertex>& lines,
    const OrbitCamera& cam,
    int view_w,
    int view_h,
    const PaneOverlayUiState& ui,
    const std::string& view_label);

} // namespace matcad
