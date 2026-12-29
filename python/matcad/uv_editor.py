"""Dedicated 2D UV Editor Viewport Pane for MatCAD's UV Layout."""

from __future__ import annotations

from typing import Any

from PySide6.QtCore import QPointF, QRectF, Qt, Signal
from PySide6.QtGui import QColor, QFont, QMouseEvent, QPainter, QPen, QPolygonF, QWheelEvent
from PySide6.QtWidgets import QComboBox, QFrame, QHBoxLayout, QLabel, QToolButton, QVBoxLayout, QWidget


class UvCanvasWidget(QWidget):
    """Interactive 2D UV canvas displaying [0..1] tile, optional checker, UV edges & selected faces."""

    def __init__(self, session: Any, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._session = session
        self.setMinimumSize(180, 140)
        self.setMouseTracking(True)
        self.setFocusPolicy(Qt.FocusPolicy.StrongFocus)

        self._zoom: float = 0.78
        self._pan = QPointF(0.0, 0.0)
        self._show_checker: bool = True
        self._panning: bool = False
        self._last_pos = QPointF()
        self._uv_data: dict[str, Any] = {"item_name": "", "edges": [], "selected_polys": []}

    def set_checker_visible(self, visible: bool) -> None:
        self._show_checker = bool(visible)
        self.update()

    def fit_view(self) -> None:
        self._zoom = 0.78
        self._pan = QPointF(0.0, 0.0)
        self.update()

    def refresh_uvs(self) -> None:
        self._uv_data = self._session.get_active_mesh_uvs()
        self.update()

    def _uv_to_px(self, u: float, v: float) -> QPointF:
        w = max(float(self.width()), 1.0)
        h = max(float(self.height()), 1.0)
        unit = min(w, h) * self._zoom
        ox = (w - unit) * 0.5 + self._pan.x()
        oy = (h + unit) * 0.5 + self._pan.y()
        return QPointF(ox + u * unit, oy - v * unit)

    def mousePressEvent(self, event: QMouseEvent) -> None:
        if event.button() == Qt.MouseButton.MiddleButton or (
            event.button() == Qt.MouseButton.LeftButton and (event.modifiers() & Qt.KeyboardModifier.AltModifier)
        ):
            self._panning = True
            self._last_pos = event.position()
            self.setCursor(Qt.CursorShape.ClosedHandCursor)
            event.accept()
            return
        super().mousePressEvent(event)

    def mouseMoveEvent(self, event: QMouseEvent) -> None:
        if self._panning:
            d = event.position() - self._last_pos
            self._last_pos = event.position()
            self._pan += d
            self.update()
            event.accept()
            return
        super().mouseMoveEvent(event)

    def mouseReleaseEvent(self, event: QMouseEvent) -> None:
        if self._panning:
            self._panning = False
            self.setCursor(Qt.CursorShape.ArrowCursor)
            event.accept()
            return
        super().mouseReleaseEvent(event)

    def wheelEvent(self, event: QWheelEvent) -> None:
        dy = event.angleDelta().y()
        if dy != 0:
            factor = 1.12 if dy > 0 else (1.0 / 1.12)
            self._zoom = max(0.15, min(6.0, self._zoom * factor))
            self.update()
            event.accept()
            return
        super().wheelEvent(event)

    def paintEvent(self, _event) -> None:
        p = QPainter(self)
        p.setRenderHint(QPainter.RenderHint.Antialiasing, True)
        p.fillRect(self.rect(), QColor(27, 30, 36))

        # Subtle background UV grid (-1..2)
        p.setPen(QPen(QColor(46, 51, 60), 1.0))
        for i in range(-4, 9):
            t = i * 0.25
            p.drawLine(self._uv_to_px(t, -1.0), self._uv_to_px(t, 2.0))
            p.drawLine(self._uv_to_px(-1.0, t), self._uv_to_px(2.0, t))

        # Optional UV checker inside unit tile [0..1]
        if self._show_checker:
            cells = 8
            step = 1.0 / cells
            for ix in range(cells):
                for iy in range(cells):
                    p0 = self._uv_to_px(ix * step, (iy + 1) * step)
                    p1 = self._uv_to_px((ix + 1) * step, iy * step)
                    col = QColor(58, 63, 74) if ((ix + iy) % 2 == 0) else QColor(39, 43, 52)
                    p.fillRect(QRectF(p0, p1), col)
        else:
            p0 = self._uv_to_px(0.0, 1.0)
            p1 = self._uv_to_px(1.0, 0.0)
            p.fillRect(QRectF(p0, p1), QColor(34, 38, 46))

        # Unit tile border & U/V axes
        p00 = self._uv_to_px(0.0, 0.0)
        p10 = self._uv_to_px(1.0, 0.0)
        p11 = self._uv_to_px(1.0, 1.0)
        p01 = self._uv_to_px(0.0, 1.0)
        p.setPen(QPen(QColor(115, 125, 145), 1.2))
        p.drawLine(p01, p11)
        p.drawLine(p10, p11)
        p.setPen(QPen(QColor(225, 76, 70), 2.0))
        p.drawLine(p00, p10)
        p.setPen(QPen(QColor(92, 212, 92), 2.0))
        p.drawLine(p00, p01)

        # Selected UV polygons fill
        sel_polys = self._uv_data.get("selected_polys", [])
        if sel_polys:
            p.setPen(Qt.PenStyle.NoPen)
            p.setBrush(QColor(92, 184, 255, 105))
            for poly_uvs in sel_polys:
                if len(poly_uvs) >= 3:
                    poly = QPolygonF([self._uv_to_px(float(uv[0]), float(uv[1])) for uv in poly_uvs])
                    p.drawPolygon(poly)

        # UV wireframe edges
        edges = self._uv_data.get("edges", [])
        if edges:
            p.setPen(QPen(QColor(92, 196, 250, 225), 1.25))
            for seg in edges:
                a, b = seg[0], seg[1]
                p.drawLine(self._uv_to_px(float(a[0]), float(a[1])), self._uv_to_px(float(b[0]), float(b[1])))

        # Top-left HUD label
        f = QFont("JetBrains Mono", 8)
        p.setFont(f)
        p.setPen(QColor(196, 204, 218))
        name = self._uv_data.get("item_name") or "(no active item)"
        p.drawText(8, 16, f"UV [0..1]  •  {name}  •  {len(edges)} edges")
        p.end()


class UvViewportPane(QFrame):
    """Modo-style 2D UV Editor pane with projection selector, checker toggle, and Fit button."""

    uv_projected = Signal(str)

    def __init__(self, session: Any, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self.setObjectName("ViewportPane")
        self.setProperty("active", "false")
        self._session = session

        lay = QVBoxLayout(self)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(0)

        bar = QFrame(self)
        bar.setObjectName("ViewportBar")
        bh = QHBoxLayout(bar)
        bh.setContentsMargins(5, 1, 5, 1)
        bh.setSpacing(4)

        lbl = QLabel("UV View", bar)
        lbl.setStyleSheet("font-weight: 700; color: #7ec4f8; padding-right: 4px;")
        bh.addWidget(lbl)

        self._proj_combo = QComboBox(bar)
        self._proj_combo.setMinimumWidth(126)
        self._proj_combo.setToolTip("UV Projection Method")
        for title, mode in [
            ("Box Projection", "box"),
            ("Planar Y (Top)", "planar_y"),
            ("Planar Z (Front)", "planar_z"),
            ("Spherical", "spherical"),
        ]:
            self._proj_combo.addItem(title, mode)
        bh.addWidget(self._proj_combo)

        btn_proj = QToolButton(bar)
        btn_proj.setText("Project")
        btn_proj.setToolTip("Project UVs onto the active mesh using selected mode")
        btn_proj.clicked.connect(self._on_project)
        bh.addWidget(btn_proj)

        self._btn_checker = QToolButton(bar)
        self._btn_checker.setText("Checker")
        self._btn_checker.setToolTip("Toggle UV Checker Grid")
        self._btn_checker.setCheckable(True)
        self._btn_checker.setChecked(True)
        self._btn_checker.toggled.connect(lambda on: self.canvas.set_checker_visible(on))
        bh.addWidget(self._btn_checker)

        btn_fit = QToolButton(bar)
        btn_fit.setText("Fit")
        btn_fit.setToolTip("Reset UV View Zoom & Pan")
        btn_fit.clicked.connect(lambda: self.canvas.fit_view())
        bh.addWidget(btn_fit)

        bh.addStretch()
        lay.addWidget(bar)

        self.canvas = UvCanvasWidget(session, self)
        lay.addWidget(self.canvas, 1)

    def refresh_uvs(self) -> None:
        self.canvas.refresh_uvs()

    def _on_project(self) -> None:
        mode = str(self._proj_combo.currentData() or "box")
        res = self._session.project_active_mesh_uvs(mode)
        self.canvas.refresh_uvs()
        self.uv_projected.emit(str(res.get("message", f"Projected UVs ({mode})")))
