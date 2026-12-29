"""Qt 6.10.3 Multi-Viewport Vulkan / DirectX 12 Pane & Canvas with Modo/Maya Navigation."""

from __future__ import annotations

import time
from pathlib import Path
from typing import Any

from PySide6.QtCore import QPointF, QRect, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QFont, QImage, QMouseEvent, QPainter, QPen, QWheelEvent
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


class ViewportWidget(QWidget):
    """Interactive 3D viewport canvas backed by MatCAD's shared-VRAM C++20 Vulkan / DX12 engine."""

    stats_updated = Signal(dict)
    pick_completed = Signal(dict)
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
        self._drag_mode: str | None = None
        self._dirty = True
        self._last_qimage: QImage | None = None
        self._last_stats: dict[str, Any] = {}
        self._last_pick_ms: float = 0.0
        self._smoothed_fps: float = 60.0
        self._active_tool_label: str = "None (Select)"
        self._orbit_sens: float = 1.0
        self._zoom_sens: float = 1.0
        self._compact_hud: bool = False

        self._frame_timer = QTimer(self)
        self._frame_timer.setInterval(8)  # 120Hz capable when dirty; idle 0% CPU when clean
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

        # Copy out of the shared C++ readback buffer immediately so multi-viewport panes
        # retain their own independent framebuffer without Python py::bytes allocation.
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

    def mousePressEvent(self, event: QMouseEvent) -> None:
        self.setFocus()
        self.activated.emit(self._pane_id)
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
            aspect = w / h
            additive = bool(mods & Qt.KeyboardModifier.ShiftModifier)
            res = self._session.pane_pick_at(self._pane_id, ndc_x, ndc_y, aspect, additive)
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
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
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

        self._draw_modo_maya_hud(painter)
        painter.end()

    def _draw_modo_maya_hud(self, painter: QPainter) -> None:
        # Minimal Maya/Modo bottom-left XYZ orientation triad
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

        # Authentic Modo bottom-right minimal GL Telemetry readout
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
                    f"{api}  |  {s.get('fps', 0.0):.1f} FPS ({s.get('frame_time_ms', 0.0):.1f} ms)  |  Sel: {sel['vertices']}v {sel['edges']}e {sel['faces']}f  |  Pick: {self._last_pick_ms:.2f} ms",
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

        # Compact 21px Per-Viewport Modo Header Panel (View + Shading + Grid + Fit + Max)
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
