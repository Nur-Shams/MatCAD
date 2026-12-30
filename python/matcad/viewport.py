"""Qt 6.10.3 Multi-Viewport Vulkan / DirectX 12 Pane & Canvas with Interactive 3D Transform Gizmos & Marquee Box Select."""

from __future__ import annotations

import math
import sys
import time
from pathlib import Path
from typing import Any

from PySide6.QtCore import QPointF, QRect, QRectF, QSize, Qt, QTimer, Signal
from PySide6.QtGui import (
    QColor,
    QFont,
    QGuiApplication,
    QImage,
    QKeyEvent,
    QMouseEvent,
    QPainter,
    QPen,
    QPolygonF,
    QWheelEvent,
    QWindow,
)
from PySide6.QtWidgets import QButtonGroup, QComboBox, QFrame, QHBoxLayout, QToolButton, QVBoxLayout, QWidget

from .icons import get_icon


SUPPORTED_DROP_EXTS = {".obj", ".stl", ".gltf", ".glb"}


class _NativeSwapchainWindow(QWindow):
    """Direct HWND child window for zero-readback Vulkan VkSurfaceKHR / DXGI swapchain presentation."""

    def __init__(self, host: "ViewportWidget") -> None:
        super().__init__()
        self._host = host
        self.setFlags(Qt.WindowType.FramelessWindowHint)

    def mousePressEvent(self, event: QMouseEvent) -> None:
        self._host.mousePressEvent(event)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:
        self._host.mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        self._host.mouseReleaseEvent(event)

    def wheelEvent(self, event: QWheelEvent) -> None:
        self._host.wheelEvent(event)

    def keyPressEvent(self, event: QKeyEvent) -> None:
        self._host.keyPressEvent(event)

    def exposeEvent(self, _event) -> None:
        if self.isExposed():
            self._host.request_render()

    def resizeEvent(self, event) -> None:
        super().resizeEvent(event)
        self._host.request_render()

VIEW_OPTIONS: list[tuple[str, str]] = [
    ("Perspective", "perspective"),
    ("Top", "top"),
    ("Bottom", "bottom"),
    ("Front", "front"),
    ("Back", "back"),
    ("Right", "right"),
    ("Left", "left"),
]

SHADING_OPTIONS: list[tuple[str, str]] = [
    ("Solid (Blender)", "solid"),
    ("Advanced (PBR)", "pbr"),
    ("Default (Modo Clay)", "clay"),
    ("Maya Shaded + Wire", "shaded_wire"),
    ("Wireframe", "wireframe"),
]


def _dist_point_segment(px: float, py: float, ax: float, ay: float, bx: float, by: float) -> float:
    dx, dy = bx - ax, by - ay
    l2 = dx * dx + dy * dy
    if l2 <= 1e-6:
        return math.hypot(px - ax, py - ay)
    t = max(0.0, min(1.0, ((px - ax) * dx + (py - ay) * dy) / l2))
    return math.hypot(px - (ax + t * dx), py - (ay + t * dy))


def _point_in_quad(px: float, py: float, pts: list[list[float]]) -> bool:
    if len(pts) < 4:
        return False
    poly = QPolygonF([QPointF(p[0], p[1]) for p in pts])
    return poly.containsPoint(QPointF(px, py), Qt.FillRule.OddEvenFill)


