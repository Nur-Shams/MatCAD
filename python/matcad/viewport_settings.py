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
    QScrollArea,
    QSlider,
    QVBoxLayout,
    QWidget,
)

from .preferences import AppSettings, ColorSwatchButton, hex_to_rgb01, rgb01_to_hex
from .theme import VIEWPORT_BG_THEMES

_hex_to_rgb01 = hex_to_rgb01
_rgb01_to_hex = rgb01_to_hex
_ColorSwatchButton = ColorSwatchButton

LIGHTING_PRESETS: dict[str, tuple[str, dict[str, float]]] = {
    "studio_balanced": ("Balanced Studio", {"key_intensity": 1.85, "ambient_strength": 0.45, "specular_strength": 0.35, "ao_strength": 0.20, "light_azimuth_deg": 42.0, "light_elevation_deg": 52.0}),
    "soft_matte": ("Soft Matte (Low Spec)", {"key_intensity": 1.35, "ambient_strength": 0.52, "specular_strength": 0.12, "ao_strength": 0.12, "light_azimuth_deg": 35.0, "light_elevation_deg": 58.0}),
    "crisp_key": ("Crisp Key & Relief", {"key_intensity": 2.40, "ambient_strength": 0.30, "specular_strength": 0.55, "ao_strength": 0.32, "light_azimuth_deg": 52.0, "light_elevation_deg": 46.0}),
    "flat_modeling": ("Flat Modeling", {"key_intensity": 0.90, "ambient_strength": 0.72, "specular_strength": 0.05, "ao_strength": 0.08, "light_azimuth_deg": 20.0, "light_elevation_deg": 65.0}),
}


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
        self.resize(470, 620)
        self._on_apply = on_apply
        self._on_reset = on_reset
        self._global = global_settings

        outer = QVBoxLayout(self)
        outer.setContentsMargins(10, 10, 10, 10)
        outer.setSpacing(8)

        hint = QLabel(
            f"<b>Viewport {pane_id + 1}</b> local settings. Enable any group below to override global "
            f"Preferences (<i>Help → Preferences</i>) exclusively for this viewport."
        )
        hint.setWordWrap(True)
        hint.setObjectName("HintLabel")
        outer.addWidget(hint)

        scroll = QScrollArea(self)
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QScrollArea.Shape.NoFrame)
        body = QWidget(scroll)
        root = QVBoxLayout(body)
        root.setContentsMargins(0, 0, 6, 0)
        root.setSpacing(8)

        # --- Group 1: Display (Vertex Size, Edge Thickness, AA, Selection Box, Colors) ---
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

        self._chk_sel_box = QCheckBox("Show Item Selection Box (3D Corner Brackets)")
        self._chk_sel_box.setChecked(bool(pane_settings.get("show_selection_box", global_settings.show_selection_box)))
        f_disp.addRow("", self._chk_sel_box)

        self._col_sel_box = _ColorSwatchButton(
            _rgb01_to_hex(pane_settings.get("selection_box_color", _hex_to_rgb01(global_settings.selection_box_color))),
            "Selection Box Color",
        )
        f_disp.addRow("Selection Box Color:", self._col_sel_box)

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

        # --- Group 2: Viewport Lighting & Shading Balance ---
        self._g_light = QGroupBox("Viewport Lighting && Shading Balance (Override Global)")
        self._g_light.setCheckable(True)
        self._g_light.setChecked(bool(pane_settings.get("use_local_lighting", False)))
        f_light = QFormLayout(self._g_light)
        f_light.setSpacing(6)

        self._light_preset_combo = QComboBox()
        for key, (lbl, _vals) in LIGHTING_PRESETS.items():
            self._light_preset_combo.addItem(lbl, key)
        self._light_preset_combo.currentIndexChanged.connect(self._apply_light_preset)
        f_light.addRow("Lighting Preset:", self._light_preset_combo)

        def _make_spin(lo: float, hi: float, step: float, val: float, suffix: str = "") -> QDoubleSpinBox:
            sp = QDoubleSpinBox()
            sp.setRange(lo, hi)
            sp.setSingleStep(step)
            sp.setDecimals(2)
            if suffix:
                sp.setSuffix(suffix)
            sp.setValue(val)
            return sp

        self._spin_key_int = _make_spin(0.0, 6.0, 0.10, float(pane_settings.get("key_intensity", global_settings.light_key_intensity)))
        f_light.addRow("Key Light Intensity:", self._spin_key_int)

        self._spin_ambient = _make_spin(0.0, 2.0, 0.05, float(pane_settings.get("ambient_strength", global_settings.light_ambient_strength)))
        f_light.addRow("Ambient / Fill:", self._spin_ambient)

        self._spin_spec = _make_spin(0.0, 2.0, 0.05, float(pane_settings.get("specular_strength", global_settings.light_specular_strength)))
        f_light.addRow("Specular / Shine:", self._spin_spec)

        self._spin_ao = _make_spin(0.0, 2.0, 0.05, float(pane_settings.get("ao_strength", global_settings.light_ao_strength)))
        f_light.addRow("AO / Cavity Darken:", self._spin_ao)

        self._spin_az = _make_spin(-180.0, 180.0, 5.0, float(pane_settings.get("light_azimuth_deg", global_settings.light_azimuth_deg)), "°")
        f_light.addRow("Light Azimuth:", self._spin_az)

        self._spin_el = _make_spin(5.0, 89.0, 2.0, float(pane_settings.get("light_elevation_deg", global_settings.light_elevation_deg)), "°")
        f_light.addRow("Light Elevation:", self._spin_el)
        root.addWidget(self._g_light)

        # --- Group 3: Background Backdrop & Exposure ---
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

        # --- Group 4: Grid Override ---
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
        scroll.setWidget(body)
        outer.addWidget(scroll, 1)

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
        outer.addLayout(btns)

    def _on_bg_preset_changed(self) -> None:
        key = self._bg_combo.currentData() or "modo_slate"
        _, rgb = VIEWPORT_BG_THEMES.get(key, VIEWPORT_BG_THEMES["modo_slate"])
        self._custom_bg_btn.set_color_hex(_rgb01_to_hex(rgb))

    def _apply_light_preset(self) -> None:
        key = self._light_preset_combo.currentData() or "studio_balanced"
        _, vals = LIGHTING_PRESETS.get(key, LIGHTING_PRESETS["studio_balanced"])
        self._spin_key_int.setValue(vals["key_intensity"])
        self._spin_ambient.setValue(vals["ambient_strength"])
        self._spin_spec.setValue(vals["specular_strength"])
        self._spin_ao.setValue(vals["ao_strength"])
        self._spin_az.setValue(vals["light_azimuth_deg"])
        self._spin_el.setValue(vals["light_elevation_deg"])

    def collect_overrides(self) -> dict[str, Any]:
        return {
            "use_local_display": self._g_disp.isChecked(),
            "vertex_point_size": float(self._spin_vert.value()),
            "edge_thickness": float(self._spin_edge.value()),
            "edge_antialiasing": self._chk_aa.isChecked(),
            "show_selection_box": self._chk_sel_box.isChecked(),
            "selection_box_color": _hex_to_rgb01(self._col_sel_box.color_hex()),
            "override_shading_color": self._chk_shade_ovr.isChecked(),
            "shading_color": _hex_to_rgb01(self._col_shade.color_hex()),
            "wire_color": _hex_to_rgb01(self._col_wire.color_hex()),
            "vertex_color": _hex_to_rgb01(self._col_vert.color_hex()),
            "selection_color": _hex_to_rgb01(self._col_sel.color_hex()),
            "use_local_lighting": self._g_light.isChecked(),
            "key_intensity": float(self._spin_key_int.value()),
            "ambient_strength": float(self._spin_ambient.value()),
            "specular_strength": float(self._spin_spec.value()),
            "ao_strength": float(self._spin_ao.value()),
            "light_azimuth_deg": float(self._spin_az.value()),
            "light_elevation_deg": float(self._spin_el.value()),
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
        self._g_light.setChecked(False)
        self._g_bg.setChecked(False)
        self._g_grid.setChecked(False)

    def _apply(self) -> None:
        self._on_apply(self.collect_overrides())

    def _accept(self) -> None:
        self._apply()
        self.accept()
