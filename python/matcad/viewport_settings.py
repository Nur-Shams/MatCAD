"""Per-Viewport Local Display & Override Settings Dialog (overrides global Preferences)."""

from __future__ import annotations

from typing import Any, Callable

from PySide6.QtCore import Qt
from PySide6.QtGui import QColor
from PySide6.QtWidgets import (
    QCheckBox,
    QColorDialog,
    QComboBox,
    QDialog,
    QDoubleSpinBox,
    QFormLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QRadioButton,
    QSlider,
    QVBoxLayout,
    QWidget,
)

from .preferences import AppSettings, ColorSwatchButton, hex_to_rgb01, rgb01_to_hex
from .theme import VIEWPORT_BG_THEMES

_hex_to_rgb01 = hex_to_rgb01
_rgb01_to_hex = rgb01_to_hex
_ColorSwatchButton = ColorSwatchButton


class ViewportSettingsDialog(QDialog):
    """Per-viewport settings dialog allowing local overrides over global MatCAD Preferences."""

    def __init__(
        self,
        pane_id: int,
        pane_settings: dict[str, Any],
        global_settings: AppSettings,
        on_apply: Callable[[dict[str, Any]], None],
        on_reset: Callable[[], None],
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setWindowTitle(f"Viewport {pane_id + 1} Settings — Local Overrides")
        self.resize(460, 520)
        self._on_apply = on_apply
        self._on_reset = on_reset
        self._global = global_settings

        root = QVBoxLayout(self)
        root.setContentsMargins(10, 10, 10, 10)
        root.setSpacing(8)

        hint = QLabel(
            f"<b>Viewport {pane_id + 1}</b> local settings. Enable any group below to override global "
            f"Preferences (<i>Help → Preferences</i>) exclusively for this viewport."
        )
        hint.setWordWrap(True)
        hint.setObjectName("HintLabel")
        root.addWidget(hint)

        # --- Group 1: Display (Vertex Size, Edge Thickness, AA, Colors) ---
        self._g_disp = QGroupBox("Display, Edges && Component Colors (Override Global)")
        self._g_disp.setCheckable(True)
        self._g_disp.setChecked(bool(pane_settings.get("use_local_display", False)))
        f_disp = QFormLayout(self._g_disp)
        f_disp.setSpacing(6)

        self._spin_vert = QDoubleSpinBox()
        self._spin_vert.setRange(2.0, 18.0)
        self._spin_vert.setSingleStep(0.5)
        self._spin_vert.setSuffix(" px")
        self._spin_vert.setValue(float(pane_settings.get("vertex_point_size", global_settings.vertex_point_size)))
        f_disp.addRow("Vertex Point Size:", self._spin_vert)

        self._spin_edge = QDoubleSpinBox()
        self._spin_edge.setRange(0.5, 6.0)
        self._spin_edge.setSingleStep(0.2)
        self._spin_edge.setSuffix(" px")
        self._spin_edge.setValue(float(pane_settings.get("edge_thickness", global_settings.edge_thickness)))
        f_disp.addRow("Edge Thickness:", self._spin_edge)

        self._chk_aa = QCheckBox("Enable Edge Anti-Aliasing (FXAA)")
        self._chk_aa.setChecked(bool(pane_settings.get("edge_antialiasing", global_settings.edge_antialiasing)))
        f_disp.addRow("", self._chk_aa)

        self._chk_shade_ovr = QCheckBox("Override PBR / Shaded Albedo with Shading Color")
        self._chk_shade_ovr.setChecked(
            bool(pane_settings.get("override_shading_color", global_settings.override_shading_color))
        )
        f_disp.addRow("", self._chk_shade_ovr)

        self._col_shade = _ColorSwatchButton(
            _rgb01_to_hex(pane_settings.get("shading_color", _hex_to_rgb01(global_settings.shading_color))),
            "Viewport Shading Color",
        )
        f_disp.addRow("Shading Color:", self._col_shade)

        self._col_wire = _ColorSwatchButton(
            _rgb01_to_hex(pane_settings.get("wire_color", _hex_to_rgb01(global_settings.wire_color))),
            "Viewport Edge / Wire Color",
        )
        f_disp.addRow("Edge / Wire Color:", self._col_wire)

        self._col_vert = _ColorSwatchButton(
            _rgb01_to_hex(pane_settings.get("vertex_color", _hex_to_rgb01(global_settings.vertex_color))),
            "Viewport Vertex Color",
        )
        f_disp.addRow("Vertex Color:", self._col_vert)

        self._col_sel = _ColorSwatchButton(
            _rgb01_to_hex(pane_settings.get("selection_color", _hex_to_rgb01(global_settings.selection_color))),
            "Viewport Selection Highlight Color",
        )
        f_disp.addRow("Selection Color:", self._col_sel)
        root.addWidget(self._g_disp)

        # --- Group 2: Background Backdrop & Exposure ---
        self._g_bg = QGroupBox("Backdrop && Exposure (Override Global)")
        self._g_bg.setCheckable(True)
        self._g_bg.setChecked(
            bool(pane_settings.get("use_local_bg", False) or pane_settings.get("use_local_exposure", False))
        )
        f_bg = QFormLayout(self._g_bg)
        f_bg.setSpacing(6)

        self._bg_combo = QComboBox()
        for key, (label, _rgb) in VIEWPORT_BG_THEMES.items():
            self._bg_combo.addItem(label, key)
        cur_bg = _rgb01_to_hex(pane_settings.get("bg_color", [0.032, 0.036, 0.044]))
        best_idx = self._bg_combo.findData(global_settings.viewport_bg_theme)
        self._bg_combo.setCurrentIndex(max(0, best_idx))
        self._custom_bg_btn = _ColorSwatchButton(cur_bg, "Viewport Background Color")
        self._bg_combo.currentIndexChanged.connect(self._on_bg_preset_changed)
        f_bg.addRow("Backdrop Theme:", self._bg_combo)
        f_bg.addRow("Custom Backdrop:", self._custom_bg_btn)

        self._spin_exp = QDoubleSpinBox()
        self._spin_exp.setRange(0.25, 3.0)
        self._spin_exp.setSingleStep(0.05)
        self._spin_exp.setValue(float(pane_settings.get("exposure", global_settings.exposure)))
        f_bg.addRow("HDR Exposure:", self._spin_exp)
        root.addWidget(self._g_bg)

        # --- Group 3: Grid Override ---
        self._g_grid = QGroupBox("Workplane Grid (Override Global)")
        self._g_grid.setCheckable(True)
        self._g_grid.setChecked(bool(pane_settings.get("use_local_grid", False)))
        f_grid = QFormLayout(self._g_grid)
        f_grid.setSpacing(5)

        self._chk_grid_vis = QCheckBox("Show Grid in this Viewport")
        self._chk_grid_vis.setChecked(bool(pane_settings.get("show_grid", global_settings.show_grid)))
        f_grid.addRow("", self._chk_grid_vis)

        g_row = QHBoxLayout()
        self._rad_finite = QRadioButton("Finite")
        self._rad_inf = QRadioButton("Infinite")
        is_inf = bool(pane_settings.get("grid_infinite", global_settings.grid_infinite))
        self._rad_inf.setChecked(is_inf)
        self._rad_finite.setChecked(not is_inf)
        g_row.addWidget(self._rad_finite)
        g_row.addWidget(self._rad_inf)
        g_row.addStretch()
        f_grid.addRow("Grid Plane:", g_row)

        self._spin_extent = QDoubleSpinBox()
        self._spin_extent.setRange(1.0, 250.0)
        self._spin_extent.setSuffix(" m")
        self._spin_extent.setValue(float(pane_settings.get("grid_extent", global_settings.grid_extent)))
        f_grid.addRow("Finite Extent:", self._spin_extent)

        self._slider_grid_op = QSlider(Qt.Orientation.Horizontal)
        self._slider_grid_op.setRange(10, 100)
        self._slider_grid_op.setValue(int(round(float(pane_settings.get("grid_opacity", global_settings.grid_opacity)) * 100)))
        f_grid.addRow("Grid Opacity:", self._slider_grid_op)

        self._chk_grid_axes = QCheckBox("Show World X / Z Axes")
        self._chk_grid_axes.setChecked(bool(pane_settings.get("grid_show_axes", global_settings.grid_show_axes)))
        f_grid.addRow("", self._chk_grid_axes)
        root.addWidget(self._g_grid)

        root.addStretch()

        btns = QHBoxLayout()
        btn_reset = QPushButton("Reset to Global")
        btn_reset.clicked.connect(self._handle_reset)
        btn_apply = QPushButton("Apply")
        btn_apply.clicked.connect(self._apply)
        btn_ok = QPushButton("OK")
        btn_ok.setDefault(True)
        btn_ok.clicked.connect(self._accept)
        btn_cancel = QPushButton("Cancel")
        btn_cancel.clicked.connect(self.reject)
        btns.addWidget(btn_reset)
        btns.addStretch()
        btns.addWidget(btn_apply)
        btns.addWidget(btn_ok)
        btns.addWidget(btn_cancel)
        root.addLayout(btns)

    def _on_bg_preset_changed(self) -> None:
        key = self._bg_combo.currentData() or "modo_slate"
        _, rgb = VIEWPORT_BG_THEMES.get(key, VIEWPORT_BG_THEMES["modo_slate"])
        self._custom_bg_btn.set_color_hex(_rgb01_to_hex(rgb))

    def collect_overrides(self) -> dict[str, Any]:
        return {
            "use_local_display": self._g_disp.isChecked(),
            "vertex_point_size": float(self._spin_vert.value()),
            "edge_thickness": float(self._spin_edge.value()),
            "edge_antialiasing": self._chk_aa.isChecked(),
            "override_shading_color": self._chk_shade_ovr.isChecked(),
            "shading_color": _hex_to_rgb01(self._col_shade.color_hex()),
            "wire_color": _hex_to_rgb01(self._col_wire.color_hex()),
            "vertex_color": _hex_to_rgb01(self._col_vert.color_hex()),
            "selection_color": _hex_to_rgb01(self._col_sel.color_hex()),
            "use_local_bg": self._g_bg.isChecked(),
            "bg_color": _hex_to_rgb01(self._custom_bg_btn.color_hex()),
            "use_local_exposure": self._g_bg.isChecked(),
            "exposure": float(self._spin_exp.value()),
            "use_local_grid": self._g_grid.isChecked(),
            "show_grid": self._chk_grid_vis.isChecked(),
            "grid_infinite": self._rad_inf.isChecked(),
            "grid_extent": float(self._spin_extent.value()),
            "grid_opacity": self._slider_grid_op.value() / 100.0,
            "grid_show_axes": self._chk_grid_axes.isChecked(),
        }

    def _handle_reset(self) -> None:
        self._on_reset()
        self._g_disp.setChecked(False)
        self._g_bg.setChecked(False)
        self._g_grid.setChecked(False)

    def _apply(self) -> None:
        self._on_apply(self.collect_overrides())

    def _accept(self) -> None:
        self._apply()
        self.accept()
