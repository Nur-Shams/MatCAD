"""Qt 6.10.3 Vulkan / DirectX 12 3D Viewport Widget with Modo/Maya navigation and minimal GL HUD."""

from __future__ import annotations

import time
from pathlib import Path
from typing import Any

from PySide6.QtCore import QPointF, QRect, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QFont, QImage, QMouseEvent, QPainter, QPen, QWheelEvent
from PySide6.QtWidgets import QWidget


SUPPORTED_DROP_EXTS = {".obj", ".stl", ".gltf", ".glb"}


class ViewportWidget(QWidget):
    """Interactive 3D viewport backed by MatCAD's C++20 Vulkan 1.3 / DirectX 12 renderer."""

    stats_updated = Signal(dict)
    pick_completed = Signal(dict)
    files_dropped = Signal(list)
    log_message = Signal(str)

    def __init__(self, session: Any, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._session = session
        self.setMinimumSize(320, 200)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)
        self.setMouseTracking(True)
        self.setAcceptDrops(True)

        self._last_pos = QPointF()
        self._drag_mode: str | None = None  # "orbit" | "pan" | "zoom"
        self._dirty = True
        self._last_frame_bytes: bytes = b""
        self._last_qimage: QImage | None = None
        self._last_stats: dict[str, Any] = {}
        self._last_pick_ms: float = 0.0
        self._smoothed_fps: float = 60.0
        self._active_tool_label: str = "None (Select)"

        self._frame_timer = QTimer(self)
        self._frame_timer.setInterval(16)
        self._frame_timer.timeout.connect(self._tick)
        self._frame_timer.start()

    def set_active_tool_label(self, label: str) -> None:
        self._active_tool_label = label
        self.update()

    def request_render(self) -> None:
        self._dirty = True

    def render_now(self) -> dict[str, Any]:
        """Forces an immediate Vulkan / DirectX 12 frame render and updates the framebuffer."""
        dpr = max(float(self.devicePixelRatioF()), 1.0)
        w = max(int(self.width() * dpr), 64)
        h = max(int(self.height() * dpr), 64)
        self._session.resize(w, h)

        t0 = time.perf_counter()
        rgba_bytes, rw, rh, stats = self._session.render_frame()
        dt = max(time.perf_counter() - t0, 1e-4)
        inst_fps = min(1.0 / dt, 999.0)
        self._smoothed_fps = self._smoothed_fps * 0.85 + inst_fps * 0.15
        stats["fps"] = self._smoothed_fps

        self._last_frame_bytes = rgba_bytes
        self._last_qimage = QImage(
            self._last_frame_bytes, rw, rh, rw * 4, QImage.Format.Format_RGBA8888
        )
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

    def mousePressEvent(self, event: QMouseEvent) -> None:
        self.setFocus()
        self._last_pos = event.position()
        mods = event.modifiers()
        btn = event.button()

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

        # LMB click -> C++ BLAS/TLAS ray pick (Shift+LMB additive)
        if btn == Qt.MouseButton.LeftButton:
            w = max(float(self.width()), 1.0)
            h = max(float(self.height()), 1.0)
            ndc_x = (event.position().x() / w) * 2.0 - 1.0
            ndc_y = 1.0 - (event.position().y() / h) * 2.0
            additive = bool(mods & Qt.KeyboardModifier.ShiftModifier)
            res = self._session.pick_at(ndc_x, ndc_y, additive)
            self._last_pick_ms = float(res.get("pick_ms", 0.0))
            self._dirty = True
            self.pick_completed.emit(res)
            event.accept()
            return

        super().mousePressEvent(event)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:
        pos = event.position()
        dx = pos.x() - self._last_pos.x()
        dy = pos.y() - self._last_pos.y()
        self._last_pos = pos

        if self._drag_mode == "orbit":
            self._session.camera_orbit(dx * 0.0075, dy * 0.0075)
            self._dirty = True
            event.accept()
            return
        if self._drag_mode == "pan":
            self._session.camera_pan(dx, dy)
            self._dirty = True
            event.accept()
            return
        if self._drag_mode == "zoom":
            self._session.camera_zoom((dx - dy) * 2.2)
            self._dirty = True
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        self._drag_mode = None
        super().mouseReleaseEvent(event)

    def wheelEvent(self, event: QWheelEvent) -> None:
        delta = event.angleDelta().y()
        if delta != 0:
            self._session.camera_zoom(float(delta) * 0.65)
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

        self._draw_modo_maya_hud(painter)
        painter.end()

    def _draw_modo_maya_hud(self, painter: QPainter) -> None:
        # Minimal Maya/Modo bottom-left XYZ orientation triad
        ox, oy = 32, self.height() - 32
        axis_font = QFont("Segoe UI", 8)
        axis_font.setBold(True)
        painter.setFont(axis_font)
        for dx, dy, col, lbl in [
            (20, 0, QColor(225, 76, 70), "X"),
            (0, -20, QColor(98, 200, 92), "Y"),
            (-12, 10, QColor(78, 148, 232), "Z"),
        ]:
            painter.setPen(QPen(col, 1.6))
            painter.drawLine(ox, oy, ox + dx, oy + dy)
            painter.drawText(ox + dx + (3 if dx >= 0 else -10), oy + dy + 3, lbl)

        # Bottom-left minimal active tool label next to XYZ triad (never overlaps GL HUD)
        hint_font = QFont("Segoe UI", 8.5)
        painter.setFont(hint_font)
        painter.setPen(QColor(180, 188, 200, 215))
        painter.drawText(66, self.height() - 12, f"Tool: {self._active_tool_label}")

        # Authentic Modo bottom-right minimal GL Telemetry readout
        s = self._last_stats
        if s:
            info = self._session.backend_info()
            api = f"{info.get('backend_name', 'Vulkan')} {info.get('api_version', '')}"
            sel = self._session.selection_counts()
            lines = [
                f"GL: {s.get('triangles', 0):,} / {s.get('triangles_total', 0):,} tris  |  {s.get('draw_calls', 0)} draws  |  {s.get('visible_instances', 0)}/{s.get('total_instances', 0)} inst",
                f"{api}  |  {s.get('fps', 0.0):.1f} FPS ({s.get('frame_time_ms', 0.0):.1f} ms)  |  Sel: {sel['vertices']}v {sel['edges']}e {sel['faces']}f  |  Pick: {self._last_pick_ms:.2f} ms",
            ]
            hud_font = QFont("JetBrains Mono", 8.5)
            painter.setFont(hud_font)
            fm = painter.fontMetrics()
            lh = fm.height() + 1
            w = max(fm.horizontalAdvance(t) for t in lines) + 14
            h = lh * len(lines) + 8
            box = QRect(self.width() - w - 10, self.height() - h - 8, w, h)
            painter.setPen(QPen(QColor(72, 75, 84, 150), 1))
            painter.setBrush(QColor(24, 25, 29, 175))
            painter.drawRoundedRect(box, 3, 3)

            y = box.top() + 4 + fm.ascent()
            for idx, line in enumerate(lines):
                painter.setPen(QColor(225, 228, 234) if idx == 0 else QColor(168, 176, 190))
                painter.drawText(box.left() + 7, y, line)
                y += lh