class ViewportWidget(QWidget):
    """Interactive 3D viewport canvas with C++20 VRAM rendering, 3D Transform Gizmos, and Marquee Box Select."""

    stats_updated = Signal(dict)
    pick_completed = Signal(dict)
    transform_changed = Signal(bool)  # True when committed, False during live drag
    tool_params_updated = Signal(dict)
    tool_commit_requested = Signal()
    tool_cancel_requested = Signal()
    delete_requested = Signal()
    files_dropped = Signal(list)
    log_message = Signal(str)
    activated = Signal(int)
    view_changed = Signal(int, str)

    def __init__(self, session: Any, pane_id: int = 0, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._session = session
        self._pane_id = int(pane_id)
        self.setMinimumSize(160, 110)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setMouseTracking(True)
        self.setAcceptDrops(True)

        self._last_pos = QPointF()
        self._press_pos = QPointF()
        self._drag_mode: str | None = None  # "orbit" | "pan" | "zoom" | "gizmo" | "tool_handle" | "marquee"
        self._hovered_gizmo_axis: str | None = None
        self._active_gizmo_axis: str | None = None
        self._gizmo_cache: dict[str, Any] = {}
        self._tool_handle_cache: dict[str, Any] = {}
        self._hovered_tool_handle: str | None = None
        self._active_tool_handle: str | None = None
        self._marquee_start = QPointF()
        self._marquee_cur = QPointF()
        self._marquee_active = False

        self._dirty = True
        self._last_qimage: QImage | None = None
        self._last_stats: dict[str, Any] = {}
        self._last_pick_ms: float = 0.0
        self._smoothed_fps: float = 60.0
        self._active_tool_label: str = "Move (W)"
        self._orbit_sens: float = 1.0
        self._zoom_sens: float = 1.0
        self._compact_hud: bool = False
        self._native_swapchain_enabled: bool = False
        self._native_window: _NativeSwapchainWindow | None = None
        self._native_container: QWidget | None = None

        self._frame_timer = QTimer(self)
        self._frame_timer.setInterval(8)  # 120Hz capable when dirty; 0% CPU when idle
        self._frame_timer.timeout.connect(self._tick)
        self._frame_timer.start()

    @property
    def pane_id(self) -> int:
        return self._pane_id

    def set_compact_hud(self, compact: bool) -> None:
        if self._compact_hud != compact:
            self._compact_hud = compact
            self.update()

    def set_refresh_interval_ms(self, ms: int) -> None:
        self._frame_timer.setInterval(max(4, int(ms)))

    def set_input_sensitivity(self, orbit: float, zoom: float) -> None:
        self._orbit_sens = max(0.1, float(orbit))
        self._zoom_sens = max(0.1, float(zoom))

    def set_active_tool_label(self, label: str) -> None:
        self._active_tool_label = label
        self.update()

    def _teardown_native_surface(self) -> None:
        if hasattr(self._session, "detach_pane_native_surface"):
            self._session.detach_pane_native_surface(self._pane_id)
        if self._native_container is not None:
            self._native_container.hide()
            self._native_container.deleteLater()
            self._native_container = None
        self._native_window = None

    def set_native_swapchain_enabled(self, enabled: bool) -> None:
        self._native_swapchain_enabled = bool(enabled)
        can_native = (
            self._native_swapchain_enabled
            and sys.platform == "win32"
            and QGuiApplication.platformName() == "windows"
            and hasattr(self._session, "attach_pane_native_surface")
        )
        if not can_native:
            if self._native_container is not None:
                self._teardown_native_surface()
            return
        if self._native_container is not None and self._session.has_pane_native_surface(self._pane_id):
            return
        self._teardown_native_surface()
        try:
            win = _NativeSwapchainWindow(self)
            container = QWidget.createWindowContainer(win, self)
            container.setGeometry(self.rect())
            container.show()
            dpr = max(float(self.devicePixelRatioF()), 1.0)
            w = max(int(self.width() * dpr), 64)
            h = max(int(self.height() * dpr), 64)
            if self._session.attach_pane_native_surface(self._pane_id, int(win.winId()), w, h):
                self._native_window = win
                self._native_container = container
                self._dirty = True
            else:
                container.deleteLater()
        except Exception:
            self._teardown_native_surface()

    def closeEvent(self, event) -> None:
        self._teardown_native_surface()
        super().closeEvent(event)

    def request_render(self) -> None:
        self._dirty = True

    def render_now(self) -> dict[str, Any]:
        """Renders via direct Win32 HWND swapchain when active, else zero-copy C++ memoryview -> QImage."""
        dpr = max(float(self.devicePixelRatioF()), 1.0)
        w = max(int(self.width() * dpr), 64)
        h = max(int(self.height() * dpr), 64)

        t0 = time.perf_counter()
        use_native = (
            self._native_container is not None
            and hasattr(self._session, "has_pane_native_surface")
            and self._session.has_pane_native_surface(self._pane_id)
        )
        if use_native:
            sel = self._session.selection_counts()
            stats_line = f"{self._smoothed_fps:.0f} FPS | {self._last_stats.get('triangles', 0):,} TRIS | {sel.get('items', 0)} ITEMS"
            self._session.set_pane_overlay_ui_state(self._pane_id, {
                "gizmo_mode": self._session.get_transform_tool(),
                "hovered_gizmo_axis": self._hovered_gizmo_axis or "",
                "active_gizmo_axis": self._active_gizmo_axis or "",
                "active_handle_part": self._active_tool_handle or self._hovered_tool_handle or "",
                "marquee_active": bool(self._marquee_active),
                "marquee_x0": float(self._marquee_start.x() * dpr),
                "marquee_y0": float(self._marquee_start.y() * dpr),
                "marquee_x1": float(self._marquee_cur.x() * dpr),
                "marquee_y1": float(self._marquee_cur.y() * dpr),
                "show_hud": not self._compact_hud,
                "hud_mode_label": f"{self._session.get_selection_mode().upper()} | {self._active_tool_label}",
                "hud_stats_text": stats_line,
                "hud_backend_label": self._session.backend_info().get("backend_name", "GPU").upper(),
            })
            stats = self._session.render_pane_native(self._pane_id, w, h)
            dt = max(time.perf_counter() - t0, 1e-4)
            inst_fps = min(1.0 / dt, 999.0)
            self._smoothed_fps = self._smoothed_fps * 0.85 + inst_fps * 0.15
            stats["fps"] = self._smoothed_fps
            self._last_stats = stats
            self._dirty = False
            self.stats_updated.emit(stats)
            return stats

        rgba_mv, rw, rh, stats = self._session.render_pane(self._pane_id, w, h)
        dt = max(time.perf_counter() - t0, 1e-4)
        inst_fps = min(1.0 / dt, 999.0)
        self._smoothed_fps = self._smoothed_fps * 0.85 + inst_fps * 0.15
        stats["fps"] = self._smoothed_fps

        img_view = QImage(rgba_mv, rw, rh, rw * 4, QImage.Format.Format_RGBA8888)
        self._last_qimage = img_view.copy()
        self._last_stats = stats
        self._dirty = False
        self.stats_updated.emit(stats)
        self.update()
        return stats

    def _tick(self) -> None:
        if self._dirty and self.isVisible():
            self.render_now()

    def resizeEvent(self, event) -> None:
        super().resizeEvent(event)
        if self._native_container is not None:
            self._native_container.setGeometry(self.rect())
        self._dirty = True

    def _screen_to_ndc(self, pos: QPointF) -> tuple[float, float, float]:
        w = max(float(self.width()), 1.0)
        h = max(float(self.height()), 1.0)
        ndc_x = (pos.x() / w) * 2.0 - 1.0
        ndc_y = 1.0 - (pos.y() / h) * 2.0
        return ndc_x, ndc_y, w / h

    def _hit_test_gizmo(self, pos: QPointF) -> str | None:
        g = self._session.get_gizmo_screen_data(self._pane_id, float(self.width()), float(self.height()))
        self._gizmo_cache = g
        if not g.get("visible"):
            return None

        tool = g.get("tool", "none")
        px, py = pos.x(), pos.y()
        ox, oy = g["origin_px"]
        xx, xy = g["x_px"]
        yx, yy = g["y_px"]
        zx, zy = g["z_px"]
        sxx, sxy = g["sx_px"]
        syx, syy = g["sy_px"]
        szx, szy = g["sz_px"]

        # 1. Center handle first
        if math.hypot(px - ox, py - oy) <= 11.0:
            if tool in ("scale", "combined"):
                return "scale_uniform"
            if tool == "move":
                return "move_free"
            if tool == "rotate":
                return "rotate_screen"

        # 2. Scale cube tips (in Scale or Combined mode)
        if tool in ("scale", "combined"):
            for name, tx, ty in [("scale_x", sxx, sxy), ("scale_y", syx, syy), ("scale_z", szx, szy)]:
                if math.hypot(px - tx, py - ty) <= 11.0:
                    return name
            if tool == "scale":
                for name, tx, ty in [("scale_x", sxx, sxy), ("scale_y", syx, syy), ("scale_z", szx, szy)]:
                    if _dist_point_segment(px, py, ox, oy, tx, ty) <= 8.5:
                        return name

        # 3. Planar Move squares (Move or Combined)
        if tool in ("move", "combined"):
            for name, qkey in [("move_xy", "xy_quad"), ("move_yz", "yz_quad"), ("move_xz", "xz_quad")]:
                if _point_in_quad(px, py, g.get(qkey, [])):
                    return name

        # 4. Move axis shafts + arrowheads (Move or Combined)
        if tool in ("move", "combined"):
            best_m = None
            best_d = 9.5
            for name, tx, ty in [("move_x", xx, xy), ("move_y", yx, yy), ("move_z", zx, zy)]:
                d = _dist_point_segment(px, py, ox, oy, tx, ty)
                if d < best_d:
                    best_d = d
                    best_m = name
            if best_m:
                return best_m

        # 5. Rotation rings (Rotate or Combined)
        if tool in ("rotate", "combined"):
            best_r = None
            best_d = 8.5
            for name, rkey in [("rotate_x", "rot_x_pts"), ("rotate_y", "rot_y_pts"), ("rotate_z", "rot_z_pts")]:
                pts = g.get(rkey, [])
                for i in range(len(pts) - 1):
                    d = _dist_point_segment(px, py, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1])
                    if d < best_d:
                        best_d = d
                        best_r = name
            if best_r:
                return best_r

        return None

    def _hit_test_tool_handle(self, pos: QPointF) -> str | None:
        h = self._session.get_tool_handle_screen_data(self._pane_id, float(self.width()), float(self.height()))
        self._tool_handle_cache = h
        if not h.get("visible"):
            return None
        px, py = pos.x(), pos.y()
        ox, oy = h["origin_px"]
        if h.get("has_primary"):
            tx, ty = h["primary_px"]
            if math.hypot(px - tx, py - ty) <= 14.0 or _dist_point_segment(px, py, ox, oy, tx, ty) <= 10.0:
                return "primary"
        if h.get("has_secondary"):
            sx, sy = h["secondary_px"]
            if math.hypot(px - sx, py - sy) <= 14.0 or _dist_point_segment(px, py, ox, oy, sx, sy) <= 10.0:
                return "secondary"
        if h.get("has_angle_ring"):
            pts = h.get("ring_pts", [])
            for i in range(len(pts) - 1):
                if _dist_point_segment(px, py, pts[i][0], pts[i][1], pts[i + 1][0], pts[i + 1][1]) <= 9.0:
                    return "primary"
        return None

    def keyPressEvent(self, event: QKeyEvent) -> None:
        key = event.key()
        if key in (Qt.Key.Key_Return, Qt.Key.Key_Enter) and self._session.is_interactive_tool_active():
            self.tool_commit_requested.emit()
            event.accept()
            return
        if key == Qt.Key.Key_Escape:
            if self._drag_mode == "gizmo":
                self._session.end_gizmo_drag(False)
                self._drag_mode = None
                self._active_gizmo_axis = None
                self.transform_changed.emit(True)
                self._dirty = True
                event.accept()
                return
            if self._drag_mode == "tool_handle":
                self._session.end_tool_handle_drag()
                self._drag_mode = None
                self._active_tool_handle = None
                self.setCursor(Qt.CursorShape.ArrowCursor)
                self.tool_cancel_requested.emit()
                event.accept()
                return
            if self._session.is_interactive_tool_active():
                self.tool_cancel_requested.emit()
                event.accept()
                return
        if key == Qt.Key.Key_Delete:
            self.delete_requested.emit()
            event.accept()
            return
        super().keyPressEvent(event)

    def mousePressEvent(self, event: QMouseEvent) -> None:
        self.setFocus()
        self.activated.emit(self._pane_id)
        self._last_pos = event.position()
        self._press_pos = event.position()
        mods = event.modifiers()
        btn = event.button()

        # Cancel active gizmo drag on RMB click
        if btn == Qt.MouseButton.RightButton and self._drag_mode == "gizmo":
            self._session.end_gizmo_drag(False)
            self._drag_mode = None
            self._active_gizmo_axis = None
            self.transform_changed.emit(True)
            self._dirty = True
            event.accept()
            return

        # Modo & Maya Alt+Mouse navigation
        if mods & Qt.KeyboardModifier.AltModifier:
            if btn == Qt.MouseButton.LeftButton and (mods & Qt.KeyboardModifier.ShiftModifier):
                self._drag_mode = "pan"
            elif btn == Qt.MouseButton.LeftButton:
                self._drag_mode = "orbit"
            elif btn == Qt.MouseButton.MiddleButton:
                self._drag_mode = "pan"
            elif btn == Qt.MouseButton.RightButton:
                self._drag_mode = "zoom"
            event.accept()
            return

        if btn == Qt.MouseButton.MiddleButton:
            self._drag_mode = "pan"
            event.accept()
            return

        if btn == Qt.MouseButton.LeftButton:
            ndc_x, ndc_y, aspect = self._screen_to_ndc(event.position())

            # 0. Active Interactive Tool Handle or Modo-style viewport haul drag
            if self._session.is_interactive_tool_active():
                part = self._hit_test_tool_handle(event.position()) or "haul"
                if self._session.begin_tool_handle_drag(self._pane_id, part, ndc_x, ndc_y, aspect):
                    self._drag_mode = "tool_handle"
                    self._active_tool_handle = part
                    self.setCursor(Qt.CursorShape.ClosedHandCursor)
                    self.update()
                    event.accept()
                    return

            # 1. Element Move (T): grab & drag component directly under cursor
            if self._session.get_transform_tool() == "element_move":
                if self._session.begin_element_move(self._pane_id, ndc_x, ndc_y, aspect):
                    self._drag_mode = "gizmo"
                    self._active_gizmo_axis = "move_free"
                    self.pick_completed.emit({"hit": True})
                    self._dirty = True
                    event.accept()
                    return

            # 2. Check 3D Transform Gizmo Handle hit first!
            hit_axis = self._hit_test_gizmo(event.position())
            if hit_axis is not None:
                if self._session.begin_gizmo_drag(self._pane_id, hit_axis, ndc_x, ndc_y, aspect):
                    self._drag_mode = "gizmo"
                    self._active_gizmo_axis = hit_axis
                    self.update()
                    event.accept()
                    return

            # 3. Otherwise arm Marquee Box Select (becomes click-pick if released without dragging >4px)
            self._drag_mode = "marquee"
            self._marquee_start = event.position()
            self._marquee_cur = event.position()
            self._marquee_active = False
            event.accept()
            return

        super().mousePressEvent(event)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:
        pos = event.position()
        dx = pos.x() - self._last_pos.x()
        dy = pos.y() - self._last_pos.y()
        self._last_pos = pos

        if self._drag_mode == "tool_handle":
            ndc_x, ndc_y, aspect = self._screen_to_ndc(pos)
            snap_override = bool(event.modifiers() & Qt.KeyboardModifier.ControlModifier)
            res = self._session.update_tool_handle_drag(self._pane_id, ndc_x, ndc_y, aspect, snap_override)
            self._dirty = True
            if res.get("ok"):
                self.tool_params_updated.emit(res.get("params", {}))
            event.accept()
            return

        if self._drag_mode == "gizmo":
            ndc_x, ndc_y, aspect = self._screen_to_ndc(pos)
            snap_override = bool(event.modifiers() & Qt.KeyboardModifier.ControlModifier)
            self._session.update_gizmo_drag(self._pane_id, ndc_x, ndc_y, aspect, snap_override)
            self._dirty = True
            self.transform_changed.emit(False)
            event.accept()
            return

        if self._drag_mode == "marquee":
            self._marquee_cur = pos
            if math.hypot(pos.x() - self._marquee_start.x(), pos.y() - self._marquee_start.y()) >= 5.0:
                self._marquee_active = True
            self.update()
            event.accept()
            return

        if self._drag_mode == "orbit":
            prev_view = self._session.get_pane_view(self._pane_id)
            self._session.pane_camera_orbit(
                self._pane_id, dx * 0.0075 * self._orbit_sens, dy * 0.0075 * self._orbit_sens
            )
            new_view = self._session.get_pane_view(self._pane_id)
            if new_view != prev_view:
                self.view_changed.emit(self._pane_id, new_view)
            self._dirty = True
            event.accept()
            return
        if self._drag_mode == "pan":
            self._session.pane_camera_pan(self._pane_id, dx, dy)
            self._dirty = True
            event.accept()
            return
        if self._drag_mode == "zoom":
            self._session.pane_camera_zoom(self._pane_id, (dx - dy) * 2.2 * self._zoom_sens)
            self._dirty = True
            event.accept()
            return

        # Hover handle / gizmo feedback (lightweight overlay repaint only — zero GPU cost!)
        if self._drag_mode is None:
            if self._session.is_interactive_tool_active():
                hov_t = self._hit_test_tool_handle(pos)
                if hov_t != self._hovered_tool_handle:
                    self._hovered_tool_handle = hov_t
                    self.setCursor(Qt.CursorShape.OpenHandCursor if hov_t else Qt.CursorShape.CrossCursor)
                    self.update()
            else:
                hov = self._hit_test_gizmo(pos)
                if hov != self._hovered_gizmo_axis:
                    self._hovered_gizmo_axis = hov
                    self.setCursor(Qt.CursorShape.OpenHandCursor if hov else Qt.CursorShape.ArrowCursor)
                    self.update()

        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        mods = event.modifiers()
        if self._drag_mode == "tool_handle":
            res = self._session.end_tool_handle_drag()
            self._drag_mode = None
            self._active_tool_handle = None
            self.setCursor(Qt.CursorShape.ArrowCursor)
            if res.get("ok"):
                self.tool_params_updated.emit(res.get("params", {}))
            self._dirty = True
            self.update()
            event.accept()
            return

        if self._drag_mode == "gizmo":
            self._session.end_gizmo_drag(True)
            self._drag_mode = None
            self._active_gizmo_axis = None
            self.transform_changed.emit(True)
            self._dirty = True
            event.accept()
            return

        if self._drag_mode == "marquee":
            self._drag_mode = None
            if self._marquee_active:
                self._marquee_active = False
                nx0, ny0, aspect = self._screen_to_ndc(self._marquee_start)
                nx1, ny1, _ = self._screen_to_ndc(event.position())
                op = "replace"
                if mods & Qt.KeyboardModifier.ShiftModifier:
                    op = "add"
                elif mods & Qt.KeyboardModifier.ControlModifier:
                    op = "subtract"
                res = self._session.box_select(self._pane_id, nx0, ny0, nx1, ny1, aspect, op)
                res["box_select"] = True
                self._dirty = True
                self.pick_completed.emit(res)
            else:
                # Single LMB click -> C++ BLAS/TLAS ray pick (strict Vert/Edge pixel screen pick!)
                ndc_x, ndc_y, aspect = self._screen_to_ndc(event.position())
                additive = bool(mods & Qt.KeyboardModifier.ShiftModifier)
                res = self._session.pane_pick_at(
                    self._pane_id, ndc_x, ndc_y, aspect, additive, float(self.width()), float(self.height())
                )
                self._last_pick_ms = float(res.get("pick_ms", 0.0))
                self._dirty = True
                self.pick_completed.emit(res)
            self.update()
            event.accept()
            return

        self._drag_mode = None
        super().mouseReleaseEvent(event)

    def wheelEvent(self, event: QWheelEvent) -> None:
        delta = event.angleDelta().y()
        if delta != 0:
            self.activated.emit(self._pane_id)
            if self._session.is_interactive_tool_active() and (event.modifiers() & Qt.KeyboardModifier.ControlModifier):
                res = self._session.adjust_tool_wheel_param(1 if delta > 0 else -1)
                if res.get("ok"):
                    self.tool_params_updated.emit(res.get("params", {}))
                    self._dirty = True
                    event.accept()
                    return
            self._session.pane_camera_zoom(self._pane_id, float(delta) * 0.65 * self._zoom_sens)
            self._dirty = True
            event.accept()
            return
        super().wheelEvent(event)

    def dragEnterEvent(self, event) -> None:
        if event.mimeData().hasUrls():
            for url in event.mimeData().urls():
                if Path(url.toLocalFile()).suffix.lower() in SUPPORTED_DROP_EXTS:
                    event.acceptProposedAction()
                    return
        event.ignore()

    def dropEvent(self, event) -> None:
        paths = [
            url.toLocalFile()
            for url in event.mimeData().urls()
            if Path(url.toLocalFile()).suffix.lower() in SUPPORTED_DROP_EXTS
        ]
        if paths:
            self.files_dropped.emit(paths)
            event.acceptProposedAction()

    def paintEvent(self, _event) -> None:
        painter = QPainter(self)
        painter.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        painter.setRenderHint(QPainter.RenderHint.TextAntialiasing, True)

        if self._last_qimage is not None and not self._last_qimage.isNull():
            painter.drawImage(self.rect(), self._last_qimage)
        else:
            painter.fillRect(self.rect(), QColor(36, 39, 45))

        if self._session.is_interactive_tool_active():
            self._draw_tool_handle(painter)
        else:
            self._draw_transform_gizmo(painter)
        self._draw_marquee_rect(painter)
        self._draw_modo_maya_hud(painter)
        painter.end()

    # ------------------------------------------------------------------
    # Interactive 3D Tool Handle Overlay (Live Modeling Parameters)
    # ------------------------------------------------------------------
    def _draw_tool_handle(self, painter: QPainter) -> None:
        h = self._session.get_tool_handle_screen_data(self._pane_id, float(self.width()), float(self.height()))
        self._tool_handle_cache = h
        if h.get("visible"):
            ox, oy = h["origin_px"]
            hot = self._active_tool_handle or self._hovered_tool_handle
            col_hot = QColor(186, 234, 255)
            col_p = QColor(92, 184, 255)
            col_s = QColor(110, 212, 152)

            # Optional angle ring
            if h.get("has_angle_ring"):
                pts = h.get("ring_pts", [])
                if len(pts) >= 2:
                    painter.setPen(QPen(col_hot if hot == "primary" else QColor(88, 198, 248, 215), 2.1))
                    painter.drawPolyline(QPolygonF([QPointF(p[0], p[1]) for p in pts]))

            badge_font = QFont("JetBrains Mono", 8)
            badge_font.setBold(True)
            painter.setFont(badge_font)
            fm = painter.fontMetrics()

            def _draw_pill(x: float, y: float, text: str, border: QColor) -> None:
                pw = fm.horizontalAdvance(text) + 10
                ph = fm.height() + 4
                rx = max(6.0, min(x, self.width() - pw - 6.0))
                ry = max(32.0, min(y, self.height() - ph - 6.0))
                rect = QRectF(rx, ry, pw, ph)
                painter.setPen(QPen(border, 1.1))
                painter.setBrush(QColor(18, 20, 26, 222))
                painter.drawRoundedRect(rect, 3.0, 3.0)
                painter.setPen(QColor(224, 242, 255))
                painter.drawText(rect, Qt.AlignmentFlag.AlignCenter, text)

            # Secondary tangent handle (subtle green shaft + square knob)
            if h.get("has_secondary"):
                sx, sy = h["secondary_px"]
                is_hot = hot == "secondary"
                c = col_hot if is_hot else col_s
                painter.setPen(QPen(c, 3.4 if is_hot else 2.4, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
                painter.drawLine(QPointF(ox, oy), QPointF(sx, sy))
                hs = 6.5 if is_hot else 5.2
                painter.setPen(QPen(QColor(18, 20, 24), 1.3))
                painter.setBrush(c)
                painter.drawRect(QRectF(sx - hs, sy - hs, hs * 2.0, hs * 2.0))
                skey = h.get("secondary_key", "secondary")
                sval = float(h.get("secondary_val", 0.0))
                _draw_pill(sx + 10.0, sy - 10.0, f"{skey}: {sval:.2f}", c)

            # Primary normal handle (sky-blue shaft + arrowhead cone)
            if h.get("has_primary"):
                tx, ty = h["primary_px"]
                is_hot = hot in ("primary", "haul")
                c = col_hot if is_hot else col_p
                painter.setPen(QPen(c, 3.8 if is_hot else 2.8, Qt.PenStyle.SolidLine, Qt.PenCapStyle.RoundCap))
                painter.drawLine(QPointF(ox, oy), QPointF(tx, ty))
                vx, vy = tx - ox, ty - oy
                ln = math.hypot(vx, vy)
                if ln > 8.0:
                    ux, uy = vx / ln, vy / ln
                    px_v, py_v = -uy, ux
                    tip = QPointF(tx + ux * 6.0, ty + uy * 6.0)
                    b1 = QPointF(tx - ux * 11.0 + px_v * 5.8, ty - uy * 11.0 + py_v * 5.8)
                    b2 = QPointF(tx - ux * 11.0 - px_v * 5.8, ty - uy * 11.0 - py_v * 5.8)
                    painter.setPen(QPen(QColor(18, 20, 24), 1.0))
                    painter.setBrush(c)
                    painter.drawPolygon(QPolygonF([tip, b1, b2]))
                else:
                    painter.setBrush(c)
                    painter.drawEllipse(QPointF(tx, ty), 6.0, 6.0)
                pkey = h.get("primary_key", "primary")
                pval = float(h.get("primary_val", 0.0))
                _draw_pill(tx + 12.0, ty - 14.0, f"{pkey}: {pval:.2f}", c)

            # Origin diamond anchor
            r = 5.5
            painter.setPen(QPen(QColor(18, 20, 24), 1.4))
            painter.setBrush(QColor(224, 242, 255))
            painter.drawPolygon(QPolygonF([
                QPointF(ox, oy - r), QPointF(ox + r, oy), QPointF(ox, oy + r), QPointF(ox - r, oy)
            ]))

        # Top-center floating interactive tool banner
        readout = h.get("readout", "") if h.get("dragging") else ""
        banner_txt = (
            f"{self._active_tool_label}  |  {readout}  •  Enter: OK  •  Esc: Cancel"
            if readout
            else f"{self._active_tool_label}  |  Drag handle or viewport  •  Ctrl+Wheel: Steps  •  Enter: OK  •  Esc: Cancel"
        )
        bf = QFont("Segoe UI", 8.5)
        bf.setBold(True)
        painter.setFont(bf)
        bfm = painter.fontMetrics()
        bw = min(self.width() - 16, bfm.horizontalAdvance(banner_txt) + 22)
        bh = bfm.height() + 8
        bx = (self.width() - bw) * 0.5
        rect = QRectF(bx, 8.0, bw, bh)
        painter.setPen(QPen(QColor(92, 184, 255, 225), 1.2))
        painter.setBrush(QColor(18, 20, 26, 224))
        painter.drawRoundedRect(rect, 4.0, 4.0)
        painter.setPen(QColor(224, 242, 255))
        painter.drawText(rect, Qt.AlignmentFlag.AlignCenter, banner_txt)

    # ------------------------------------------------------------------
    # Crisp 3D-Projected Move / Rotate / Scale / Combined Gizmo Overlay
    # ------------------------------------------------------------------
    def _draw_transform_gizmo(self, painter: QPainter) -> None:
        g = self._session.get_gizmo_screen_data(self._pane_id, float(self.width()), float(self.height()))
        self._gizmo_cache = g
        if not g.get("visible"):
            return

        tool = g.get("tool", "none")
        hot = self._active_gizmo_axis or self._hovered_gizmo_axis

        col_x = QColor(236, 74, 68)
        col_y = QColor(92, 212, 92)
        col_z = QColor(72, 146, 245)
        col_hot = QColor(145, 222, 255)
        col_center = QColor(115, 224, 242)

        ox, oy = g["origin_px"]
        xx, xy = g["x_px"]
        yx, yy = g["y_px"]
        zx, zy = g["z_px"]
        sxx, sxy = g["sx_px"]
        syx, syy = g["sy_px"]
        szx, szy = g["sz_px"]

        # 1. Rotation Rings (Rotate or Combined)
        if tool in ("rotate", "combined"):
            for ax_name, rkey, base_col in [
                ("rotate_x", "rot_x_pts", col_x),
                ("rotate_y", "rot_y_pts", col_y),
                ("rotate_z", "rot_z_pts", col_z),
            ]:
                pts = g.get(rkey, [])
                if len(pts) < 2:
                    continue
                is_hot = hot == ax_name
                c = col_hot if is_hot else base_col
                pen = QPen(c, 2.8 if is_hot else 1.8)
                painter.setPen(pen)
                poly = QPolygonF([QPointF(p[0], p[1]) for p in pts])
                painter.drawPolyline(poly)

        # 2. Planar Move Squares (Move or Combined)
        if tool in ("move", "combined"):
            for ax_name, qkey, base_col in [
                ("move_xy", "xy_quad", col_z),
                ("move_yz", "yz_quad", col_x),
                ("move_xz", "xz_quad", col_y),
            ]:
                pts = g.get(qkey, [])
                if len(pts) < 4:
                    continue
                is_hot = hot == ax_name
                c = col_hot if is_hot else base_col
                fill = QColor(c.red(), c.green(), c.blue(), 120 if is_hot else 56)
                painter.setPen(QPen(c, 1.5 if is_hot else 1.0))
                painter.setBrush(fill)
                painter.drawPolygon(QPolygonF([QPointF(p[0], p[1]) for p in pts]))

        # 3. Move Arrow Shafts + Filled Arrowheads (Move or Combined)
        if tool in ("move", "combined"):
            for ax_name, tx, ty, base_col, lbl in [
                ("move_x", xx, xy, col_x, "X"),
                ("move_y", yx, yy, col_y, "Y"),
                ("move_z", zx, zy, col_z, "Z"),
            ]:
                is_hot = hot == ax_name
                c = col_hot if is_hot else base_col
                painter.setPen(QPen(c, 3.0 if is_hot else 2.2))
                painter.drawLine(QPointF(ox, oy), QPointF(tx, ty))

                # Filled arrowhead cone
                vx, vy = tx - ox, ty - oy
                ln = math.hypot(vx, vy)
                if ln > 10.0:
                    ux, uy = vx / ln, vy / ln
                    px_v, py_v = -uy, ux
                    tip = QPointF(tx + ux * 4.0, ty + uy * 4.0)
                    b1 = QPointF(tx - ux * 10.0 + px_v * 4.5, ty - uy * 10.0 + py_v * 4.5)
                    b2 = QPointF(tx - ux * 10.0 - px_v * 4.5, ty - uy * 10.0 - py_v * 4.5)
                    painter.setBrush(c)
                    painter.setPen(Qt.PenStyle.NoPen)
                    painter.drawPolygon(QPolygonF([tip, b1, b2]))
                    if tool == "move":
                        af = QFont("Segoe UI", 8)
                        af.setBold(True)
                        painter.setFont(af)
                        painter.setPen(c)
                        painter.drawText(QPointF(tx + ux * 8.0 - 3.0, ty + uy * 8.0 + 4.0), lbl)

        # 4. Scale Bars & Cube Tips (Scale or Combined)
        if tool in ("scale", "combined"):
            for ax_name, tx, ty, base_col in [
                ("scale_x", sxx, sxy, col_x),
                ("scale_y", syx, syy, col_y),
                ("scale_z", szx, szy, col_z),
            ]:
                is_hot = hot == ax_name
                c = col_hot if is_hot else base_col
                if tool == "scale":
                    painter.setPen(QPen(c, 3.0 if is_hot else 2.1))
                    painter.drawLine(QPointF(ox, oy), QPointF(tx, ty))
                half = 5.0 if is_hot else 4.0
                painter.setPen(QPen(QColor(20, 22, 26), 1.0))
                painter.setBrush(c)
                painter.drawRect(QRectF(tx - half, ty - half, half * 2.0, half * 2.0))

        # 5. Center Handle (Free Move / Uniform Scale / Screen Rotate)
        center_hot = hot in ("move_free", "scale_uniform", "rotate_screen")
        cc = col_hot if center_hot else (col_center if tool in ("scale", "combined") else QColor(235, 238, 245))
        painter.setPen(QPen(QColor(22, 24, 28), 1.4))
        painter.setBrush(cc)
        if tool in ("scale", "combined"):
            r = 5.5 if center_hot else 4.5
            painter.drawRect(QRectF(ox - r, oy - r, r * 2.0, r * 2.0))
        else:
            r = 6.0 if center_hot else 4.8
            painter.drawEllipse(QPointF(ox, oy), r, r)

        # 6. Live Numeric Drag Readout Badge
        readout = g.get("drag_readout", "")
        if g.get("dragging") and readout:
            rf = QFont("JetBrains Mono", 9)
            rf.setBold(True)
            painter.setFont(rf)
            fm = painter.fontMetrics()
            rw = fm.horizontalAdvance(readout) + 14
            rh = fm.height() + 8
            bx = max(8.0, min(ox + 16.0, self.width() - rw - 8.0))
            by = max(8.0, min(oy - rh - 16.0, self.height() - rh - 8.0))
            box = QRectF(bx, by, rw, rh)
            painter.setPen(QPen(QColor(92, 184, 255), 1.2))
            painter.setBrush(QColor(20, 22, 28, 225))
            painter.drawRoundedRect(box, 3.0, 3.0)
            painter.setPen(QColor(224, 242, 255))
            painter.drawText(box, Qt.AlignmentFlag.AlignCenter, readout)

    def _draw_marquee_rect(self, painter: QPainter) -> None:
        if not self._marquee_active:
            return
        rect = QRectF(self._marquee_start, self._marquee_cur).normalized()
        pen = QPen(QColor(102, 188, 255, 230), 1.3, Qt.PenStyle.DashLine)
        painter.setPen(pen)
        painter.setBrush(QColor(82, 168, 245, 42))
        painter.drawRect(rect)

    def _draw_modo_maya_hud(self, painter: QPainter) -> None:
        ox, oy = 26, self.height() - 26
        axis_font = QFont("Segoe UI", 7.5)
        axis_font.setBold(True)
        painter.setFont(axis_font)
        for dx, dy, col, lbl in [
            (18, 0, QColor(225, 76, 70), "X"),
            (0, -18, QColor(98, 200, 92), "Y"),
            (-10, 8, QColor(78, 148, 232), "Z"),
        ]:
            painter.setPen(QPen(col, 1.5))
            painter.drawLine(ox, oy, ox + dx, oy + dy)
            painter.drawText(ox + dx + (3 if dx >= 0 else -9), oy + dy + 3, lbl)

        if not self._compact_hud and self.width() >= 420:
            hint_font = QFont("Segoe UI", 8.5)
            painter.setFont(hint_font)
            painter.setPen(QColor(180, 188, 200, 215))
            painter.drawText(58, self.height() - 10, f"Tool: {self._active_tool_label}")

        s = self._last_stats
        if s and self.width() >= 260:
            if self._compact_hud or self.width() < 520:
                lines = [
                    f"GL: {s.get('triangles', 0):,} tris | {s.get('fps', 0.0):.0f} FPS",
                ]
            else:
                info = self._session.backend_info()
                api = f"{info.get('backend_name', 'Vulkan')} {info.get('api_version', '')}"
                sel = self._session.selection_counts()
                lines = [
                    f"GL: {s.get('triangles', 0):,} / {s.get('triangles_total', 0):,} tris  |  {s.get('draw_calls', 0)} draws  |  {s.get('visible_instances', 0)}/{s.get('total_instances', 0)} inst",
                    f"{api}  |  {s.get('fps', 0.0):.1f} FPS ({s.get('frame_time_ms', 0.0):.1f} ms)  |  Sel: {sel['vertices']}v {sel['edges']}e {sel['faces']}f ({sel.get('items', 0)}i)  |  Pick: {self._last_pick_ms:.2f} ms",
                ]
            hud_font = QFont("JetBrains Mono", 8.0)
            painter.setFont(hud_font)
            fm = painter.fontMetrics()
            lh = fm.height() + 1
            w = max(fm.horizontalAdvance(t) for t in lines) + 12
            h = lh * len(lines) + 6
            box = QRect(self.width() - w - 8, self.height() - h - 6, w, h)
            painter.setPen(QPen(QColor(72, 75, 84, 150), 1))
            painter.setBrush(QColor(22, 24, 29, 175))
            painter.drawRoundedRect(box, 3, 3)

            y = box.top() + 3 + fm.ascent()
            for idx, line in enumerate(lines):
                painter.setPen(QColor(225, 228, 234) if idx == 0 else QColor(168, 176, 190))
                painter.drawText(box.left() + 6, y, line)
                y += lh


class ViewportPane(QFrame):
    """Modo-style viewport container pairing a compact view/shading header bar with a 3D canvas."""

    activated = Signal(int)
    layout_requested = Signal(str)  # "single" | "dual" | "quad"
    settings_requested = Signal(int)  # pane_id
    shading_changed = Signal(int, str)
    view_changed = Signal(int, str)

    def __init__(
        self,
        session: Any,
        pane_id: int,
        initial_view: str = "perspective",
        initial_shading: str = "pbr",
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setObjectName("ViewportPane")
        self.setProperty("active", "true" if pane_id == 0 else "false")

        self._session = session
        self._pane_id = int(pane_id)

        lay = QVBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(0)

        bar = QFrame(self)
        bar.setObjectName("ViewportBar")
        bh = QHBoxLayout(bar)
        bh.setContentsMargins(3, 1, 3, 1)
        bh.setSpacing(2)

        self._view_combo = QComboBox(bar)
        self._view_combo.setMinimumWidth(86)
        self._view_combo.setToolTip("Viewport Camera View (Perspective / Orthographic)")
        for label, key in VIEW_OPTIONS:
            self._view_combo.addItem(label, key)
        self._view_combo.currentIndexChanged.connect(self._on_view_combo)
        bh.addWidget(self._view_combo)

        self._shading_combo = QComboBox(bar)
        self._shading_combo.setMinimumWidth(116)
        self._shading_combo.setToolTip("Viewport Shading Style")
        for label, key in SHADING_OPTIONS:
            self._shading_combo.addItem(label, key)
        self._shading_combo.currentIndexChanged.connect(self._on_shading_combo)
        bh.addWidget(self._shading_combo)

        self._btn_grid = QToolButton(bar)
        self._btn_grid.setObjectName("VpIconBtn")
        self._btn_grid.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonIconOnly)
        self._btn_grid.setIcon(get_icon("vp_grid", size=13, active_color="#d8eeff"))
        self._btn_grid.setIconSize(QSize(13, 13))
        self._btn_grid.setToolTip("Toggle Workplane Grid in this Viewport (G)")
        self._btn_grid.setCheckable(True)
        self._btn_grid.setChecked(True)
        self._btn_grid.toggled.connect(self._on_grid_toggled)
        bh.addWidget(self._btn_grid)

        self._btn_fit = QToolButton(bar)
        self._btn_fit.setObjectName("VpIconBtn")
        self._btn_fit.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonIconOnly)
        self._btn_fit.setIcon(get_icon("vp_fit", size=13))
        self._btn_fit.setIconSize(QSize(13, 13))
        self._btn_fit.setToolTip("Frame All in this Viewport (A)")
        self._btn_fit.clicked.connect(self.frame_all)
        bh.addWidget(self._btn_fit)

        bh.addStretch()

        # Viewport Split Icon Switcher (visible ONLY inside the active viewport header)
        self._split_box = QWidget(bar)
        sb_lay = QHBoxLayout(self._split_box)
        sb_lay.setContentsMargins(0, 0, 0, 0)
        sb_lay.setSpacing(2)
        self._split_group = QButtonGroup(self)
        self._split_group.setExclusive(True)
        self._split_btns: dict[str, QToolButton] = {}
        for lkey, icon_name, tip in [
            ("single", "vp_single", "Single Viewport (Ctrl+1)"),
            ("dual", "vp_dual", "Dual Split Viewport (Ctrl+2)"),
            ("quad", "vp_quad", "Quad Split Viewport (Ctrl+4)"),
        ]:
            sb = QToolButton(self._split_box)
            sb.setObjectName("VpSplitIconBtn")
            sb.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonIconOnly)
            sb.setIcon(get_icon(icon_name, size=12, active_color="#d8eeff"))
            sb.setIconSize(QSize(12, 12))
            sb.setToolTip(tip)
            sb.setCheckable(True)
            sb.setChecked(lkey == "single")
            sb.clicked.connect(lambda _=False, k=lkey: self.layout_requested.emit(k))
            self._split_group.addButton(sb)
            self._split_btns[lkey] = sb
            sb_lay.addWidget(sb)
        self._split_box.setVisible(pane_id == 0)
        bh.addWidget(self._split_box)

        # Per-Viewport Settings Gear Icon (replaces old Max button)
        self._btn_settings = QToolButton(bar)
        self._btn_settings.setObjectName("VpSettingsBtn")
        self._btn_settings.setToolButtonStyle(Qt.ToolButtonStyle.ToolButtonIconOnly)
        self._btn_settings.setIcon(get_icon("vp_settings", size=12))
        self._btn_settings.setIconSize(QSize(12, 12))
        self._btn_settings.setToolTip("Viewport Settings (Local Overrides)")
        self._btn_settings.clicked.connect(lambda: self.settings_requested.emit(self._pane_id))
        bh.addWidget(self._btn_settings)

        lay.addWidget(bar)

        self.canvas = ViewportWidget(session, pane_id=pane_id, parent=self)
        self.canvas.activated.connect(self.activated.emit)
        self.canvas.view_changed.connect(self._sync_view_combo_from_camera)
        lay.addWidget(self.canvas, 1)

        self.set_view(initial_view, emit=False)
        self.set_shading(initial_shading, emit=False)

    @property
    def pane_id(self) -> int:
        return self._pane_id

    def set_active(self, active: bool) -> None:
        self.setProperty("active", "true" if active else "false")
        self._split_box.setVisible(bool(active))
        self.style().unpolish(self)
        self.style().polish(self)

    def set_layout_mode(self, mode: str) -> None:
        btn = self._split_btns.get(mode)
        if btn is not None:
            btn.blockSignals(True)
            btn.setChecked(True)
            btn.blockSignals(False)

    def set_view(self, view_key: str, emit: bool = True) -> None:
        self._session.set_pane_view(self._pane_id, view_key)
        idx = self._view_combo.findData(view_key)
        if idx >= 0:
            self._view_combo.blockSignals(True)
            self._view_combo.setCurrentIndex(idx)
            self._view_combo.blockSignals(False)
        self.canvas.request_render()
        if emit:
            self.view_changed.emit(self._pane_id, view_key)

    def set_shading(self, mode_key: str, emit: bool = True) -> None:
        self._session.set_pane_shading(self._pane_id, mode_key)
        idx = self._shading_combo.findData(mode_key)
        if idx >= 0:
            self._shading_combo.blockSignals(True)
            self._shading_combo.setCurrentIndex(idx)
            self._shading_combo.blockSignals(False)
        self.canvas.request_render()
        if emit:
            self.shading_changed.emit(self._pane_id, mode_key)

    def set_grid_visible(self, visible: bool) -> None:
        self._session.set_pane_grid(self._pane_id, visible)
        self._btn_grid.blockSignals(True)
        self._btn_grid.setChecked(visible)
        self._btn_grid.blockSignals(False)
        self.canvas.request_render()

    def frame_all(self) -> None:
        self.activated.emit(self._pane_id)
        self._session.pane_frame_scene(self._pane_id)
        self.canvas.request_render()

    def frame_selected(self) -> None:
        self.activated.emit(self._pane_id)
        self._session.pane_frame_selected(self._pane_id)
        self.canvas.request_render()

    def _on_view_combo(self, idx: int) -> None:
        key = self._view_combo.itemData(idx)
        if key:
            self.activated.emit(self._pane_id)
            self.set_view(str(key), emit=True)

    def _on_shading_combo(self, idx: int) -> None:
        key = self._shading_combo.itemData(idx)
        if key:
            self.activated.emit(self._pane_id)
            self.set_shading(str(key), emit=True)

    def _on_grid_toggled(self, checked: bool) -> None:
        self.activated.emit(self._pane_id)
        self._session.set_pane_grid(self._pane_id, checked)
        self.canvas.request_render()

    def _sync_view_combo_from_camera(self, _pid: int, new_view: str) -> None:
        idx = self._view_combo.findData(new_view)
        if idx >= 0:
            self._view_combo.blockSignals(True)
            self._view_combo.setCurrentIndex(idx)
            self._view_combo.blockSignals(False)
