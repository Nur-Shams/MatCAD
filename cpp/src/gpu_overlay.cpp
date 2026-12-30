#include "matcad/gpu_overlay.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace matcad {

namespace {

inline float srgb_to_lin(float c) {
    return std::pow(std::clamp(c, 0.0f, 1.0f), 2.2f);
}

inline std::array<float, 4> lin_rgba(float r, float g, float b, float a = 1.0f) {
    return {srgb_to_lin(r), srgb_to_lin(g), srgb_to_lin(b), a};
}

inline OverlayVertex make_ov(const Vec3& p, const std::array<float, 4>& c) {
    return OverlayVertex{{p.x, p.y, p.z}, {c[0], c[1], c[2], c[3]}};
}

struct ScreenProjector {
    Mat4 vp;
    Mat4 inv_vp;
    float w;
    float h;
    float near_ndc_z = 0.025f;

    ScreenProjector(const OrbitCamera& cam, int vw, int vh)
        : w(static_cast<float>(std::max(vw, 1))),
          h(static_cast<float>(std::max(vh, 1))) {
        float aspect = w / h;
        vp = cam.view_proj(aspect);
        inv_vp = vp.inverse();
    }

    bool project(const Vec3& p, float& sx, float& sy) const {
        Vec4 c = vp * Vec4{p.x, p.y, p.z, 1.0f};
        if (c.w <= 1.0e-5f) return false;
        float nx = c.x / c.w;
        float ny = c.y / c.w;
        sx = (nx * 0.5f + 0.5f) * w;
        sy = (0.5f - ny * 0.5f) * h;
        return std::isfinite(sx) && std::isfinite(sy);
    }

    Vec3 unproject(float sx, float sy, float z_bias = 0.0f) const {
        float nx = (2.0f * sx / w) - 1.0f;
        float ny = 1.0f - (2.0f * sy / h);
        float nz = std::clamp(near_ndc_z - z_bias, 0.002f, 0.25f);
        Vec4 wp = inv_vp * Vec4{nx, ny, nz, 1.0f};
        if (std::abs(wp.w) < 1.0e-6f) return Vec3::zero();
        return wp.xyz() / wp.w;
    }

    void push_quad(std::vector<OverlayVertex>& tris,
                   float x0, float y0, float x1, float y1,
                   float x2, float y2, float x3, float y3,
                   const std::array<float, 4>& col, float z_bias = 0.0f) const {
        Vec3 p0 = unproject(x0, y0, z_bias);
        Vec3 p1 = unproject(x1, y1, z_bias);
        Vec3 p2 = unproject(x2, y2, z_bias);
        Vec3 p3 = unproject(x3, y3, z_bias);
        tris.push_back(make_ov(p0, col));
        tris.push_back(make_ov(p1, col));
        tris.push_back(make_ov(p2, col));
        tris.push_back(make_ov(p0, col));
        tris.push_back(make_ov(p2, col));
        tris.push_back(make_ov(p3, col));
    }

    void push_rect(std::vector<OverlayVertex>& tris,
                   float x, float y, float rw, float rh,
                   const std::array<float, 4>& col, float z_bias = 0.0f) const {
        push_quad(tris, x, y, x + rw, y, x + rw, y + rh, x, y + rh, col, z_bias);
    }

    void push_line(std::vector<OverlayVertex>& tris,
                   float x0, float y0, float x1, float y1, float thick,
                   const std::array<float, 4>& col, float z_bias = 0.0f) const {
        float dx = x1 - x0;
        float dy = y1 - y0;
        float len = std::hypot(dx, dy);
        if (len < 0.25f) return;
        float hw = std::max(thick * 0.5f, 0.55f);
        float nx = (-dy / len) * hw;
        float ny = (dx / len) * hw;
        push_quad(tris, x0 + nx, y0 + ny, x1 + nx, y1 + ny,
                  x1 - nx, y1 - ny, x0 - nx, y0 - ny, col, z_bias);
    }

