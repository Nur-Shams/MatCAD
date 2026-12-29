"""Dedicated Workspace Layout Panels for Animate (Timeline), Render, and Paint modes."""

from __future__ import annotations

from typing import Any

from PySide6.QtCore import QPointF, Qt, QTimer, Signal
from PySide6.QtGui import QColor, QFont, QMouseEvent, QPainter, QPen, QPolygonF
from PySide6.QtWidgets import (
    QCheckBox,
    QComboBox,
    QDoubleSpinBox,
    QFileDialog,
    QFrame,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QSpinBox,
    QToolButton,
    QVBoxLayout,
    QWidget,
)

from .preferences import ColorSwatchButton, hex_to_rgb01


class _TimelineRuler(QWidget):
    """Interactive frame scrubber displaying tick marks, keyframe diamonds, and playhead."""

    frame_scrubbed = Signal(int)

    def __init__(self, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setFixedHeight(28)
        self.setMouseTracking(True)
        self._start = 1
        self._end = 120
        self._frame = 1
        self._keys: set[int] = set()
        self._dragging = False

    def set_state(self, start: int, end: int, frame: int, keys: set[int]) -> None:
        self._start = start
        self._end = max(start + 1, end)
        self._frame = max(self._start, min(self._end, frame))
        self._keys = set(keys)
        self.update()

    def _x_for_frame(self, f: int) -> float:
        pad = 12.0
        span = max(float(self._end - self._start), 1.0)
        usable = max(float(self.width()) - pad * 2.0, 1.0)
        return pad + ((f - self._start) / span) * usable

    def _frame_for_x(self, x: float) -> int:
        pad = 12.0
        usable = max(float(self.width()) - pad * 2.0, 1.0)
        t = max(0.0, min(1.0, (x - pad) / usable))
        return int(round(self._start + t * (self._end - self._start)))

    def mousePressEvent(self, event: QMouseEvent) -> None:
        if event.button() == Qt.MouseButton.LeftButton:
            self._dragging = True
            self.frame_scrubbed.emit(self._frame_for_x(event.position().x()))
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:
        if self._dragging:
            self.frame_scrubbed.emit(self._frame_for_x(event.position().x()))
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        if self._dragging:
            self._dragging = False
            event.accept()
            return
        super().mouseReleaseEvent(event)

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        p.fillRect(self.rect(), QColor(28, 30, 35))
        p.setPen(QPen(QColor(58, 62, 72), 1.0))
        p.drawLine(0, 0, self.width(), 0)

        tf = QFont("JetBrains Mono", 7)
        p.setFont(tf)
        step = 10 if (self._end - self._start) >= 40 else 5
        for f in range(self._start, self._end + 1):
            x = self._x_for_frame(f)
            major = (f % step == 0) or f == self._start or f == self._end
            h = 10 if major else 5
            p.setPen(QPen(QColor(115, 122, 138) if major else QColor(62, 66, 76), 1.0))
            p.drawLine(QPointF(x, self.height() - h), QPointF(x, self.height() - 1))
            if major and abs(x - self._x_for_frame(self._frame)) > 16.0:
                p.setPen(QColor(155, 164, 178))
                p.drawText(QPointF(x - 6, 11), str(f))

        # Keyframe diamonds
        p.setPen(QPen(QColor(18, 22, 28), 0.9))
        p.setBrush(QColor(102, 198, 255))
        for kf in self._keys:
            if self._start <= kf <= self._end:
                x = self._x_for_frame(kf)
                y = self.height() - 9.0
                p.drawPolygon(QPolygonF([
                    QPointF(x, y - 5.0),
                    QPointF(x + 4.5, y),
                    QPointF(x, y + 5.0),
                    QPointF(x - 4.5, y),
                ]))

        # Active Playhead
        px = self._x_for_frame(self._frame)
        p.setPen(QPen(QColor(92, 210, 250), 2.0))
        p.drawLine(QPointF(px, 0), QPointF(px, self.height()))
        lbl = str(self._frame)
        lw = max(18.0, len(lbl) * 6.5 + 8.0)
        bx = max(2.0, min(px - lw * 0.5, float(self.width()) - lw - 2.0))
        p.setBrush(QColor(42, 130, 172))
        p.setPen(QPen(QColor(115, 224, 255), 1.0))
        p.drawRoundedRect(bx, 1, lw, 12, 2, 2)
        p.setPen(QColor(255, 255, 255))
        p.drawText(int(bx), 1, int(lw), 12, int(Qt.AlignmentFlag.AlignCenter), lbl)
        p.end()


class AnimateTimelineBar(QFrame):
    """Compact Modo/Maya animation playback & transform keyframe bar for Animate layout."""

    frame_changed = Signal(int)

    def __init__(self, session: Any, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("PanelHeaderBar")
        self.setFixedHeight(66)
        self._session = session
        # item_id -> frame -> (pos[3], rot_deg[3], scale[3])
        self._keyframes: dict[int, dict[int, tuple[list[float], list[float], list[float]]]] = {}
        self._playing = False

        self._timer = QTimer(self)
        self._timer.timeout.connect(self._advance_frame)

        root = QVBoxLayout(self)
        root.setContentsMargins(5, 3, 5, 3)
        root.setSpacing(3)

        ctrl = QHBoxLayout()
        ctrl.setSpacing(4)

        lbl = QLabel("TIMELINE", self)
        lbl.setStyleSheet("color: #7ec4f8; font-weight: 700; font-size: 10px; padding-right: 4px;")
        ctrl.addWidget(lbl)

        btn_first = QToolButton(self)
        btn_first.setText("|<<")
        btn_first.setToolTip("First Frame")
        btn_first.clicked.connect(lambda: self.set_frame(self._start_spin.value()))
        ctrl.addWidget(btn_first)

        self._btn_play = QToolButton(self)
        self._btn_play.setText("Play")
        self._btn_play.setCheckable(True)
        self._btn_play.setMinimumWidth(46)
        self._btn_play.toggled.connect(self._toggle_play)
        ctrl.addWidget(self._btn_play)

        btn_last = QToolButton(self)
        btn_last.setText(">>|")
        btn_last.setToolTip("Last Frame")
        btn_last.clicked.connect(lambda: self.set_frame(self._end_spin.value()))
        ctrl.addWidget(btn_last)

        ctrl.addWidget(QLabel("Frame:"))
        self._frame_spin = QSpinBox(self)
        self._frame_spin.setRange(1, 120)
        self._frame_spin.setValue(1)
        self._frame_spin.valueChanged.connect(self._on_frame_spin)
        ctrl.addWidget(self._frame_spin)

        ctrl.addWidget(QLabel("Range:"))
        self._start_spin = QSpinBox(self)
        self._start_spin.setRange(1, 999)
        self._start_spin.setValue(1)
        self._start_spin.valueChanged.connect(self._sync_range)
        ctrl.addWidget(self._start_spin)

        self._end_spin = QSpinBox(self)
        self._end_spin.setRange(2, 1000)
        self._end_spin.setValue(120)
        self._end_spin.valueChanged.connect(self._sync_range)
        ctrl.addWidget(self._end_spin)

        ctrl.addWidget(QLabel("FPS:"))
        self._fps_combo = QComboBox(self)
        self._fps_combo.setMinimumWidth(56)
        for fps in (24, 30, 60):
            self._fps_combo.addItem(f"{fps}", fps)
        self._fps_combo.currentIndexChanged.connect(self._update_fps)
        ctrl.addWidget(self._fps_combo)

        btn_key = QPushButton("Set Key (S)", self)
        btn_key.setObjectName("DropToolBtn")
        btn_key.clicked.connect(self.set_keyframe_for_selected)
        ctrl.addWidget(btn_key)

        btn_clr = QPushButton("Clear Keys", self)
        btn_clr.clicked.connect(self.clear_keys_for_selected)
        ctrl.addWidget(btn_clr)

        self._key_lbl = QLabel("Keys: 0", self)
        self._key_lbl.setObjectName("HintLabel")
        ctrl.addWidget(self._key_lbl)
        ctrl.addStretch()
        root.addLayout(ctrl)

        self._ruler = _TimelineRuler(self)
        self._ruler.frame_scrubbed.connect(self.set_frame)
        root.addWidget(self._ruler)
        self._refresh_ruler()

    def current_frame(self) -> int:
        return int(self._frame_spin.value())

    def set_frame(self, frame: int) -> None:
        clamped = max(self._start_spin.value(), min(self._end_spin.value(), int(frame)))
        self._frame_spin.blockSignals(True)
        self._frame_spin.setValue(clamped)
        self._frame_spin.blockSignals(False)
        self._apply_interpolated_transforms(clamped)
        self._refresh_ruler()
        self.frame_changed.emit(clamped)

    def set_keyframe_for_selected(self) -> None:
        sel_id = self._session.selected_item_id()
        if sel_id is None:
            return
        active = next((it for it in self._session.list_items() if it["id"] == sel_id), None)
        if active is None:
            return
        f = self.current_frame()
        pos = [float(v) for v in active["position"]]
        rot = [float(v) for v in active.get("rotation_deg", [0.0, 0.0, 0.0])]
        scl = [float(v) for v in active["scale"]]
        self._keyframes.setdefault(int(sel_id), {})[f] = (pos, rot, scl)
        self._refresh_ruler()

    def clear_keys_for_selected(self) -> None:
        sel_id = self._session.selected_item_id()
        if sel_id is not None:
            self._keyframes.pop(int(sel_id), None)
            self._refresh_ruler()

    def keyframe_count(self, item_id: int | None = None) -> int:
        if item_id is None:
            item_id = self._session.selected_item_id()
        if item_id is None:
            return 0
        return len(self._keyframes.get(int(item_id), {}))

    def _toggle_play(self, playing: bool) -> None:
        self._playing = bool(playing)
        self._btn_play.setText("Pause" if self._playing else "Play")
        if self._playing:
            fps = int(self._fps_combo.currentData() or 24)
            self._timer.start(max(16, int(1000 / fps)))
        else:
            self._timer.stop()

    def _update_fps(self) -> None:
        if self._playing:
            fps = int(self._fps_combo.currentData() or 24)
            self._timer.start(max(16, int(1000 / fps)))

    def _advance_frame(self) -> None:
        nxt = self.current_frame() + 1
        if nxt > self._end_spin.value():
            nxt = self._start_spin.value()
        self.set_frame(nxt)

    def _on_frame_spin(self, val: int) -> None:
        self._apply_interpolated_transforms(val)
        self._refresh_ruler()
        self.frame_changed.emit(val)

    def _sync_range(self) -> None:
        s = self._start_spin.value()
        e = max(s + 1, self._end_spin.value())
        if e != self._end_spin.value():
            self._end_spin.blockSignals(True)
            self._end_spin.setValue(e)
            self._end_spin.blockSignals(False)
        self._frame_spin.setRange(s, e)
        self._refresh_ruler()

    def _apply_interpolated_transforms(self, frame: int) -> None:
        for item_id, track in self._keyframes.items():
            if not track:
                continue
            frames = sorted(track.keys())
            if frame <= frames[0]:
                pos, rot, scl = track[frames[0]]
            elif frame >= frames[-1]:
                pos, rot, scl = track[frames[-1]]
            else:
                lo = frames[0]
                hi = frames[-1]
                for i in range(len(frames) - 1):
                    if frames[i] <= frame <= frames[i + 1]:
                        lo, hi = frames[i], frames[i + 1]
                        break
                t = (frame - lo) / max(float(hi - lo), 1.0)
                p0, r0, s0 = track[lo]
                p1, r1, s1 = track[hi]
                pos = [p0[i] + (p1[i] - p0[i]) * t for i in range(3)]
                rot = [r0[i] + (r1[i] - r0[i]) * t for i in range(3)]
                scl = [s0[i] + (s1[i] - s0[i]) * t for i in range(3)]
            self._session.set_item_position(item_id, pos[0], pos[1], pos[2])
            self._session.set_item_rotation(item_id, rot[0], rot[1], rot[2])
            self._session.set_item_scale(item_id, scl[0], scl[1], scl[2])

    def _refresh_ruler(self) -> None:
        sel_id = self._session.selected_item_id()
        keys = set(self._keyframes.get(int(sel_id), {}).keys()) if sel_id is not None else set()
        self._key_lbl.setText(f"Keys: {len(keys)}")
        self._ruler.set_state(self._start_spin.value(), self._end_spin.value(), self.current_frame(), keys)


class RenderViewportBar(QFrame):
    """Compact top toolbar for the dedicated Render workspace layout."""

    render_requested = Signal()
    exposure_changed = Signal(float)
    aa_changed = Signal(bool)

    def __init__(self, session: Any, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("ViewportBar")
        self.setFixedHeight(28)
        self._session = session
        self._get_image_cb = None

        lay = QHBoxLayout(self)
        lay.setContentsMargins(6, 2, 6, 2)
        lay.setSpacing(6)

        lbl = QLabel("RENDER", self)
        lbl.setStyleSheet("color: #7ec4f8; font-weight: 700; font-size: 10px;")
        lay.addWidget(lbl)

        lay.addWidget(QLabel("Res:"))
        self._res_combo = QComboBox(self)
        self._res_combo.setMinimumWidth(116)
        self._res_combo.addItem("Viewport", (0, 0))
        self._res_combo.addItem("1280×720 (HD)", (1280, 720))
        self._res_combo.addItem("1920×1080 (FHD)", (1920, 1080))
        lay.addWidget(self._res_combo)

        lay.addWidget(QLabel("Exposure:"))
        self._exp_spin = QDoubleSpinBox(self)
        self._exp_spin.setRange(0.25, 3.0)
        self._exp_spin.setSingleStep(0.05)
        self._exp_spin.setValue(1.0)
        self._exp_spin.valueChanged.connect(lambda v: self.exposure_changed.emit(float(v)))
        lay.addWidget(self._exp_spin)

        self._chk_aa = QCheckBox("Edge AA (FXAA)", self)
        self._chk_aa.setChecked(True)
        self._chk_aa.toggled.connect(lambda on: self.aa_changed.emit(bool(on)))
        lay.addWidget(self._chk_aa)

        btn_render = QPushButton("Render Frame", self)
        btn_render.setObjectName("DropToolBtn")
        btn_render.clicked.connect(self._on_render)
        lay.addWidget(btn_render)

        btn_save = QPushButton("Save PNG...", self)
        btn_save.clicked.connect(self._on_save_png)
        lay.addWidget(btn_save)

        self._status = QLabel("Ready", self)
        self._status.setObjectName("HintLabel")
        lay.addWidget(self._status)
        lay.addStretch()

    def set_image_provider(self, cb) -> None:
        self._get_image_cb = cb

    def sync_settings(self, exposure: float, aa_enabled: bool) -> None:
        self._exp_spin.blockSignals(True)
        self._exp_spin.setValue(exposure)
        self._exp_spin.blockSignals(False)
        self._chk_aa.blockSignals(True)
        self._chk_aa.setChecked(aa_enabled)
        self._chk_aa.blockSignals(False)

    def _on_render(self) -> None:
        res = self._res_combo.currentData() or (0, 0)
        if res[0] > 0 and res[1] > 0:
            self._session.render_pane(0, int(res[0]), int(res[1]))
            self._status.setText(f"Rendered {res[0]}×{res[1]}")
        else:
            self._status.setText("Rendered active viewport")
        self.render_requested.emit()

    def _on_save_png(self) -> None:
        if self._get_image_cb is None:
            return
        img = self._get_image_cb()
        if img is None or img.isNull():
            self._status.setText("No frame rendered yet")
            return
        path, _ = QFileDialog.getSaveFileName(self, "Save Rendered PNG", "matcad_render.png", "PNG Image (*.png)")
        if path and img.save(path, "PNG"):
            self._status.setText(f"Saved {path}")


class PaintViewportBar(QFrame):
    """Compact top toolbar for the dedicated Paint workspace layout."""

    material_changed = Signal(str)

    def __init__(self, session: Any, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("ViewportBar")
        self.setFixedHeight(28)
        self._session = session

        lay = QHBoxLayout(self)
        lay.setContentsMargins(6, 2, 6, 2)
        lay.setSpacing(6)

        lbl = QLabel("PAINT", self)
        lbl.setStyleSheet("color: #7ec4f8; font-weight: 700; font-size: 10px;")
        lay.addWidget(lbl)

        self._brush_combo = QComboBox(self)
        self._brush_combo.setMinimumWidth(122)
        for title, mode in [
            ("Albedo Paint", "albedo"),
            ("Smooth Albedo", "smooth"),
            ("Metallic Paint", "metallic"),
            ("Roughness Paint", "roughness"),
        ]:
            self._brush_combo.addItem(title, mode)
        lay.addWidget(self._brush_combo)

        lay.addWidget(QLabel("Size:"))
        self._size_spin = QDoubleSpinBox(self)
        self._size_spin.setRange(0.05, 5.0)
        self._size_spin.setSingleStep(0.1)
        self._size_spin.setValue(0.6)
        lay.addWidget(self._size_spin)

        lay.addWidget(QLabel("Strength:"))
        self._strength_spin = QDoubleSpinBox(self)
        self._strength_spin.setRange(0.05, 1.0)
        self._strength_spin.setSingleStep(0.05)
        self._strength_spin.setValue(0.75)
        lay.addWidget(self._strength_spin)

        lay.addWidget(QLabel("Color:"))
        self._color_btn = ColorSwatchButton("#5c9ed6", "Paint Color", self)
        self._color_btn.setFixedWidth(74)
        lay.addWidget(self._color_btn)

        btn_apply = QPushButton("Apply to Selected", self)
        btn_apply.setObjectName("DropToolBtn")
        btn_apply.clicked.connect(self._apply_to_selected)
        lay.addWidget(btn_apply)
        lay.addStretch()

    def _apply_to_selected(self) -> None:
        sel_id = self._session.selected_item_id()
        if sel_id is None:
            return
        active = next((it for it in self._session.list_items() if it["id"] == sel_id), None)
        if active is None:
            return
        mode = str(self._brush_combo.currentData() or "albedo")
        strength = float(self._strength_spin.value())
        cur_rgb = active.get("base_color", [0.62, 0.65, 0.70, 1.0])
        r, g, b = float(cur_rgb[0]), float(cur_rgb[1]), float(cur_rgb[2])
        met = float(active.get("metallic", 0.05))
        rgh = float(active.get("roughness", 0.42))
        target = hex_to_rgb01(self._color_btn.color_hex())
        if mode == "albedo":
            r = r + (target[0] - r) * strength
            g = g + (target[1] - g) * strength
            b = b + (target[2] - b) * strength
        elif mode == "smooth":
            avg = (r + g + b) / 3.0
            r = r + (avg - r) * strength * 0.6
            g = g + (avg - g) * strength * 0.6
            b = b + (avg - b) * strength * 0.6
        elif mode == "metallic":
            met = max(0.0, min(1.0, strength))
        elif mode == "roughness":
            rgh = max(0.04, min(1.0, strength))
        self._session.set_item_material(int(sel_id), r, g, b, met, rgh)
        self.material_changed.emit(f"Applied paint brush '{mode}' to {active['name']}")
