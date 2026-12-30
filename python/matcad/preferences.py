"""Foundry Modo Preferences Dialog clone + QSettings persistence for MatCAD."""

from __future__ import annotations

from dataclasses import asdict, dataclass
from typing import Any, Callable

from PySide6.QtCore import QSettings, Qt, qVersion
from PySide6.QtGui import QColor
from PySide6.QtWidgets import (
    QCheckBox,
    QColorDialog,
    QComboBox,
    QDialog,
    QDoubleSpinBox,
    QFormLayout,
    QFrame,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QPushButton,
    QRadioButton,
    QSlider,
    QSplitter,
    QStackedWidget,
    QTreeWidget,
    QTreeWidgetItem,
    QVBoxLayout,
    QWidget,
)

from . import _matcad_core
from .theme import UI_THEMES, VIEWPORT_BG_THEMES


def hex_to_rgb01(hex_color: str) -> list[float]:
    c = QColor(hex_color)
    if not c.isValid():
        c = QColor("#8a827a")
    return [c.redF(), c.greenF(), c.blueF()]


def rgb01_to_hex(rgb: list[float] | tuple[float, float, float]) -> str:
    if len(rgb) < 3:
        return "#8a827a"
    return QColor.fromRgbF(
        max(0.0, min(1.0, float(rgb[0]))),
        max(0.0, min(1.0, float(rgb[1]))),
        max(0.0, min(1.0, float(rgb[2]))),
    ).name()


class ColorSwatchButton(QPushButton):
    def __init__(self, initial_hex: str, title: str, parent: QWidget | None = None) -> None:
        super().__init__(parent)
        self._hex = initial_hex
        self._title = title
        self.setFixedHeight(20)
        self._update_style()
        self.clicked.connect(self._pick)

    def color_hex(self) -> str:
        return self._hex

    def set_color_hex(self, value: str) -> None:
        self._hex = value
        self._update_style()

    def _update_style(self) -> None:
        c = QColor(self._hex)
        if not c.isValid():
            c = QColor("#8a827a")
            self._hex = c.name()
        lum = 0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue()
        fg = "#14161a" if lum > 140 else "#f2f4f8"
        self.setText(self._hex.upper())
        self.setStyleSheet(
            f"background-color: {self._hex}; color: {fg}; font-weight: 700; "
            f"border: 1px solid #555a66; border-radius: 2px; padding: 1px 8px;"
        )

    def _pick(self) -> None:
        chosen = QColorDialog.getColor(QColor(self._hex), self, self._title)
        if chosen.isValid():
            self._hex = chosen.name()
            self._update_style()