    void push_rect_outline(std::vector<OverlayVertex>& tris,
                           float x, float y, float rw, float rh, float thick,
                           const std::array<float, 4>& col, float z_bias = 0.0f) const {
        push_line(tris, x, y, x + rw, y, thick, col, z_bias);
        push_line(tris, x + rw, y, x + rw, y + rh, thick, col, z_bias);
        push_line(tris, x + rw, y + rh, x, y + rh, thick, col, z_bias);
        push_line(tris, x, y + rh, x, y, thick, col, z_bias);
    }

    void push_disc(std::vector<OverlayVertex>& tris,
                   float cx, float cy, float r, int segs,
                   const std::array<float, 4>& col, float z_bias = 0.0f) const {
        Vec3 pc = unproject(cx, cy, z_bias);
        for (int i = 0; i < segs; ++i) {
            float a0 = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(segs);
            float a1 = (2.0f * kPi * static_cast<float>(i + 1)) / static_cast<float>(segs);
            Vec3 p0 = unproject(cx + std::cos(a0) * r, cy + std::sin(a0) * r, z_bias);
            Vec3 p1 = unproject(cx + std::cos(a1) * r, cy + std::sin(a1) * r, z_bias);
            tris.push_back(make_ov(pc, col));
            tris.push_back(make_ov(p0, col));
            tris.push_back(make_ov(p1, col));
        }
    }

    void push_tri(std::vector<OverlayVertex>& tris,
                  float x0, float y0, float x1, float y1, float x2, float y2,
                  const std::array<float, 4>& col, float z_bias = 0.0f) const {
        Vec3 p0 = unproject(x0, y0, z_bias);
        Vec3 p1 = unproject(x1, y1, z_bias);
        Vec3 p2 = unproject(x2, y2, z_bias);
        tris.push_back(make_ov(p0, col));
        tris.push_back(make_ov(p1, col));
        tris.push_back(make_ov(p2, col));
    }

    void push_arrow_tip(std::vector<OverlayVertex>& tris,
                        float ox, float oy, float tx, float ty, float len, float half_w,
                        const std::array<float, 4>& col, float z_bias = 0.0f) const {
        float dx = tx - ox;
        float dy = ty - oy;
        float d = std::hypot(dx, dy);
        if (d < 1.0f) return;
        float ux = dx / d;
        float uy = dy / d;
        float px = -uy;
        float py = ux;
        float bx = tx - ux * len;
        float by = ty - uy * len;
        push_tri(tris, tx + ux * 2.0f, ty + uy * 2.0f,
                 bx + px * half_w, by + py * half_w,
                 bx - px * half_w, by - py * half_w, col, z_bias);
    }

