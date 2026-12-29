"""Qt 6.10.3 Multi-Viewport Vulkan / DirectX 12 Pane & Canvas with Interactive 3D Transform Gizmos & Marquee Box Select."""

from __future__ import annotations

import math
import time
from pathlib import Path
from typing import Any

from PySide6.QtCore import QPointF, QRect, QRectF, Qt, QTimer, Signal
from PySide6.QtGui import (
    QColor,
    QFont,
    QImage,
    QKeyEvent,
    QMouseEvent,
    QPainter,
    QPen,
    QPolygonF,
    QWheelEvent,
)
from PySide6.QtWidgets import QComboBox, QFrame, QHBoxLayout, QToolButton, QVBoxLayout, QWidget


SUPPORTED_DROP_EXTS = {".obj", ".stl", ".gltf", ".glb"}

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
        self._drag_mode: str | None = None  # "orbit" | "pan" | "zoom" | "gizmo" | "marquee"
        self._hovered_gizmo_axis: str | None = None
        self._active_gizmo_axis: str | None = None
        self._gizmo_cache: dict[str, Any] = {}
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

    def request_render(self) -> None:
        self._dirty = True

    def render_now(self) -> dict[str, Any]:
        """Renders this viewport pane via zero-copy C++ memoryview and blits into QImage."""
        dpr = max(float(self.devicePixelRatioF()), 1.0)
        w = max(int(self.width() * dpr), 64)
        h = max(int(self.height() * dpr), 64)

        t0 = time.perf_counter()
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

    def keyPressEvent(self, event: QKeyEvent) -> None:
        if event.key() == Qt.Key.Key_Escape and self._drag_mode == "gizmo":
            self._session.end_gizmo_drag(False)
            self._drag_mode = None
            self._active_gizmo_axis = None
            self.transform_changed.emit(True)
            self._dirty = True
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

        # Hover gizmo feedback (lightweight overlay repaint only — zero GPU cost!)
        if self._drag_mode is None:
            hov = self._hit_test_gizmo(pos)
            if hov != self._hovered_gizmo_axis:
                self._hovered_gizmo_axis = hov
                self.setCursor(Qt.CursorShape.OpenHandCursor if hov else Qt.CursorShape.ArrowCursor)
                self.update()

        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        mods = event.modifiers()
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
                # Single LMB click -> C++ BLAS/TLAS ray pick (Shift+LMB additive)
                ndc_x, ndc_y, aspect = self._screen_to_ndc(event.position())
                additive = bool(mods & Qt.KeyboardModifier.ShiftModifier)
                res = self._session.pane_pick_at(self._pane_id, ndc_x, ndc_y, aspect, additive)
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

        self._draw_transform_gizmo(painter)
        self._draw_marquee_rect(painter)
        self._draw_modo_maya_hud(painter)
        painter.end()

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
        col_hot = QColor(255, 214, 72)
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
            painter.setPen(QPen(QColor(245, 148, 56), 1.2))
            painter.setBrush(QColor(20, 22, 28, 225))
            painter.drawRoundedRect(box, 3.0, 3.0)
            painter.setPen(QColor(255, 232, 180))
            painter.drawText(box, Qt.AlignmentFlag.AlignCenter, readout)

    def _draw_marquee_rect(self, painter: QPainter) -> None:
        if not self._marquee_active:
            return
        rect = QRectF(self._marquee_start, self._marquee_cur).normalized()
        pen = QPen(QColor(245, 148, 56, 230), 1.3, Qt.PenStyle.DashLine)
        painter.setPen(pen)
        painter.setBrush(QColor(240, 130, 30, 38))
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
    maximize_requested = Signal(int)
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
        bh.setContentsMargins(4, 1, 4, 1)
        bh.setSpacing(3)

        self._view_combo = QComboBox(bar)
        self._view_combo.setMinimumWidth(84)
        self._view_combo.setToolTip("Viewport Camera View (Perspective / Orthographic)")
        for label, key in VIEW_OPTIONS:
            self._view_combo.addItem(label, key)
        self._view_combo.currentIndexChanged.connect(self._on_view_combo)
        bh.addWidget(self._view_combo)

        self._shading_combo = QComboBox(bar)
        self._shading_combo.setMinimumWidth(114)
        self._shading_combo.setToolTip("Viewport Shading Style")
        for label, key in SHADING_OPTIONS:
            self._shading_combo.addItem(label, key)
        self._shading_combo.currentIndexChanged.connect(self._on_shading_combo)
        bh.addWidget(self._shading_combo)

        self._btn_grid = QToolButton(bar)
        self._btn_grid.setText("Grid")
        self._btn_grid.setToolTip("Toggle Workplane Grid in this Viewport")
        self._btn_grid.setCheckable(True)
        self._btn_grid.setChecked(True)
        self._btn_grid.toggled.connect(self._on_grid_toggled)
        bh.addWidget(self._btn_grid)

        btn_fit = QToolButton(bar)
        btn_fit.setText("Fit")
        btn_fit.setToolTip("Frame All in this Viewport (A)")
        btn_fit.clicked.connect(self.frame_all)
        bh.addWidget(btn_fit)

        bh.addStretch()

        self._btn_max = QToolButton(bar)
        self._btn_max.setText("Max")
        self._btn_max.setToolTip("Maximize / Restore this Viewport Pane")
        self._btn_max.clicked.connect(lambda: self.maximize_requested.emit(self._pane_id))
        bh.addWidget(self._btn_max)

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
        self.style().unpolish(self)
        self.style().polish(self)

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