@dataclass
class AppSettings:
    """Persistent application settings managed by Modo Preferences Dialog."""

    # Graphics & GPU
    gpu_backend: str = "auto"  # "auto" | "vulkan" | "dx12"
    depth_prepass: bool = True
    frustum_culling: bool = True
    hdr_tonemap: bool = True
    edge_antialiasing: bool = True
    exposure: float = 1.0

    # Viewport Display & Component Colors (Global defaults, overridable per viewport)
    vertex_point_size: float = 6.0
    edge_thickness: float = 1.6
    override_shading_color: bool = False
    shading_color: str = "#8a827a"
    wire_color: str = "#1a1f29"
    vertex_color: str = "#5c6878"
    selection_color: str = "#5cb8ff"
    show_selection_box: bool = True
    selection_box_color: str = "#5cb8ff"

    # Global Viewport Lighting Balance (overridable per viewport)
    light_key_intensity: float = 1.85
    light_ambient_strength: float = 0.45
    light_specular_strength: float = 0.35
    light_ao_strength: float = 0.20
    light_azimuth_deg: float = 42.0
    light_elevation_deg: float = 52.0

    # Grid & Workplane
    show_grid: bool = True
    grid_infinite: bool = False  # False = Finite bounded plane (default), True = Infinite
    grid_extent: float = 10.0  # Half-size in meters (10m => 20m x 20m plane)
    grid_minor_spacing: float = 0.25
    grid_major_spacing: float = 1.0
    grid_macro_spacing: float = 10.0
    grid_fade_distance: float = 140.0
    grid_opacity: float = 0.90
    grid_show_axes: bool = True

    # UI & Viewport Themes
    ui_theme: str = "modo_charcoal"
    viewport_bg_theme: str = "modo_slate"

    # Performance & Input
    native_swapchain: bool = True  # Direct Win32 HWND VkSurfaceKHR / IDXGISwapChain3 when available
    high_refresh: bool = True  # 8ms (120Hz capable) vs 16ms (60Hz)
    orbit_sensitivity: float = 1.0
    zoom_sensitivity: float = 1.0
    keymap_profile: str = "modo_maya"  # "modo_maya" | "maya" | "modo"

    @classmethod
    def load(cls) -> "AppSettings":
        qs = QSettings("MatCAD", "MatCADStudio")
        defaults = cls()

        def _bool(key: str, default: bool) -> bool:
            v = qs.value(key, default)
            if isinstance(v, bool):
                return v
            return str(v).strip().lower() in ("1", "true", "yes", "on")

        def _float(key: str, default: float) -> float:
            try:
                return float(qs.value(key, default))
            except (TypeError, ValueError):
                return default

        def _str(key: str, default: str) -> str:
            v = qs.value(key, default)
            return str(v) if v is not None else default

        ui_theme = _str("ui/theme", defaults.ui_theme)
        if ui_theme not in UI_THEMES:
            ui_theme = defaults.ui_theme
        vp_bg = _str("ui/viewport_bg_theme", defaults.viewport_bg_theme)
        if vp_bg not in VIEWPORT_BG_THEMES:
            vp_bg = defaults.viewport_bg_theme

        sel_col = _str("display/selection_color", defaults.selection_color)
        if sel_col.lower() in ("#ff8c1a", "#f0821e", "#d97218"):
            sel_col = defaults.selection_color
        vert_col = _str("display/vertex_color", defaults.vertex_color)
        if vert_col.lower() in ("#5ab8ff", "#bcc6d4"):
            vert_col = defaults.vertex_color

        return cls(
            gpu_backend=_str("gpu/backend", defaults.gpu_backend),
            depth_prepass=_bool("gpu/depth_prepass", defaults.depth_prepass),
            frustum_culling=_bool("gpu/frustum_culling", defaults.frustum_culling),
            hdr_tonemap=_bool("gpu/hdr_tonemap", defaults.hdr_tonemap),
            edge_antialiasing=_bool("gpu/edge_antialiasing", defaults.edge_antialiasing),
            exposure=_float("gpu/exposure", defaults.exposure),
            vertex_point_size=_float("display/vertex_point_size", defaults.vertex_point_size),
            edge_thickness=_float("display/edge_thickness", defaults.edge_thickness),
            override_shading_color=_bool("display/override_shading_color", defaults.override_shading_color),
            shading_color=_str("display/shading_color", defaults.shading_color),
            wire_color=_str("display/wire_color", defaults.wire_color),
            vertex_color=vert_col,
            selection_color=sel_col,
            show_selection_box=_bool("display/show_selection_box", defaults.show_selection_box),
            selection_box_color=_str("display/selection_box_color", defaults.selection_box_color),
            light_key_intensity=_float("lighting/key_intensity", defaults.light_key_intensity),
            light_ambient_strength=_float("lighting/ambient_strength", defaults.light_ambient_strength),
            light_specular_strength=_float("lighting/specular_strength", defaults.light_specular_strength),
            light_ao_strength=_float("lighting/ao_strength", defaults.light_ao_strength),
            light_azimuth_deg=_float("lighting/azimuth_deg", defaults.light_azimuth_deg),
            light_elevation_deg=_float("lighting/elevation_deg", defaults.light_elevation_deg),
            show_grid=_bool("grid/show", defaults.show_grid),
            grid_infinite=_bool("grid/infinite", defaults.grid_infinite),
            grid_extent=_float("grid/extent", defaults.grid_extent),
            grid_minor_spacing=_float("grid/minor_spacing", defaults.grid_minor_spacing),
            grid_major_spacing=_float("grid/major_spacing", defaults.grid_major_spacing),
            grid_macro_spacing=_float("grid/macro_spacing", defaults.grid_macro_spacing),
            grid_fade_distance=_float("grid/fade_distance", defaults.grid_fade_distance),
            grid_opacity=_float("grid/opacity", defaults.grid_opacity),
            grid_show_axes=_bool("grid/show_axes", defaults.grid_show_axes),
            ui_theme=ui_theme,
            viewport_bg_theme=vp_bg,
            native_swapchain=_bool("perf/native_swapchain", defaults.native_swapchain),
            high_refresh=_bool("perf/high_refresh", defaults.high_refresh),
            orbit_sensitivity=_float("input/orbit_sensitivity", defaults.orbit_sensitivity),
            zoom_sensitivity=_float("input/zoom_sensitivity", defaults.zoom_sensitivity),
            keymap_profile=_str("input/keymap_profile", defaults.keymap_profile),
        )

    def save(self) -> None:
        qs = QSettings("MatCAD", "MatCADStudio")
        qs.setValue("gpu/backend", self.gpu_backend)
        qs.setValue("gpu/depth_prepass", self.depth_prepass)
        qs.setValue("gpu/frustum_culling", self.frustum_culling)
        qs.setValue("gpu/hdr_tonemap", self.hdr_tonemap)
        qs.setValue("gpu/edge_antialiasing", self.edge_antialiasing)
        qs.setValue("gpu/exposure", self.exposure)
        qs.setValue("display/vertex_point_size", self.vertex_point_size)
        qs.setValue("display/edge_thickness", self.edge_thickness)
        qs.setValue("display/override_shading_color", self.override_shading_color)
        qs.setValue("display/shading_color", self.shading_color)
        qs.setValue("display/wire_color", self.wire_color)
        qs.setValue("display/vertex_color", self.vertex_color)
        qs.setValue("display/selection_color", self.selection_color)
        qs.setValue("display/show_selection_box", self.show_selection_box)
        qs.setValue("display/selection_box_color", self.selection_box_color)
        qs.setValue("lighting/key_intensity", self.light_key_intensity)
        qs.setValue("lighting/ambient_strength", self.light_ambient_strength)
        qs.setValue("lighting/specular_strength", self.light_specular_strength)
        qs.setValue("lighting/ao_strength", self.light_ao_strength)
        qs.setValue("lighting/azimuth_deg", self.light_azimuth_deg)
        qs.setValue("lighting/elevation_deg", self.light_elevation_deg)
        qs.setValue("grid/show", self.show_grid)
        qs.setValue("grid/infinite", self.grid_infinite)
        qs.setValue("grid/extent", self.grid_extent)
        qs.setValue("grid/minor_spacing", self.grid_minor_spacing)
        qs.setValue("grid/major_spacing", self.grid_major_spacing)
        qs.setValue("grid/macro_spacing", self.grid_macro_spacing)
        qs.setValue("grid/fade_distance", self.grid_fade_distance)
        qs.setValue("grid/opacity", self.grid_opacity)
        qs.setValue("grid/show_axes", self.grid_show_axes)
        qs.setValue("ui/theme", self.ui_theme)
        qs.setValue("ui/viewport_bg_theme", self.viewport_bg_theme)
        qs.setValue("perf/native_swapchain", self.native_swapchain)
        qs.setValue("perf/high_refresh", self.high_refresh)
        qs.setValue("input/orbit_sensitivity", self.orbit_sensitivity)
        qs.setValue("input/zoom_sensitivity", self.zoom_sensitivity)
        qs.setValue("input/keymap_profile", self.keymap_profile)
        qs.sync()

    def copy(self) -> "AppSettings":
        return AppSettings(**asdict(self))