    // Minimal 5x7 bitmap font (uppercase ASCII + digits + common HUD symbols)
    static const uint8_t* glyph_5x7(char raw_ch) {
        char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(raw_ch)));
        static const uint8_t G_SPACE[7] = {0, 0, 0, 0, 0, 0, 0};
        static const uint8_t G_DOT[7]   = {0, 0, 0, 0, 0, 6, 6};
        static const uint8_t G_COL[7]   = {0, 6, 6, 0, 6, 6, 0};
        static const uint8_t G_DASH[7]  = {0, 0, 0, 31, 0, 0, 0};
        static const uint8_t G_PLUS[7]  = {0, 4, 4, 31, 4, 4, 0};
        static const uint8_t G_SLASH[7] = {1, 2, 2, 4, 8, 8, 16};
        static const uint8_t G_PIPE[7]  = {4, 4, 4, 4, 4, 4, 4};
        static const uint8_t G_LP[7]    = {2, 4, 8, 8, 8, 4, 2};
        static const uint8_t G_RP[7]    = {8, 4, 2, 2, 2, 4, 8};
        static const uint8_t G_EQ[7]    = {0, 0, 31, 0, 31, 0, 0};
        static const uint8_t G_DEG[7]   = {6, 9, 6, 0, 0, 0, 0};
        static const uint8_t G_0[7] = {14, 17, 19, 21, 25, 17, 14};
        static const uint8_t G_1[7] = {4, 12, 4, 4, 4, 4, 14};
        static const uint8_t G_2[7] = {14, 17, 1, 6, 8, 16, 31};
        static const uint8_t G_3[7] = {30, 1, 1, 14, 1, 1, 30};
        static const uint8_t G_4[7] = {2, 6, 10, 18, 31, 2, 2};
        static const uint8_t G_5[7] = {31, 16, 30, 1, 1, 17, 14};
        static const uint8_t G_6[7] = {14, 16, 30, 17, 17, 17, 14};
        static const uint8_t G_7[7] = {31, 1, 2, 4, 8, 8, 8};
        static const uint8_t G_8[7] = {14, 17, 17, 14, 17, 17, 14};
        static const uint8_t G_9[7] = {14, 17, 17, 15, 1, 2, 12};
        static const uint8_t G_A[7] = {14, 17, 17, 31, 17, 17, 17};
        static const uint8_t G_B[7] = {30, 17, 17, 30, 17, 17, 30};
        static const uint8_t G_C[7] = {14, 17, 16, 16, 16, 17, 14};
        static const uint8_t G_D[7] = {28, 18, 17, 17, 17, 18, 28};
        static const uint8_t G_E[7] = {31, 16, 16, 30, 16, 16, 31};
        static const uint8_t G_F[7] = {31, 16, 16, 30, 16, 16, 16};
        static const uint8_t G_G[7] = {14, 17, 16, 23, 17, 17, 15};
        static const uint8_t G_H[7] = {17, 17, 17, 31, 17, 17, 17};
        static const uint8_t G_I[7] = {14, 4, 4, 4, 4, 4, 14};
        static const uint8_t G_J[7] = {7, 2, 2, 2, 18, 18, 12};
        static const uint8_t G_K[7] = {17, 18, 20, 24, 20, 18, 17};
        static const uint8_t G_L[7] = {16, 16, 16, 16, 16, 16, 31};
        static const uint8_t G_M[7] = {17, 27, 21, 21, 17, 17, 17};
        static const uint8_t G_N[7] = {17, 25, 21, 19, 17, 17, 17};
        static const uint8_t G_O[7] = {14, 17, 17, 17, 17, 17, 14};
        static const uint8_t G_P[7] = {30, 17, 17, 30, 16, 16, 16};
        static const uint8_t G_Q[7] = {14, 17, 17, 17, 21, 18, 13};
        static const uint8_t G_R[7] = {30, 17, 17, 30, 20, 18, 17};
        static const uint8_t G_S[7] = {15, 16, 16, 14, 1, 1, 30};
        static const uint8_t G_T[7] = {31, 4, 4, 4, 4, 4, 4};
        static const uint8_t G_U[7] = {17, 17, 17, 17, 17, 17, 14};
        static const uint8_t G_V[7] = {17, 17, 17, 17, 17, 10, 4};
        static const uint8_t G_W[7] = {17, 17, 17, 21, 21, 27, 17};
        static const uint8_t G_X[7] = {17, 17, 10, 4, 10, 17, 17};
        static const uint8_t G_Y[7] = {17, 17, 10, 4, 4, 4, 4};
        static const uint8_t G_Z[7] = {31, 1, 2, 4, 8, 16, 31};
        static const uint8_t G_UND[7] = {0, 0, 0, 0, 0, 0, 31};
        static const uint8_t G_PCT[7] = {25, 26, 2, 4, 8, 11, 19};
        static const uint8_t G_BUL[7] = {0, 0, 14, 14, 14, 0, 0};

