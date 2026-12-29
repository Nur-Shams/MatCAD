"""Qt 6.10.3 Vulkan / DirectX 12 3D Viewport Widget with Maya/Modo navigation and HUD overlay."""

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
        self._last_render_ts = time.perf_counter()

        # Coalesced repaint timer (~60Hz max) so resizing/orbiting stays silky smooth.
        self._frame_timer = QTimer(self)
        self._frame_timer.setInterval(16)
        self._frame_timer.timeout.connect(self._tick)
        self._frame_timer.start()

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

        # Maya / Modo Alt+Mouse viewport navigation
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

        # LMB click -> C++ BLAS/TLAS ray pick (Shift+LMB additive multi-select)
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
            painter.fillRect(self.rect(), QColor(24, 26, 31))

        self._draw_viewport_hud(painter)
        painter.end()

    def _draw_viewport_hud(self, painter: QPainter) -> None:
        info = self._session.backend_info()
        backend_label = f"{info.get('backend_name', 'Vulkan').upper()} {info.get('api_version', '')}"
        shading = self._session.get_shading_mode().replace("_", " + ").upper()

        # Top-left Maya/VS Code Viewport Pill
        pill_text = f"  {backend_label}  |  persp  |  {shading}  "
        font_pill = QFont("Inter", 9)
        font_pill.setBold(True)
        painter.setFont(font_pill)
        fm = painter.fontMetrics()
        pw = fm.horizontalAdvance(pill_text) + 12
        ph = 24
        pill_rect = QRect(12, 10, pw, ph)
        painter.setPen(QPen(QColor(80, 84, 92, 180), 1))
        painter.setBrush(QColor(24, 24, 28, 200))
        painter.drawRoundedRect(pill_rect, 4, 4)

        painter.setPen(QColor(245, 138, 46))
        painter.drawText(pill_rect, Qt.AlignmentFlag.AlignCenter, pill_text)

        # Bottom-left Maya Heads-Up Display (Telemetry)
        s = self._last_stats
        if s:
            hud_lines = [
                f"FPS: {s.get('fps', 0.0):.1f}  ({s.get('frame_time_ms', 0.0):.1f} ms | CPU {s.get('cpu_prep_ms', 0.0):.2f} ms)",
                f"Tris: {s.get('triangles', 0):,} / {s.get('triangles_total', 0):,}   Draws: {s.get('draw_calls', 0)}",
                f"Instances: {s.get('visible_instances', 0)}/{s.get('total_instances', 0)} visible   Culled: {s.get('culled_instances', 0)}",
                f"GPU Sync: {s.get('dirty_chunks_uploaded', 0)} dirty chunks ({s.get('dirty_bytes_uploaded', 0):,} B)   Pick: {self._last_pick_ms:.2f} ms",
                "Nav: Alt+LMB Orbit | Alt+MMB Pan | Alt+RMB/Wheel Zoom | LMB Pick | Ctrl+Shift+P Commands",
            ]
            font_hud = QFont("JetBrains Mono", 9)
            painter.setFont(font_hud)
            hfm = painter.fontMetrics()
            line_h = hfm.height() + 2
            max_w = max(hfm.horizontalAdvance(line) for line in hud_lines) + 18
            box_h = line_h * len(hud_lines) + 12
            box = QRect(12, self.height() - box_h - 12, max_w, box_h)
            painter.setPen(QPen(QColor(68, 72, 80, 170), 1))
            painter.setBrush(QColor(20, 21, 24, 195))
            painter.drawRoundedRect(box, 4, 4)

            y = box.top() + 6 + hfm.ascent()
            for idx, line in enumerate(hud_lines):
                painter.setPen(QColor(150, 160, 174) if idx == len(hud_lines) - 1 else QColor(220, 224, 232))
                painter.drawText(box.left() + 9, y, line)
                y += line_h