class PreferencesDialog(QDialog):
    """Authentic Foundry Modo Preferences Dialog clone with category tree & live Apply."""

    PAGE_GPU = 0
    PAGE_GRID = 1
    PAGE_THEMES = 2
    PAGE_PERF = 3
    PAGE_VIEWPORT = 4

    def __init__(
        self,
        settings: AppSettings,
        backend_info: dict[str, Any],
        on_apply: Callable[[AppSettings], None],
        initial_page: int = 0,
        parent: QWidget | None = None,
    ) -> None:
        super().__init__(parent)
        self.setWindowTitle("Preferences — MatCAD")
        self.resize(740, 520)
        self.setMinimumSize(640, 440)

        self._initial_settings = settings.copy()
        self._working = settings.copy()
        self._backend_info = dict(backend_info)
        self._on_apply = on_apply

        root = QVBoxLayout(self)
        root.setContentsMargins(6, 6, 6, 6)
        root.setSpacing(6)

        splitter = QSplitter(Qt.Orientation.Horizontal, self)

        # Left Modo Category Tree
        self._tree = QTreeWidget(splitter)
        self._tree.setHeaderHidden(True)
        self._tree.setMinimumWidth(185)
        self._tree.setMaximumWidth(230)
        self._tree.setIndentation(14)

        grp_display = QTreeWidgetItem(["Display"])
        item_gpu = QTreeWidgetItem(["Graphics / GPU"])
        item_gpu.setData(0, Qt.ItemDataRole.UserRole, self.PAGE_GPU)
        item_vp = QTreeWidgetItem(["Viewport Display"])
        item_vp.setData(0, Qt.ItemDataRole.UserRole, self.PAGE_VIEWPORT)
        item_grid = QTreeWidgetItem(["Grid & Workplane"])
        item_grid.setData(0, Qt.ItemDataRole.UserRole, self.PAGE_GRID)
        item_themes = QTreeWidgetItem(["UI & Viewport Themes"])
        item_themes.setData(0, Qt.ItemDataRole.UserRole, self.PAGE_THEMES)
        grp_display.addChildren([item_gpu, item_vp, item_grid, item_themes])

        grp_sys = QTreeWidgetItem(["System"])
        item_perf = QTreeWidgetItem(["Performance & Input"])
        item_perf.setData(0, Qt.ItemDataRole.UserRole, self.PAGE_PERF)
        grp_sys.addChild(item_perf)

        self._tree.addTopLevelItem(grp_display)
        self._tree.addTopLevelItem(grp_sys)
        grp_display.setExpanded(True)
        grp_sys.setExpanded(True)

        self._page_items = {
            self.PAGE_GPU: item_gpu,
            self.PAGE_GRID: item_grid,
            self.PAGE_THEMES: item_themes,
            self.PAGE_PERF: item_perf,
            self.PAGE_VIEWPORT: item_vp,
        }
        self._tree.currentItemChanged.connect(self._on_tree_changed)

        # Right Stacked Settings Pages
        right_frame = QFrame(splitter)
        right_frame.setObjectName("PanelSurface")
        right_v = QVBoxLayout(right_frame)
        right_v.setContentsMargins(0, 0, 0, 0)
        right_v.setSpacing(0)

        self._banner = QLabel("Display  >  Graphics / GPU")
        self._banner.setObjectName("PrefsBanner")
        right_v.addWidget(self._banner)

        self._stack = QStackedWidget(right_frame)
        self._stack.addWidget(self._build_gpu_page())
        self._stack.addWidget(self._build_grid_page())
        self._stack.addWidget(self._build_themes_page())
        self._stack.addWidget(self._build_perf_page())
        self._stack.addWidget(self._build_viewport_display_page())
        right_v.addWidget(self._stack, 1)

        splitter.addWidget(self._tree)
        splitter.addWidget(right_frame)
        splitter.setSizes([195, 530])
        root.addWidget(splitter, 1)

        # Bottom Action Buttons
        btn_row = QHBoxLayout()
        btn_row.setSpacing(6)
        btn_reset = QPushButton("Reset to Defaults")
        btn_reset.clicked.connect(self._reset_defaults)
        btn_row.addWidget(btn_reset)
        btn_row.addStretch()

        btn_apply = QPushButton("Apply")
        btn_apply.clicked.connect(self._apply_current)
        btn_ok = QPushButton("OK")
        btn_ok.setDefault(True)
        btn_ok.clicked.connect(self._accept_and_apply)
        btn_cancel = QPushButton("Cancel")
        btn_cancel.clicked.connect(self.reject)

        btn_row.addWidget(btn_apply)
        btn_row.addWidget(btn_ok)
        btn_row.addWidget(btn_cancel)
        root.addLayout(btn_row)

        self._load_into_widgets(self._working)
        self.select_page(initial_page)

    def select_page(self, page_idx: int) -> None:
        item = self._page_items.get(page_idx, self._page_items[self.PAGE_GPU])
        self._tree.setCurrentItem(item)

    def _on_tree_changed(self, current: QTreeWidgetItem | None, _prev) -> None:
        if current is None:
            return
        idx = current.data(0, Qt.ItemDataRole.UserRole)
        if idx is None:
            if current.childCount() > 0:
                self._tree.setCurrentItem(current.child(0))
            return
        self._stack.setCurrentIndex(int(idx))
        titles = {
            self.PAGE_GPU: "Display  >  Graphics / GPU",
            self.PAGE_GRID: "Display  >  Grid & Workplane",
            self.PAGE_THEMES: "Display  >  UI & Viewport Themes",
            self.PAGE_PERF: "System  >  Performance & Input",
            self.PAGE_VIEWPORT: "Display  >  Viewport Display",
        }
        self._banner.setText(titles.get(int(idx), "Preferences"))

    # ------------------------------------------------------------------
    # Page 0: Graphics & GPU Backend (Moved here from top bar)
    # ------------------------------------------------------------------
    def _build_gpu_page(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(10, 10, 10, 10)
        lay.setSpacing(8)

        g_api = QGroupBox("GPU Graphics API")
        f_api = QFormLayout(g_api)
        f_api.setSpacing(6)

        self._gpu_combo = QComboBox()
        avail = set(_matcad_core.available_backends())
        self._gpu_combo.addItem("Auto (Vulkan 1.3 Primary, DirectX 12 Fallback)", "auto")
        self._gpu_combo.addItem("Vulkan 1.3 (Primary Cross-Platform)", "vulkan")
        dx_lbl = "DirectX 12 (Windows Native)" if "dx12" in avail else "DirectX 12 (Windows Only)"
        self._gpu_combo.addItem(dx_lbl, "dx12")
        f_api.addRow("Graphics Backend:", self._gpu_combo)

        vram_tag = "DEVICE_LOCAL / DEFAULT VRAM + Staging DMA" if self._backend_info.get("device_local_vram", True) else "Host-Visible"
        self._adapter_lbl = QLabel(
            f"<b>Active API:</b> {self._backend_info.get('backend_name', 'Vulkan')} "
            f"{self._backend_info.get('api_version', '')}<br>"
            f"<b>GPU Adapter:</b> {self._backend_info.get('adapter_name', 'Unknown')}<br>"
            f"<b>Mesh Memory:</b> {vram_tag}<br>"
            f"<b>Available Backends:</b> {', '.join(avail) or 'none'}  |  <b>Qt:</b> {qVersion()}"
        )
        self._adapter_lbl.setWordWrap(True)
        self._adapter_lbl.setObjectName("HintLabel")
        f_api.addRow("Active Hardware:", self._adapter_lbl)
        lay.addWidget(g_api)

        g_pipe = QGroupBox("Viewport Render Pipeline")
        f_pipe = QFormLayout(g_pipe)
        f_pipe.setSpacing(6)

        self._chk_prepass = QCheckBox("Enable Early Depth Z-Prepass (reduces overdraw on dense meshes)")
        self._chk_cull = QCheckBox("Enable World-Space Frustum Culling")
        self._chk_tonemap = QCheckBox("Enable HDR ACES Filmic Tonemapping")
        self._chk_aa = QCheckBox("Enable Edge Anti-Aliasing (FXAA)")
        self._spin_exposure = QDoubleSpinBox()
        self._spin_exposure.setRange(0.25, 3.0)
        self._spin_exposure.setSingleStep(0.05)
        self._spin_exposure.setDecimals(2)

        f_pipe.addRow("", self._chk_prepass)
        f_pipe.addRow("", self._chk_cull)
        f_pipe.addRow("", self._chk_tonemap)
        f_pipe.addRow("", self._chk_aa)
        f_pipe.addRow("HDR Exposure:", self._spin_exposure)
        lay.addWidget(g_pipe)

        lay.addStretch()
        return w

    # ------------------------------------------------------------------
    # Page 1: Grid & Workplane (Finite vs Infinite + Standard Settings)
    # ------------------------------------------------------------------
    def _build_grid_page(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(10, 10, 10, 10)
        lay.setSpacing(8)

        g_mode = QGroupBox("Workplane Grid Plane Mode")
        v_mode = QVBoxLayout(g_mode)
        v_mode.setSpacing(5)

        self._chk_grid_show = QCheckBox("Show Workplane Grid in Viewports")
        self._rad_finite = QRadioButton("Finite Grid Plane (Maya / Modo bounded plane with crisp border)")
        self._rad_infinite = QRadioButton("Infinite Grid Plane (horizon-extending with smooth radial fade)")
        self._rad_finite.toggled.connect(self._update_grid_mode_enabled)
        self._rad_infinite.toggled.connect(self._update_grid_mode_enabled)

        v_mode.addWidget(self._chk_grid_show)
        v_mode.addWidget(self._rad_finite)
        v_mode.addWidget(self._rad_infinite)
        lay.addWidget(g_mode)

        g_std = QGroupBox("Standard Grid Dimensions && Spacing")
        f_std = QFormLayout(g_std)
        f_std.setSpacing(6)

        self._spin_extent = QDoubleSpinBox()
        self._spin_extent.setRange(1.0, 250.0)
        self._spin_extent.setSingleStep(1.0)
        self._spin_extent.setSuffix(" m  (half-width)")
        f_std.addRow("Finite Plane Extent:", self._spin_extent)

        self._spin_minor = QDoubleSpinBox()
        self._spin_minor.setRange(0.05, 10.0)
        self._spin_minor.setSingleStep(0.05)
        self._spin_minor.setDecimals(2)
        self._spin_minor.setSuffix(" m")
        f_std.addRow("Minor Subdivision:", self._spin_minor)

        self._spin_major = QDoubleSpinBox()
        self._spin_major.setRange(0.25, 50.0)
        self._spin_major.setSingleStep(0.25)
        self._spin_major.setDecimals(2)
        self._spin_major.setSuffix(" m")
        f_std.addRow("Major Grid Step:", self._spin_major)

        self._spin_macro = QDoubleSpinBox()
        self._spin_macro.setRange(1.0, 500.0)
        self._spin_macro.setSingleStep(1.0)
        self._spin_macro.setDecimals(1)
        self._spin_macro.setSuffix(" m")
        f_std.addRow("Macro Grid Step:", self._spin_macro)

        self._spin_fade = QDoubleSpinBox()
        self._spin_fade.setRange(10.0, 1000.0)
        self._spin_fade.setSingleStep(10.0)
        self._spin_fade.setDecimals(0)
        self._spin_fade.setSuffix(" m")
        f_std.addRow("Infinite Fade Distance:", self._spin_fade)

        op_row = QHBoxLayout()
        self._slider_opacity = QSlider(Qt.Orientation.Horizontal)
        self._slider_opacity.setRange(10, 100)
        self._lbl_opacity = QLabel("90%")
        self._lbl_opacity.setMinimumWidth(34)
        self._slider_opacity.valueChanged.connect(lambda v: self._lbl_opacity.setText(f"{v}%"))
        op_row.addWidget(self._slider_opacity, 1)
        op_row.addWidget(self._lbl_opacity)
        f_std.addRow("Grid Opacity:", op_row)

        self._chk_axes = QCheckBox("Show World X (Red) and Z (Green) Axis Lines")
        f_std.addRow("", self._chk_axes)

        lay.addWidget(g_std)
        lay.addStretch()
        return w

    def _update_grid_mode_enabled(self) -> None:
        is_inf = self._rad_infinite.isChecked()
        self._spin_extent.setEnabled(not is_inf)
        self._spin_fade.setEnabled(is_inf)

    # ------------------------------------------------------------------
    # Page 2: UI & Viewport Themes (Modo Charcoal, Maya Dark, Modo Blue)
    # ------------------------------------------------------------------
    def _build_themes_page(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(10, 10, 10, 10)
        lay.setSpacing(8)

        g_ui = QGroupBox("Application UI Theme")
        f_ui = QFormLayout(g_ui)
        f_ui.setSpacing(6)

        self._ui_theme_combo = QComboBox()
        for key, pal in UI_THEMES.items():
            self._ui_theme_combo.addItem(pal["label"], key)
        f_ui.addRow("Color Scheme:", self._ui_theme_combo)

        ui_hint = QLabel(
            "Choose between Modo Charcoal (default amber/charcoal), Autodesk Maya Dark (steel-teal), "
            "or classic Luxology/Foundry Modo Classic Blue. Click Apply to preview immediately."
        )
        ui_hint.setWordWrap(True)
        ui_hint.setObjectName("HintLabel")
        f_ui.addRow("", ui_hint)
        lay.addWidget(g_ui)

        g_vp = QGroupBox("3D Viewport Background Theme")
        f_vp = QFormLayout(g_vp)
        f_vp.setSpacing(6)

        self._vp_bg_combo = QComboBox()
        for key, (label, _rgb) in VIEWPORT_BG_THEMES.items():
            self._vp_bg_combo.addItem(label, key)
        self._vp_bg_combo.currentIndexChanged.connect(self._update_vp_swatch)
        f_vp.addRow("Viewport Backdrop:", self._vp_bg_combo)

        self._vp_swatch = QFrame()
        self._vp_swatch.setFixedHeight(22)
        f_vp.addRow("Backdrop Preview:", self._vp_swatch)
        lay.addWidget(g_vp)

        lay.addStretch()
        return w

    def _update_vp_swatch(self) -> None:
        key = self._vp_bg_combo.currentData() or "modo_slate"
        _, (r, g, b) = VIEWPORT_BG_THEMES.get(key, VIEWPORT_BG_THEMES["modo_slate"])
        # Approximate ACES/sRGB preview swatch from linear clear color
        sr = min(255, int((r ** (1.0 / 2.2)) * 255))
        sg = min(255, int((g ** (1.0 / 2.2)) * 255))
        sb = min(255, int((b ** (1.0 / 2.2)) * 255))
        self._vp_swatch.setStyleSheet(
            f"background-color: rgb({sr}, {sg}, {sb}); border: 1px solid #555a66; border-radius: 2px;"
        )

    # ------------------------------------------------------------------
    # Page 3: Performance & Input
    # ------------------------------------------------------------------
    def _build_perf_page(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(10, 10, 10, 10)
        lay.setSpacing(8)

        g_perf = QGroupBox("Frame Pacing && C++20 Engine Acceleration")
        f_perf = QFormLayout(g_perf)
        f_perf.setSpacing(6)

        self._chk_high_refresh = QCheckBox("High-Refresh Render Pacing (120Hz / 8ms when dirty, 0% CPU when idle)")
        f_perf.addRow("", self._chk_high_refresh)

        self._chk_native_swap = QCheckBox("Direct Native HWND Swapchain on Windows (zero-readback VkSurfaceKHR / DXGI)")
        f_perf.addRow("", self._chk_native_swap)

        eng_note = QLabel(
            "• GPU Geometry: DEVICE_LOCAL (Vulkan) / DEFAULT (DirectX 12) VRAM with Staging DMA\n"
            "• Incremental Mesh Edits: 256-vertex dirty chunks with zero mid-frame GPU stalls\n"
            "• Triangulation & Ray Picking: Persistent C++20 ThreadPool (BVH, Sub-D, Deformers, Culling)\n"
            "• Presentation: Direct Win32 Swapchain on Windows + zero-copy QImage fallback"
        )
        eng_note.setObjectName("HintLabel")
        f_perf.addRow("Active Optimizations:", eng_note)
        lay.addWidget(g_perf)

        g_nav = QGroupBox("Viewport Navigation (Modo / Maya Alt+Mouse)")
        f_nav = QFormLayout(g_nav)
        f_nav.setSpacing(6)

        self._spin_orbit = QDoubleSpinBox()
        self._spin_orbit.setRange(0.25, 3.0)
        self._spin_orbit.setSingleStep(0.1)
        self._spin_orbit.setDecimals(2)
        f_nav.addRow("Orbit Sensitivity:", self._spin_orbit)

        self._spin_zoom = QDoubleSpinBox()
        self._spin_zoom.setRange(0.25, 3.0)
        self._spin_zoom.setSingleStep(0.1)
        self._spin_zoom.setDecimals(2)
        f_nav.addRow("Zoom Sensitivity:", self._spin_zoom)

        self._keymap_combo = QComboBox()
        self._keymap_combo.addItem("Modo + Maya Standard (Q/W/E/R/Y, 1/2/3/5, L, B, X, Tab)", "modo_maya")
        self._keymap_combo.addItem("Foundry Modo Classic", "modo")
        self._keymap_combo.addItem("Autodesk Maya Classic", "maya")
        f_nav.addRow("Keymap Profile:", self._keymap_combo)
        lay.addWidget(g_nav)

        lay.addStretch()
        return w

    # ------------------------------------------------------------------
    # Page 4: Viewport Display & Component Colors (Global Defaults)
    # ------------------------------------------------------------------
    def _build_viewport_display_page(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(10, 10, 10, 10)
        lay.setSpacing(8)

        g_comp = QGroupBox("Component Display && Edge Quality")
        f_comp = QFormLayout(g_comp)
        f_comp.setSpacing(6)

        self._spin_vert_size = QDoubleSpinBox()
        self._spin_vert_size.setRange(2.0, 18.0)
        self._spin_vert_size.setSingleStep(0.5)
        self._spin_vert_size.setSuffix(" px")
        f_comp.addRow("Vertex Point Size (Vertex Mode):", self._spin_vert_size)

        self._spin_edge_thick = QDoubleSpinBox()
        self._spin_edge_thick.setRange(0.5, 6.0)
        self._spin_edge_thick.setSingleStep(0.2)
        self._spin_edge_thick.setSuffix(" px")
        f_comp.addRow("Edge Thickness (Edge Mode):", self._spin_edge_thick)

        self._chk_aa_vp = QCheckBox("Enable Edge Anti-Aliasing (FXAA)")
        self._chk_aa.toggled.connect(self._sync_aa_from_gpu)
        self._chk_aa_vp.toggled.connect(self._sync_aa_from_vp)
        f_comp.addRow("", self._chk_aa_vp)

        self._chk_sel_box = QCheckBox("Show Item Selection Box (3D Corner Brackets)")
        f_comp.addRow("", self._chk_sel_box)
        self._col_sel_box = ColorSwatchButton("#5cb8ff", "Selection Box Color")
        f_comp.addRow("Selection Box Color:", self._col_sel_box)
        lay.addWidget(g_comp)

        g_col = QGroupBox("Viewport Shading && Highlight Colors")
        f_col = QFormLayout(g_col)
        f_col.setSpacing(6)

        self._chk_shade_ovr = QCheckBox("Override PBR / Shaded Albedo with Custom Shading Color")
        f_col.addRow("", self._chk_shade_ovr)

        self._col_shade = ColorSwatchButton("#8a827a", "Default Shading Color")
        f_col.addRow("Shading Color:", self._col_shade)

        self._col_wire = ColorSwatchButton("#1a1f29", "Default Edge / Wire Color")
        f_col.addRow("Edge / Wire Color:", self._col_wire)

        self._col_vert = ColorSwatchButton("#5c6878", "Default Vertex Color")
        f_col.addRow("Vertex Color:", self._col_vert)

        self._col_sel = ColorSwatchButton("#5cb8ff", "Selection Highlight Color")
        f_col.addRow("Selection Highlight Color:", self._col_sel)
        lay.addWidget(g_col)

        g_lit = QGroupBox("Global Viewport Lighting Balance")
        f_lit = QFormLayout(g_lit)
        f_lit.setSpacing(5)
        self._spin_l_key = QDoubleSpinBox(); self._spin_l_key.setRange(0.0, 6.0); self._spin_l_key.setSingleStep(0.1)
        self._spin_l_amb = QDoubleSpinBox(); self._spin_l_amb.setRange(0.0, 2.0); self._spin_l_amb.setSingleStep(0.05)
        self._spin_l_spec = QDoubleSpinBox(); self._spin_l_spec.setRange(0.0, 2.0); self._spin_l_spec.setSingleStep(0.05)
        self._spin_l_ao = QDoubleSpinBox(); self._spin_l_ao.setRange(0.0, 2.0); self._spin_l_ao.setSingleStep(0.05)
        self._spin_l_az = QDoubleSpinBox(); self._spin_l_az.setRange(-180.0, 180.0); self._spin_l_az.setSingleStep(5.0); self._spin_l_az.setSuffix("°")
        self._spin_l_el = QDoubleSpinBox(); self._spin_l_el.setRange(5.0, 89.0); self._spin_l_el.setSingleStep(2.0); self._spin_l_el.setSuffix("°")
        f_lit.addRow("Key Light Intensity:", self._spin_l_key)
        f_lit.addRow("Ambient / Fill:", self._spin_l_amb)
        f_lit.addRow("Specular / Shine:", self._spin_l_spec)
        f_lit.addRow("AO / Cavity Darken:", self._spin_l_ao)
        f_lit.addRow("Light Azimuth / Elev:", self._wrap_pair(self._spin_l_az, self._spin_l_el))
        lay.addWidget(g_lit)

        lay.addStretch()
        return w

    @staticmethod
    def _wrap_pair(a: QWidget, b: QWidget) -> QWidget:
        row = QWidget()
        h = QHBoxLayout(row)
        h.setContentsMargins(0, 0, 0, 0)
        h.setSpacing(6)
        h.addWidget(a, 1)
        h.addWidget(b, 1)
        return row

    def _sync_aa_from_gpu(self, checked: bool) -> None:
        self._chk_aa_vp.blockSignals(True)
        self._chk_aa_vp.setChecked(checked)
        self._chk_aa_vp.blockSignals(False)

    def _sync_aa_from_vp(self, checked: bool) -> None:
        self._chk_aa.blockSignals(True)
        self._chk_aa.setChecked(checked)
        self._chk_aa.blockSignals(False)

    # ------------------------------------------------------------------
    # Load / Collect / Apply
    # ------------------------------------------------------------------
    def _load_into_widgets(self, s: AppSettings) -> None:
        idx = self._gpu_combo.findData(s.gpu_backend)
        self._gpu_combo.setCurrentIndex(max(idx, 0))
        self._chk_prepass.setChecked(s.depth_prepass)
        self._chk_cull.setChecked(s.frustum_culling)
        self._chk_tonemap.setChecked(s.hdr_tonemap)
        self._chk_aa.blockSignals(True)
        self._chk_aa.setChecked(s.edge_antialiasing)
        self._chk_aa.blockSignals(False)
        self._chk_aa_vp.blockSignals(True)
        self._chk_aa_vp.setChecked(s.edge_antialiasing)
        self._chk_aa_vp.blockSignals(False)
        self._spin_exposure.setValue(s.exposure)

        self._spin_vert_size.setValue(s.vertex_point_size)
        self._spin_edge_thick.setValue(s.edge_thickness)
        self._chk_sel_box.setChecked(s.show_selection_box)
        self._col_sel_box.set_color_hex(s.selection_box_color)
        self._chk_shade_ovr.setChecked(s.override_shading_color)
        self._col_shade.set_color_hex(s.shading_color)
        self._col_wire.set_color_hex(s.wire_color)
        self._col_vert.set_color_hex(s.vertex_color)
        self._col_sel.set_color_hex(s.selection_color)
        self._spin_l_key.setValue(s.light_key_intensity)
        self._spin_l_amb.setValue(s.light_ambient_strength)
        self._spin_l_spec.setValue(s.light_specular_strength)
        self._spin_l_ao.setValue(s.light_ao_strength)
        self._spin_l_az.setValue(s.light_azimuth_deg)
        self._spin_l_el.setValue(s.light_elevation_deg)

        self._chk_grid_show.setChecked(s.show_grid)
        self._rad_infinite.setChecked(s.grid_infinite)
        self._rad_finite.setChecked(not s.grid_infinite)
        self._spin_extent.setValue(s.grid_extent)
        self._spin_minor.setValue(s.grid_minor_spacing)
        self._spin_major.setValue(s.grid_major_spacing)
        self._spin_macro.setValue(s.grid_macro_spacing)
        self._spin_fade.setValue(s.grid_fade_distance)
        self._slider_opacity.setValue(int(round(s.grid_opacity * 100)))
        self._chk_axes.setChecked(s.grid_show_axes)
        self._update_grid_mode_enabled()

        ui_idx = self._ui_theme_combo.findData(s.ui_theme)
        self._ui_theme_combo.setCurrentIndex(max(ui_idx, 0))
        vp_idx = self._vp_bg_combo.findData(s.viewport_bg_theme)
        self._vp_bg_combo.setCurrentIndex(max(vp_idx, 0))
        self._update_vp_swatch()

        self._chk_native_swap.setChecked(s.native_swapchain)
        self._chk_high_refresh.setChecked(s.high_refresh)
        self._spin_orbit.setValue(s.orbit_sensitivity)
        self._spin_zoom.setValue(s.zoom_sensitivity)
        km_idx = self._keymap_combo.findData(s.keymap_profile)
        self._keymap_combo.setCurrentIndex(max(km_idx, 0))

    def collect_settings(self) -> AppSettings:
        return AppSettings(
            gpu_backend=str(self._gpu_combo.currentData() or "auto"),
            depth_prepass=self._chk_prepass.isChecked(),
            frustum_culling=self._chk_cull.isChecked(),
            hdr_tonemap=self._chk_tonemap.isChecked(),
            edge_antialiasing=self._chk_aa.isChecked(),
            exposure=float(self._spin_exposure.value()),
            vertex_point_size=float(self._spin_vert_size.value()),
            edge_thickness=float(self._spin_edge_thick.value()),
            override_shading_color=self._chk_shade_ovr.isChecked(),
            shading_color=self._col_shade.color_hex(),
            wire_color=self._col_wire.color_hex(),
            vertex_color=self._col_vert.color_hex(),
            selection_color=self._col_sel.color_hex(),
            show_selection_box=self._chk_sel_box.isChecked(),
            selection_box_color=self._col_sel_box.color_hex(),
            light_key_intensity=float(self._spin_l_key.value()),
            light_ambient_strength=float(self._spin_l_amb.value()),
            light_specular_strength=float(self._spin_l_spec.value()),
            light_ao_strength=float(self._spin_l_ao.value()),
            light_azimuth_deg=float(self._spin_l_az.value()),
            light_elevation_deg=float(self._spin_l_el.value()),
            show_grid=self._chk_grid_show.isChecked(),
            grid_infinite=self._rad_infinite.isChecked(),
            grid_extent=float(self._spin_extent.value()),
            grid_minor_spacing=float(self._spin_minor.value()),
            grid_major_spacing=float(self._spin_major.value()),
            grid_macro_spacing=float(self._spin_macro.value()),
            grid_fade_distance=float(self._spin_fade.value()),
            grid_opacity=self._slider_opacity.value() / 100.0,
            grid_show_axes=self._chk_axes.isChecked(),
            ui_theme=str(self._ui_theme_combo.currentData() or "modo_charcoal"),
            viewport_bg_theme=str(self._vp_bg_combo.currentData() or "modo_slate"),
            native_swapchain=self._chk_native_swap.isChecked(),
            high_refresh=self._chk_high_refresh.isChecked(),
            orbit_sensitivity=float(self._spin_orbit.value()),
            zoom_sensitivity=float(self._spin_zoom.value()),
            keymap_profile=str(self._keymap_combo.currentData() or "modo_maya"),
        )

    def _reset_defaults(self) -> None:
        self._load_into_widgets(AppSettings())

    def _apply_current(self) -> None:
        self._working = self.collect_settings()
        self._working.save()
        self._on_apply(self._working)

    def _accept_and_apply(self) -> None:
        self._apply_current()
        self.accept()