        switch (ch) {
            case ' ': return G_SPACE;
            case '.': return G_DOT;
            case ',': return G_DOT;
            case ':': return G_COL;
            case '-': return G_DASH;
            case '+': return G_PLUS;
            case '/': return G_SLASH;
            case '|': return G_PIPE;
            case '(': return G_LP;
            case ')': return G_RP;
            case '=': return G_EQ;
            case '_': return G_UND;
            case '%': return G_PCT;
            case '*': return G_BUL;
            case '^': return G_DEG;
            case '0': return G_0; case '1': return G_1; case '2': return G_2;
            case '3': return G_3; case '4': return G_4; case '5': return G_5;
            case '6': return G_6; case '7': return G_7; case '8': return G_8;
            case '9': return G_9;
            case 'A': return G_A; case 'B': return G_B; case 'C': return G_C;
            case 'D': return G_D; case 'E': return G_E; case 'F': return G_F;
            case 'G': return G_G; case 'H': return G_H; case 'I': return G_I;
            case 'J': return G_J; case 'K': return G_K; case 'L': return G_L;
            case 'M': return G_M; case 'N': return G_N; case 'O': return G_O;
            case 'P': return G_P; case 'Q': return G_Q; case 'R': return G_R;
            case 'S': return G_S; case 'T': return G_T; case 'U': return G_U;
            case 'V': return G_V; case 'W': return G_W; case 'X': return G_X;
            case 'Y': return G_Y; case 'Z': return G_Z;
            default: return G_SPACE;
        }
    }

    void push_text(std::vector<OverlayVertex>& tris,
                   float x, float y, const std::string& text, float scale,
                   const std::array<float, 4>& col, float z_bias = 0.004f) const {
        float cx = x;
        float adv = 6.0f * scale;
        for (char ch : text) {
            if (static_cast<unsigned char>(ch) == 0xB7 || static_cast<unsigned char>(ch) == 0x95) {
                ch = '*';
            } else if (static_cast<unsigned char>(ch) > 127) {
                continue;
            }
            const uint8_t* rows = glyph_5x7(ch);
            for (int r = 0; r < 7; ++r) {
                uint8_t bits = rows[r];
                for (int c = 0; c < 5; ++c) {
                    if (bits & (1u << (4 - c))) {
                        push_rect(tris, cx + c * scale, y + r * scale, scale, scale, col, z_bias);
                    }
                }
            }
            cx += adv;
        }
    }
};

} // namespace

void append_gpu_transform_gizmo(
    std::vector<OverlayVertex>& tris,
    std::vector<OverlayVertex>& /*lines*/,
    const OrbitCamera& cam,
    int view_w,
    int view_h,
    const GizmoFrame& gizmo,
    const PaneOverlayUiState& ui) {
    if (!gizmo.visible || ui.gizmo_mode == "none" || ui.gizmo_mode.empty()) return;

    ScreenProjector proj(cam, view_w, view_h);
    float ox = 0.0f, oy = 0.0f;
    if (!proj.project(gizmo.origin, ox, oy)) return;

    float dist = (cam.eye() - gizmo.origin).length();
    float world_len = std::max(dist * 0.16f, 0.25f);
    std::string active = ui.active_gizmo_axis.empty() ? ui.hovered_gizmo_axis : ui.active_gizmo_axis;

    auto col_for = [&](const char* axis, std::array<float, 3> base_rgb) {
        if (active == axis) return lin_rgba(0.96f, 0.98f, 1.0f, 1.0f);
        return lin_rgba(base_rgb[0], base_rgb[1], base_rgb[2], 1.0f);
    };

    const std::array<float, 3> red{0.92f, 0.30f, 0.34f};
    const std::array<float, 3> green{0.34f, 0.84f, 0.42f};
    const std::array<float, 3> blue{0.36f, 0.72f, 1.00f};
    const std::array<float, 3> sky{0.56f, 0.84f, 1.00f};

    bool is_combined = (ui.gizmo_mode == "combined" || ui.gizmo_mode == "combine");
    bool show_move = (ui.gizmo_mode == "move" || ui.gizmo_mode == "element_move" || is_combined);
    bool show_rot = (ui.gizmo_mode == "rotate" || is_combined);
    bool show_scale = (ui.gizmo_mode == "scale" || is_combined);

    if (show_rot) {
        float ring_r = world_len * (is_combined ? 0.90f : 0.78f);
        auto draw_ring = [&](const char* name, const Vec3& u, const Vec3& v, std::array<float, 3> rgb) {
            auto c = col_for(name, rgb);
            float lw = (active == name) ? 3.2f : 2.1f;
            constexpr int kSegs = 48;
            float px0 = 0.0f, py0 = 0.0f;
            bool ok0 = false;
            for (int i = 0; i <= kSegs; ++i) {
                float a = (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(kSegs);
                Vec3 wp = gizmo.origin + (u * std::cos(a) + v * std::sin(a)) * ring_r;
                float px1 = 0.0f, py1 = 0.0f;
                bool ok1 = proj.project(wp, px1, py1);
                if (ok0 && ok1) proj.push_line(tris, px0, py0, px1, py1, lw, c, 0.002f);
                px0 = px1; py0 = py1; ok0 = ok1;
            }
        };
        draw_ring("rx", gizmo.axis_y, gizmo.axis_z, red);
        draw_ring("ry", gizmo.axis_x, gizmo.axis_z, green);
        draw_ring("rz", gizmo.axis_x, gizmo.axis_y, blue);
    }

    auto draw_axis = [&](const char* name, const Vec3& dir, std::array<float, 3> rgb) {
        float ax_len = world_len * (is_combined ? 1.18f : 1.0f);
        float tx = 0.0f, ty = 0.0f;
        if (!proj.project(gizmo.origin + dir * ax_len, tx, ty)) return;
        auto c = col_for(name, rgb);
        float lw = (active == name) ? 4.0f : 2.8f;
        proj.push_line(tris, ox, oy, tx, ty, lw, c, 0.003f);
        if (show_move) {
            proj.push_arrow_tip(tris, ox, oy, tx, ty, 13.0f, 5.5f, c, 0.004f);
        }
        if (show_scale && !show_move) {
            proj.push_rect(tris, tx - 5.0f, ty - 5.0f, 10.0f, 10.0f, c, 0.004f);
        } else if (show_scale && show_move) {
            float sx = ox + (tx - ox) * 0.72f;
            float sy = oy + (ty - oy) * 0.72f;
            proj.push_rect(tris, sx - 4.0f, sy - 4.0f, 8.0f, 8.0f, c, 0.004f);
        }
        float dx = tx - ox;
        float dy = ty - oy;
        float dl = std::hypot(dx, dy);
        if (dl > 12.0f) {
            proj.push_text(tris, tx + (dx / dl) * 9.0f - 3.0f, ty + (dy / dl) * 9.0f - 4.0f,
                           std::string(1, static_cast<char>(std::toupper(name[0]))), 1.35f, c, 0.005f);
        }
    };

    if (show_move || show_scale) {
        auto draw_plane = [&](const char* name, const Vec3& a, const Vec3& b, std::array<float, 3> rgb) {
            float s0 = world_len * 0.24f;
            float s1 = world_len * 0.42f;
            float p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y;
            if (!proj.project(gizmo.origin + a * s0 + b * s0, p0x, p0y)) return;
            if (!proj.project(gizmo.origin + a * s1 + b * s0, p1x, p1y)) return;
            if (!proj.project(gizmo.origin + a * s1 + b * s1, p2x, p2y)) return;
            if (!proj.project(gizmo.origin + a * s0 + b * s1, p3x, p3y)) return;
            auto fill = lin_rgba(rgb[0], rgb[1], rgb[2], (active == name) ? 0.55f : 0.22f);
            auto edge = col_for(name, rgb);
            proj.push_quad(tris, p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y, fill, 0.002f);
            proj.push_line(tris, p0x, p0y, p1x, p1y, 1.5f, edge, 0.0025f);
            proj.push_line(tris, p1x, p1y, p2x, p2y, 1.5f, edge, 0.0025f);
            proj.push_line(tris, p2x, p2y, p3x, p3y, 1.5f, edge, 0.0025f);
            proj.push_line(tris, p3x, p3y, p0x, p0y, 1.5f, edge, 0.0025f);
        };
        draw_plane("xy", gizmo.axis_x, gizmo.axis_y, blue);
        draw_plane("yz", gizmo.axis_y, gizmo.axis_z, red);
        draw_plane("xz", gizmo.axis_x, gizmo.axis_z, green);

        draw_axis("x", gizmo.axis_x, red);
        draw_axis("y", gizmo.axis_y, green);
        draw_axis("z", gizmo.axis_z, blue);
    }

    auto center_col = (active == "xyz") ? lin_rgba(1.0f, 1.0f, 1.0f, 1.0f) : lin_rgba(sky[0], sky[1], sky[2], 0.92f);
    proj.push_disc(tris, ox, oy, 5.2f, 14, center_col, 0.005f);
}

void append_gpu_tool_handle(
    std::vector<OverlayVertex>& tris,
    std::vector<OverlayVertex>& /*lines*/,
    const OrbitCamera& cam,
    int view_w,
    int view_h,
    const PaneOverlayUiState& ui) {
    if (!ui.tool_has_handle) return;

    ScreenProjector proj(cam, view_w, view_h);
    float dist = (cam.eye() - ui.handle_origin).length();
    float hlen = std::max(ui.handle_distance, dist * 0.14f);
    Vec3 tip = ui.handle_origin + ui.handle_axis.normalized() * hlen;

    float ox, oy, tx, ty;
    if (!proj.project(ui.handle_origin, ox, oy) || !proj.project(tip, tx, ty)) return;

    bool active = !ui.active_handle_part.empty();
    auto shaft = active ? lin_rgba(0.95f, 0.98f, 1.0f, 1.0f) : lin_rgba(0.36f, 0.72f, 1.0f, 0.98f);
    auto base_dot = lin_rgba(0.86f, 0.90f, 0.96f, 0.95f);

    proj.push_line(tris, ox, oy, tx, ty, active ? 3.8f : 2.8f, shaft, 0.004f);
    proj.push_disc(tris, ox, oy, 4.5f, 12, base_dot, 0.0045f);
    proj.push_arrow_tip(tris, ox, oy, tx, ty, 13.0f, 5.5f, shaft, 0.005f);

    std::string label = ui.active_tool_param_label;
    if (!ui.active_tool_param_value.empty()) {
        if (!label.empty()) label += ": ";
        label += ui.active_tool_param_value;
    }
    if (!label.empty()) {
        float lx = tx + 10.0f;
        float ly = ty - 14.0f;
        float lw = static_cast<float>(label.size()) * 7.8f + 12.0f;
        proj.push_rect(tris, lx, ly, lw, 16.0f, lin_rgba(0.08f, 0.10f, 0.13f, 0.85f), 0.0045f);
        proj.push_rect_outline(tris, lx, ly, lw, 16.0f, 1.0f, lin_rgba(0.36f, 0.72f, 1.0f, 0.65f), 0.0048f);
        proj.push_text(tris, lx + 6.0f, ly + 4.5f, label, 1.25f, lin_rgba(0.92f, 0.95f, 0.98f, 1.0f), 0.0052f);
    }
}

void append_gpu_marquee_and_hud(
    std::vector<OverlayVertex>& tris,
    std::vector<OverlayVertex>& /*lines*/,
    const OrbitCamera& cam,
    int view_w,
    int view_h,
    const PaneOverlayUiState& ui,
    const std::string& view_label) {
    ScreenProjector proj(cam, view_w, view_h);

    if (ui.marquee_active) {
        float x0 = std::min(ui.marquee_x0, ui.marquee_x1);
        float y0 = std::min(ui.marquee_y0, ui.marquee_y1);
        float rw = std::abs(ui.marquee_x1 - ui.marquee_x0);
        float rh = std::abs(ui.marquee_y1 - ui.marquee_y0);
        proj.push_rect(tris, x0, y0, rw, rh, lin_rgba(0.36f, 0.72f, 1.0f, 0.14f), 0.005f);
        proj.push_rect_outline(tris, x0, y0, rw, rh, 1.3f, lin_rgba(0.45f, 0.78f, 1.0f, 0.90f), 0.0055f);
    }

    if (!ui.show_hud) return;

    // Bottom-right axis tripod
    float cx = static_cast<float>(view_w) - 42.0f;
    float cy = static_cast<float>(view_h) - 42.0f;
    Mat4 vm = cam.view_matrix();
    auto draw_tripod = [&](const Vec3& axis, std::array<float, 3> rgb, const char* lbl) {
        Vec3 vd = vm.transform_vector3(axis);
        float ex = cx + vd.x * 24.0f;
        float ey = cy - vd.y * 24.0f;
        auto c = lin_rgba(rgb[0], rgb[1], rgb[2], 0.95f);
        proj.push_line(tris, cx, cy, ex, ey, 2.0f, c, 0.005f);
        proj.push_disc(tris, ex, ey, 3.0f, 10, c, 0.0055f);
        proj.push_text(tris, cx + vd.x * 32.0f - 3.0f, cy - vd.y * 32.0f - 4.0f, lbl, 1.25f, c, 0.006f);
    };
    draw_tripod(Vec3::unit_x(), {0.92f, 0.30f, 0.34f}, "X");
    draw_tripod(Vec3::unit_y(), {0.34f, 0.84f, 0.42f}, "Y");
    draw_tripod(Vec3::unit_z(), {0.36f, 0.72f, 1.00f}, "Z");
    proj.push_disc(tris, cx, cy, 2.4f, 8, lin_rgba(0.75f, 0.80f, 0.86f, 0.90f), 0.0058f);

    // Top-left compact view + stats HUD
    auto txt_col = lin_rgba(0.84f, 0.87f, 0.91f, 0.92f);
    auto sub_col = lin_rgba(0.58f, 0.64f, 0.72f, 0.88f);
    float ty = 10.0f;
    if (!view_label.empty()) {
        proj.push_text(tris, 10.0f, ty, view_label, 1.25f, txt_col, 0.006f);
        ty += 13.0f;
    }
    if (!ui.hud_stats_text.empty()) {
        proj.push_text(tris, 10.0f, ty, ui.hud_stats_text, 1.15f, sub_col, 0.006f);
    }

    // Bottom-left active mode + backend badge
    if (!ui.hud_mode_label.empty() || !ui.hud_backend_label.empty()) {
        std::string b_line = ui.hud_mode_label;
        if (!ui.hud_backend_label.empty()) {
            if (!b_line.empty()) b_line += " | ";
            b_line += ui.hud_backend_label;
        }
        proj.push_text(tris, 10.0f, static_cast<float>(view_h) - 18.0f, b_line, 1.15f, sub_col, 0.006f);
    }

    // Top-center banner (e.g. active interactive tool hint)
    if (!ui.hud_banner_text.empty()) {
        float bw = static_cast<float>(ui.hud_banner_text.size()) * 7.2f + 18.0f;
        float bx = (static_cast<float>(view_w) - bw) * 0.5f;
        float by = 8.0f;
        proj.push_rect(tris, bx, by, bw, 17.0f, lin_rgba(0.08f, 0.10f, 0.13f, 0.82f), 0.005f);
        proj.push_rect_outline(tris, bx, by, bw, 17.0f, 1.0f, lin_rgba(0.36f, 0.72f, 1.0f, 0.60f), 0.0054f);
        proj.push_text(tris, bx + 9.0f, by + 5.0f, ui.hud_banner_text, 1.2f, lin_rgba(0.88f, 0.94f, 1.0f, 1.0f), 0.006f);
    }
}

} // namespace matcad
