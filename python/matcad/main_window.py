"""MatCAD Main Window — Foundry Modo UI Clone with subtle Autodesk Maya blend (Qt 6.10.3)."""

from __future__ import annotations

import datetime
import io
import traceback
from contextlib import redirect_stdout
from pathlib import Path
from typing import Any, Callable

from PySide6.QtCore import Qt, QTimer, qVersion
from PySide6.QtGui import QAction, QColor, QKeySequence, QShortcut
from PySide6.QtWidgets import (
    QButtonGroup,
    QColorDialog,
    QComboBox,
    QDoubleSpinBox,
    QFileDialog,
    QFormLayout,
    QFrame,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QHeaderView,
    QLabel,
    QLineEdit,
    QMainWindow,
    QMessageBox,
    QPlainTextEdit,
    QPushButton,
    QScrollArea,
    QSizePolicy,
    QSlider,
    QSplitter,
    QStackedWidget,
    QStatusBar,
    QTableWidget,
    QTableWidgetItem,
    QTabWidget,
    QToolBar,
    QToolButton,
    QTreeWidget,
    QTreeWidgetItem,
    QVBoxLayout,
    QWidget,
)

from . import __version__, _matcad_core
from .command_palette import CommandPaletteDialog, PaletteCommand
from .modo_tools import MODO_LAYOUT_TABS, MODO_TOOL_TABS, ModoToolSpec, all_modo_tools
from .preferences import AppSettings, PreferencesDialog
from .theme import VIEWPORT_BG_THEMES, get_ui_stylesheet
from .viewport import ViewportPane, ViewportWidget


# Blended Maya + Modo shader presets (applied live to active item PBR material)
SHADER_PRESETS: dict[str, tuple[str, tuple[float, float, float], float, float]] = {
    "maya_lambert": ("Maya Lambert1", (0.52, 0.54, 0.58), 0.00, 0.68),
    "modo_default": ("Modo Default Base", (0.62, 0.64, 0.68), 0.05, 0.42),
    "maya_blinn": ("Maya Blinn Steel", (0.74, 0.77, 0.82), 0.85, 0.24),
    "modo_amber": ("Modo Studio Amber", (0.88, 0.45, 0.16), 0.10, 0.34),
    "modo_clay": ("Modo Warm Clay", (0.64, 0.59, 0.54), 0.00, 0.58),
    "maya_teal": ("Maya Viewport Teal", (0.18, 0.55, 0.68), 0.32, 0.28),
}


class MatCadMainWindow(QMainWindow):
    """Authentic Foundry Modo UI clone lightly blended with Autodesk Maya ergonomics in Qt 6.10.3."""

    def __init__(
        self,
        backend: str | None = None,
        preset: str = "studio",
        startup_files: list[str] | None = None,
        shader_dir: str = "",
        progress_cb: Callable[[float, str], None] | None = None,
    ) -> None:
        super().__init__()
        self._progress_cb = progress_cb
        self._emit_progress(0.28, "Loading MatCAD Preferences & Theme Engine...")

        self._settings = AppSettings.load()
        chosen_backend = backend or self._settings.gpu_backend or "auto"

        self.setWindowTitle(
            f"MatCAD v{__version__} — Modo / Maya Direct-Modeling Studio (Qt 6.10.3 | Vulkan & DirectX 12)"
        )
        self.resize(1460, 880)
        self.setStyleSheet(get_ui_stylesheet(self._settings.ui_theme))

        self._emit_progress(0.46, f"Initializing C++20 GPU Engine ({chosen_backend.upper()}) & VRAM...")
        self._session = _matcad_core.EngineSession(1280, 720, chosen_backend, shader_dir)
        if preset != "studio":
            self._session.load_preset(preset)

        self._syncing_ui = False
        self._startup_files = list(startup_files or [])
        self._current_color = (0.62, 0.65, 0.70)
        self._active_tool: ModoToolSpec | None = None
        self._tool_buttons: dict[str, QPushButton] = {}
        self._rail_buttons: list[QToolButton] = []
        self._commands: list[PaletteCommand] = []
        self._current_sel_mode = "polygon"
        self._current_action_center = "Automatic"
        self._current_falloff = "Radial"
        self._current_symmetry = "Off"

        self._viewport_layout_mode: str = "single"  # "single" | "dual" | "quad"
        self._pre_max_layout: str = "quad"
        self._active_pane_id: int = 0
        self._viewport_panes: list[ViewportPane] = []

        self._show_cmd_history: bool = True
        self._show_python_script: bool = True

        self._emit_progress(0.68, "Building Modo Tool Dock, Multi-Viewport & Inspector...")
        self._build_menus()
        self._build_modo_workspace()
        self._build_status_bar()
        self._register_shortcuts_and_palette()

        self._apply_settings(self._settings, allow_backend_switch=False)
        self._set_viewport_layout("single")

        self._refresh_item_list()
        self._refresh_shader_tree()
        self._refresh_properties()
        self._refresh_tool_pipe_table()
        self._refresh_backend_ui()
        self._show_tool_properties(None)

        info = self._session.backend_info()
        vram_str = "DEVICE_LOCAL VRAM" if info.get("device_local_vram", True) else "Host"
        self._log(
            f"MatCAD v{__version__} ready — Qt {qVersion()} | "
            f"{info['backend_name']} {info['api_version']} ({info['adapter_name']}, {vram_str})"
        )

        self._io_timer = QTimer(self)
        self._io_timer.setInterval(80)
        self._io_timer.timeout.connect(self._poll_io)
        self._io_timer.start()

        if self._startup_files:
            QTimer.singleShot(150, self._dispatch_startup_files)

        self._emit_progress(0.84, "Workspace initialized.")

    def _emit_progress(self, frac: float, msg: str) -> None:
        if self._progress_cb is not None:
            self._progress_cb(frac, msg)

    @property
    def session(self) -> Any:
        return self._session

    @property
    def viewport(self) -> ViewportWidget:
        return self._viewport_panes[self._active_pane_id].canvas

    @property
    def viewport_panes(self) -> list[ViewportPane]:
        return self._viewport_panes

    @property
    def rail_buttons(self) -> list[QToolButton]:
        return self._rail_buttons

    @property
    def settings(self) -> AppSettings:
        return self._settings

    def request_render_all(self) -> None:
        for pane in self._viewport_panes:
            if pane.isVisible():
                pane.canvas.request_render()

    def render_visible_viewports(self) -> dict[str, Any]:
        last_stats: dict[str, Any] = {}
        for pane in self._viewport_panes:
            if pane.isVisible():
                last_stats = pane.canvas.render_now()
        return last_stats

    # ------------------------------------------------------------------
    # Top Menu Bar (Modo + Maya conventions; Preferences under Help)
    # ------------------------------------------------------------------
    def _build_menus(self) -> None:
        mb = self.menuBar()

        m_file = mb.addMenu("&File")
        self._add_action(m_file, "Import Mesh (OBJ / STL / glTF)...", "Ctrl+I", self._open_import_dialog)
        m_exp = m_file.addMenu("Export Selected Mesh")
        self._add_action(m_exp, "Export Wavefront .OBJ...", "", lambda: self._open_export_dialog("obj"))
        self._add_action(m_exp, "Export Binary .STL...", "", lambda: self._open_export_dialog("stl"))
        self._add_action(m_exp, "Export Binary .GLB (glTF 2.0)...", "", lambda: self._open_export_dialog("glb"))
        m_file.addSeparator()
        self._add_action(m_file, "Save Viewport Screenshot (.ppm)...", "Ctrl+Shift+S", self._save_screenshot_dialog)
        m_file.addSeparator()
        self._add_action(m_file, "Quit", "Ctrl+Q", self.close)

        m_edit = mb.addMenu("&Edit")
        self._add_action(m_edit, "Undo", "Ctrl+Z", self._do_undo)
        self._add_action(m_edit, "Redo", "Ctrl+Shift+Z", self._do_redo)
        m_edit.addSeparator()
        self._add_action(m_edit, "Drop Active Tool", "Space", self._drop_active_tool)
        self._add_action(m_edit, "Command Palette...", "Ctrl+Shift+P", self._open_command_palette)

        m_geom = mb.addMenu("&Geometry")
        for kind, label in [
            ("cube", "Create Cube"),
            ("sphere", "Create Sphere"),
            ("torus", "Create Torus"),
            ("cylinder", "Create N-gon Cylinder"),
            ("plane", "Create Quad Plane"),
        ]:
            self._add_action(m_geom, label, "", lambda k=kind: self._add_primitive(k))

        m_sel = mb.addMenu("&Select")
        self._add_action(m_sel, "Vertices", "1", lambda: self._set_selection_mode("vertex"))
        self._add_action(m_sel, "Edges", "2", lambda: self._set_selection_mode("edge"))
        self._add_action(m_sel, "Polygons", "3", lambda: self._set_selection_mode("polygon"))
        self._add_action(m_sel, "Items", "5", lambda: self._set_selection_mode("item"))
        m_sel.addSeparator()
        self._add_action(m_sel, "Drop Selection", "Escape", self._clear_selection)

        m_shader = mb.addMenu("&Shading")
        for mode, label in [
            ("pbr", "Advanced (PBR)"),
            ("clay", "Default (Modo Clay)"),
            ("shaded_wire", "Maya Shaded + Wire"),
            ("wireframe", "Wireframe"),
        ]:
            self._add_action(m_shader, label, "", lambda m=mode: self._set_shading(m))
        m_shader.addSeparator()
        for key, (title, _, _, _) in SHADER_PRESETS.items():
            self._add_action(m_shader, f"Apply Material: {title}", "", lambda k=key: self._apply_shader_preset(k))

        m_render = mb.addMenu("&Renderer")
        self._add_action(
            m_render,
            "GPU & Render Settings (Preferences)...",
            "",
            lambda: self.open_preferences(PreferencesDialog.PAGE_GPU),
        )
        m_render.addSeparator()
        self._add_action(m_render, "Toggle Workplane Grid", "G", self._toggle_grid)
        self._add_action(m_render, "Toggle Falloff Heatmap", "H", self._toggle_heatmap)

        m_presets = mb.addMenu("&Presets")
        for pid, label in [
            ("studio", "Studio Trio Showcase"),
            ("cube", "Starter Unit Cube"),
            ("100x", "100x Instanced Grid"),
            ("1m", "1M Triangle Stress"),
            ("10m", "10M Triangle Stress"),
        ]:
            self._add_action(m_presets, label, "", lambda p=pid: self._load_preset(p))

        m_view = mb.addMenu("&View")
        self._add_action(m_view, "Single Viewport", "Ctrl+1", lambda: self._set_viewport_layout("single"))
        self._add_action(m_view, "Dual Viewport", "Ctrl+2", lambda: self._set_viewport_layout("dual"))
        self._add_action(m_view, "Quad Viewport", "Ctrl+4", lambda: self._set_viewport_layout("quad"))
        m_view.addSeparator()
        self._add_action(m_view, "Frame All", "A", self._frame_all)
        self._add_action(m_view, "Frame Selected", "F", self._frame_selected)
        m_view.addSeparator()
        self._add_action(m_view, "Toggle Left Tool Dock", "Ctrl+B", self._toggle_left_dock)

        self._act_show_cmd = QAction("Show Command History", self)
        self._act_show_cmd.setCheckable(True)
        self._act_show_cmd.setChecked(True)
        self._act_show_cmd.setShortcut(QKeySequence("Ctrl+`"))
        self._act_show_cmd.toggled.connect(self._set_cmd_history_visible)
        m_view.addAction(self._act_show_cmd)

        self._act_show_py = QAction("Show Python Script Console", self)
        self._act_show_py.setCheckable(True)
        self._act_show_py.setChecked(True)
        self._act_show_py.setShortcut(QKeySequence("Ctrl+Shift+Y"))
        self._act_show_py.toggled.connect(self._set_python_script_visible)
        m_view.addAction(self._act_show_py)

        # Preferences under Help menu (Modo-style Preferences Dialog)
        m_help = mb.addMenu("&Help")
        self._add_action(
            m_help,
            "Preferences...",
            "Ctrl+,",
            lambda: self.open_preferences(PreferencesDialog.PAGE_GPU),
        )
        m_help.addSeparator()
        self._add_action(m_help, "About MatCAD", "", self._show_about)

    def _add_action(self, menu, text: str, shortcut: str, slot) -> QAction:
        act = QAction(text, self)
        if shortcut:
            act.setShortcut(QKeySequence(shortcut))
        act.triggered.connect(slot)
        menu.addAction(act)
        return act

    # ------------------------------------------------------------------
    # Top Modo Modes Bar (Component Modes + Action Center + Falloff + Snaps + Single/Dual/Quad)
    # (GPU selector moved cleanly into Help -> Preferences!)
    # ------------------------------------------------------------------
    def _build_modo_modes_bar(self) -> QToolBar:
        bar = QToolBar("Modo Modes Bar", self)
        bar.setObjectName("ModoModesBar")
        bar.setMovable(False)

        self._mode_group = QButtonGroup(self)
        self._mode_group.setExclusive(True)
        self._mode_btns: dict[str, QToolButton] = {}
        for key, label, tip in [
            ("vertex", "Vertices", "Vertex Mode (1)"),
            ("edge", "Edges", "Edge Mode (2)"),
            ("polygon", "Polygons", "Polygon Mode (3)"),
            ("item", "Items", "Item Mode (5)"),
        ]:
            btn = QToolButton(bar)
            btn.setObjectName("ModeBtn")
            btn.setText(label)
            btn.setToolTip(tip)
            btn.setCheckable(True)
            btn.setChecked(key == "polygon")
            btn.clicked.connect(lambda _=False, m=key: self._set_selection_mode(m))
            self._mode_group.addButton(btn)
            self._mode_btns[key] = btn
            bar.addWidget(btn)

        bar.addSeparator()

        bar.addWidget(QLabel(" Action Center: ", bar))
        self._ac_combo = QComboBox(bar)
        self._ac_combo.setMinimumWidth(86)
        for ac in ["Automatic", "Selection", "Element", "Origin", "Local", "Pivot", "Screen"]:
            self._ac_combo.addItem(ac, ac.lower())
        self._ac_combo.currentIndexChanged.connect(self._on_action_center_changed)
        bar.addWidget(self._ac_combo)

        bar.addWidget(QLabel(" Falloff: ", bar))
        self._falloff_combo = QComboBox(bar)
        self._falloff_combo.setMinimumWidth(74)
        for label, key in [("Radial", "radial"), ("Linear", "linear"), ("None", "none")]:
            self._falloff_combo.addItem(label, key)
        self._falloff_combo.currentIndexChanged.connect(self._on_falloff_changed)
        bar.addWidget(self._falloff_combo)

        self._btn_heatmap = QToolButton(bar)
        self._btn_heatmap.setText("Map")
        self._btn_heatmap.setToolTip("Toggle Falloff Heatmap Overlay (H)")
        self._btn_heatmap.setCheckable(True)
        self._btn_heatmap.setChecked(False)
        self._btn_heatmap.toggled.connect(self._apply_render_flags)
        bar.addWidget(self._btn_heatmap)

        bar.addSeparator()

        self._btn_snap = QToolButton(bar)
        self._btn_snap.setText("Snapping")
        self._btn_snap.setToolTip("Toggle Snapping (X) — Phase 2")
        self._btn_snap.setCheckable(True)
        self._btn_snap.toggled.connect(
            lambda on: self._log(f"Snapping {'ON' if on else 'OFF'} (Phase 2 engine)")
        )
        bar.addWidget(self._btn_snap)

        bar.addWidget(QLabel(" Sym: ", bar))
        self._sym_combo = QComboBox(bar)
        self._sym_combo.setMinimumWidth(50)
        for sym in ["Off", "X", "Y", "Z"]:
            self._sym_combo.addItem(sym, sym)
        self._sym_combo.currentIndexChanged.connect(self._on_symmetry_changed)
        bar.addWidget(self._sym_combo)

        btn_wp = QToolButton(bar)
        btn_wp.setText("Workplane")
        btn_wp.setToolTip("Open Grid & Workplane Preferences")
        btn_wp.clicked.connect(lambda: self.open_preferences(PreferencesDialog.PAGE_GRID))
        bar.addWidget(btn_wp)

        bar.addSeparator()

        # Single / Dual / Quad Viewport Switcher
        bar.addWidget(QLabel(" Views: ", bar))
        self._vp_layout_group = QButtonGroup(self)
        self._vp_layout_group.setExclusive(True)
        self._vp_layout_btns: dict[str, QToolButton] = {}
        for lkey, ltxt, tip in [
            ("single", "Single", "Single Viewport (Ctrl+1)"),
            ("dual", "Dual", "Dual Split Viewports (Ctrl+2)"),
            ("quad", "Quad", "Quad Viewports: Persp / Top / Front / Right (Ctrl+4)"),
        ]:
            vb = QToolButton(bar)
            vb.setObjectName("VpLayoutBtn")
            vb.setText(ltxt)
            vb.setToolTip(tip)
            vb.setCheckable(True)
            vb.setChecked(lkey == "single")
            vb.clicked.connect(lambda _=False, k=lkey: self._set_viewport_layout(k))
            self._vp_layout_group.addButton(vb)
            self._vp_layout_btns[lkey] = vb
            bar.addWidget(vb)

        bar.addSeparator()

        # Scene Preset Switcher
        self._preset_combo = QComboBox(bar)
        self._preset_combo.setToolTip("Scene Preset / Stress Benchmark")
        self._preset_combo.setMinimumWidth(100)
        self._preset_combo.addItem("Studio Trio", "studio")
        self._preset_combo.addItem("Starter Cube", "cube")
        self._preset_combo.addItem("100x Instanced", "100x")
        self._preset_combo.addItem("1M Tri Stress", "1m")
        self._preset_combo.addItem("10M Tri Stress", "10m")
        self._preset_combo.currentIndexChanged.connect(
            lambda idx: self._load_preset(self._preset_combo.itemData(idx))
        )
        bar.addWidget(self._preset_combo)
        return bar

    # ------------------------------------------------------------------
    # Authentic Modo Workspace Layout
    # ------------------------------------------------------------------
    def _build_modo_workspace(self) -> None:
        root = QWidget(self)
        root_v = QVBoxLayout(root)
        root_v.setContentsMargins(0, 0, 0, 0)
        root_v.setSpacing(0)

        # 1. Authentic Modo Top Layout Switcher Strip
        layout_bar = QFrame(root)
        layout_bar.setObjectName("ModoLayoutBar")
        lb_lay = QHBoxLayout(layout_bar)
        lb_lay.setContentsMargins(4, 0, 6, 0)
        lb_lay.setSpacing(1)

        self._layout_group = QButtonGroup(self)
        self._layout_group.setExclusive(True)
        for idx, (lid, label, target_tool_tab) in enumerate(MODO_LAYOUT_TABS):
            b = QToolButton(layout_bar)
            b.setObjectName("LayoutTabBtn")
            b.setText(label)
            b.setCheckable(True)
            b.setChecked(idx == 0)
            b.clicked.connect(
                lambda _=False, layout_id=lid, tab=target_tool_tab: self._switch_modo_layout(layout_id, tab)
            )
            self._layout_group.addButton(b)
            lb_lay.addWidget(b)

        lb_lay.addStretch()
        btn_prefs = QToolButton(layout_bar)
        btn_prefs.setObjectName("LayoutTabBtn")
        btn_prefs.setText("Preferences")
        btn_prefs.clicked.connect(lambda: self.open_preferences(PreferencesDialog.PAGE_GPU))
        lb_lay.addWidget(btn_prefs)

        btn_palette = QToolButton(layout_bar)
        btn_palette.setObjectName("LayoutTabBtn")
        btn_palette.setText("Commands (Ctrl+Shift+P)")
        btn_palette.clicked.connect(self._open_command_palette)
        lb_lay.addWidget(btn_palette)

        root_v.addWidget(layout_bar)

        # 2. Iconic Modo Modes Bar directly beneath Layout Switcher
        root_v.addWidget(self._build_modo_modes_bar())

        # 3. Main Horizontal Splitter: [Left Modo Tools | Center Viewports + Console | Right Docks]
        self._h_splitter = QSplitter(Qt.Orientation.Horizontal, root)

        self._left_dock = self._build_left_modo_tool_dock()
        self._center_area = self._build_center_viewport_and_console()
        self._right_dock = self._build_right_modo_docks()

        self._h_splitter.addWidget(self._left_dock)
        self._h_splitter.addWidget(self._center_area)
        self._h_splitter.addWidget(self._right_dock)
        self._h_splitter.setStretchFactor(0, 0)
        self._h_splitter.setStretchFactor(1, 1)
        self._h_splitter.setStretchFactor(2, 0)
        self._h_splitter.setSizes([272, 908, 280])

        root_v.addWidget(self._h_splitter, 1)
        self.setCentralWidget(root)

    # ------------------------------------------------------------------
    # Left Dock: Equal-Width 10-Tab Rail + Grouped Toolset Palette + Tool Properties
    # ------------------------------------------------------------------
    def _build_left_modo_tool_dock(self) -> QWidget:
        dock = QFrame()
        dock.setObjectName("PanelSurface")
        dock.setMinimumWidth(244)
        dock.setMaximumWidth(330)
        outer = QVBoxLayout(dock)
        outer.setContentsMargins(0, 0, 0, 0)
        outer.setSpacing(0)

        v_split = QSplitter(Qt.Orientation.Vertical, dock)

        # Top Half: [Equal-width Vertical Tab Rail | Stacked Grouped Tool Palettes]
        top_box = QWidget()
        top_h = QHBoxLayout(top_box)
        top_h.setContentsMargins(0, 0, 0, 0)
        top_h.setSpacing(0)

        rail = QFrame(top_box)
        rail.setObjectName("ModoToolRail")
        rail.setFixedWidth(82)
        rail_lay = QVBoxLayout(rail)
        rail_lay.setContentsMargins(0, 0, 0, 0)
        rail_lay.setSpacing(0)

        self._rail_group = QButtonGroup(self)
        self._rail_group.setExclusive(True)
        self._rail_tab_index: dict[str, int] = {}
        self._tool_pages = QStackedWidget(top_box)

        for idx, (tab_name, specs) in enumerate(MODO_TOOL_TABS):
            self._rail_tab_index[tab_name] = idx
            rbtn = QToolButton(rail)
            rbtn.setObjectName("ModoRailTab")
            rbtn.setText(tab_name)
            rbtn.setCheckable(True)
            rbtn.setChecked(idx == 0)
            # Requirement #1: Equal-width buttons extending edge-to-edge across the left bar
            rbtn.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
            rbtn.clicked.connect(lambda _=False, i=idx: self._tool_pages.setCurrentIndex(i))
            self._rail_group.addButton(rbtn, idx)
            self._rail_buttons.append(rbtn)
            rail_lay.addWidget(rbtn)

            self._tool_pages.addWidget(self._build_tool_palette_page(tab_name, specs))

        rail_lay.addStretch()
        top_h.addWidget(rail)
        top_h.addWidget(self._tool_pages, 1)

        # Bottom Half: Dynamic Modo Tool Properties Panel
        props_frame = QFrame()
        props_lay = QVBoxLayout(props_frame)
        props_lay.setContentsMargins(0, 0, 0, 0)
        props_lay.setSpacing(0)

        hdr_row = QHBoxLayout()
        hdr_row.setContentsMargins(6, 2, 4, 2)
        self._tool_props_hdr = QLabel("TOOL PROPERTIES")
        self._tool_props_hdr.setObjectName("SubHeader")
        self._drop_tool_btn = QPushButton("Drop")
        self._drop_tool_btn.setObjectName("DropToolBtn")
        self._drop_tool_btn.setToolTip("Drop Active Tool (Space)")
        self._drop_tool_btn.clicked.connect(self._drop_active_tool)
        hdr_row.addWidget(self._tool_props_hdr, 1)
        hdr_row.addWidget(self._drop_tool_btn)

        hdr_wrap = QFrame()
        hdr_wrap.setObjectName("PanelHeaderBar")
        hdr_wrap.setLayout(hdr_row)
        props_lay.addWidget(hdr_wrap)

        self._tool_props_scroll = QScrollArea()
        self._tool_props_scroll.setWidgetResizable(True)
        self._tool_props_scroll.setFrameShape(QFrame.Shape.NoFrame)
        self._tool_props_scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        self._tool_props_body = QWidget()
        self._tool_props_v = QVBoxLayout(self._tool_props_body)
        self._tool_props_v.setContentsMargins(6, 5, 6, 6)
        self._tool_props_v.setSpacing(4)
        self._tool_props_scroll.setWidget(self._tool_props_body)
        props_lay.addWidget(self._tool_props_scroll, 1)

        v_split.addWidget(top_box)
        v_split.addWidget(props_frame)
        v_split.setSizes([470, 300])

        outer.addWidget(v_split)
        return dock

    def _build_tool_palette_page(self, tab_name: str, specs: list[ModoToolSpec]) -> QWidget:
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)

        page = QWidget()
        lay = QVBoxLayout(page)
        lay.setContentsMargins(5, 4, 5, 6)
        lay.setSpacing(6)

        # Group specs by section preserving order — wrap each toolset in a visible QGroupBox boundary
        sections: dict[str, list[ModoToolSpec]] = {}
        for s in specs:
            sections.setdefault(s.section, []).append(s)

        for sec_name, sec_specs in sections.items():
            # Escape '&' as '&&' so Qt renders literal '&' instead of a mnemonic underline
            box = QGroupBox(sec_name.replace("&", "&&"))
            box.setObjectName("ToolsetBox")
            grid = QGridLayout(box)
            grid.setContentsMargins(4, 6, 4, 4)
            grid.setHorizontalSpacing(3)
            grid.setVerticalSpacing(3)

            for i, spec in enumerate(sec_specs):
                btn = QPushButton(spec.label)
                btn.setObjectName("ToolBtn")
                btn.setCheckable(True)
                btn.setProperty("live", "true" if spec.implemented else "false")
                btn.setProperty("planned", "false" if spec.implemented else "true")
                status_tag = "Live (C++20)" if spec.implemented else f"Planned — {spec.phase}"
                sc = f" [{spec.shortcut}]" if spec.shortcut else ""
                btn.setToolTip(f"{spec.label}{sc} — {status_tag}\n{spec.description}")
                btn.clicked.connect(lambda _=False, sp=spec: self._activate_modo_tool(sp))
                self._tool_buttons[spec.id] = btn
                grid.addWidget(btn, i // 2, i % 2)

            lay.addWidget(box)

        if tab_name == "Basic":
            qbox = QGroupBox("Quick Edit (Live)")
            qbox.setObjectName("ToolsetBox")
            qgrid = QGridLayout(qbox)
            qgrid.setContentsMargins(4, 6, 4, 4)
            qgrid.setHorizontalSpacing(3)
            qgrid.setVerticalSpacing(3)
            for idx, (txt, cb) in enumerate([
                ("+Y Nudge", lambda: self._nudge(0.0, 0.20, 0.0)),
                ("-Y Nudge", lambda: self._nudge(0.0, -0.20, 0.0)),
                ("+X Nudge", lambda: self._nudge(0.20, 0.0, 0.0)),
                ("Clear Sel", self._clear_selection),
                ("Undo", self._do_undo),
                ("Redo", self._do_redo),
            ]):
                b = QPushButton(txt)
                b.setObjectName("ToolBtn")
                b.setProperty("live", "true")
                b.clicked.connect(cb)
                qgrid.addWidget(b, idx // 2, idx % 2)
            lay.addWidget(qbox)

        lay.addStretch()
        scroll.setWidget(page)
        return scroll

    def _show_tool_properties(self, spec: ModoToolSpec | None) -> None:
        while self._tool_props_v.count():
            item = self._tool_props_v.takeAt(0)
            w = item.widget()
            if w is not None:
                w.deleteLater()

        if spec is None:
            self._tool_props_hdr.setText("TOOL PROPERTIES — FALLOFF")
            info = QLabel("No active tool. Select any tool above or press Space to drop.")
            info.setWordWrap(True)
            info.setObjectName("HintLabel")
            self._tool_props_v.addWidget(info)
        else:
            badge = "LIVE" if spec.implemented else spec.phase
            self._tool_props_hdr.setText(f"{spec.label.upper()}  [{badge}]")
            desc = QLabel(spec.description)
            desc.setWordWrap(True)
            desc.setObjectName("HintLabel")
            self._tool_props_v.addWidget(desc)

            if spec.params:
                pform = QFormLayout()
                pform.setContentsMargins(0, 3, 0, 3)
                pform.setSpacing(3)
                for p in spec.params:
                    val = QLineEdit(f"{p.default} {p.unit}".strip())
                    val.setReadOnly(not spec.implemented)
                    pform.addRow(f"{p.name}:", val)
                wrap = QWidget()
                wrap.setLayout(pform)
                self._tool_props_v.addWidget(wrap)

            if not spec.implemented:
                note = QLabel(f"Scheduled for {spec.phase} — see ROADMAP.md")
                note.setWordWrap(True)
                note.setStyleSheet("color: #f0a452; font-size: 10px;")
                self._tool_props_v.addWidget(note)

        fbox = QGroupBox("Falloff / Exposure")
        fform = QFormLayout(fbox)
        fform.setContentsMargins(4, 5, 4, 4)
        fform.setSpacing(3)

        self._radius_spin = QDoubleSpinBox()
        self._radius_spin.setRange(0.2, 6.0)
        self._radius_spin.setSingleStep(0.1)
        self._radius_spin.setValue(1.4)
        self._radius_spin.valueChanged.connect(self._on_falloff_changed)
        fform.addRow("Falloff Rad:", self._radius_spin)

        self._exposure_slider = QSlider(Qt.Orientation.Horizontal)
        self._exposure_slider.setRange(25, 250)
        self._exposure_slider.setValue(int(round(self._settings.exposure * 100)))
        self._exposure_slider.valueChanged.connect(self._apply_render_flags)
        fform.addRow("Exposure:", self._exposure_slider)

        self._tool_props_v.addWidget(fbox)
        self._tool_props_v.addStretch()

    # ------------------------------------------------------------------
    # Center: Single / Dual / Quad Multi-Viewport Area + Show/Hide Console Drawer
    # ------------------------------------------------------------------
    def _build_center_viewport_and_console(self) -> QWidget:
        self._center_v_split = QSplitter(Qt.Orientation.Vertical)

        # 2x2 Viewport Splitter Container (Single / Dual / Quad)
        self._vp_v_split = QSplitter(Qt.Orientation.Vertical)
        self._vp_top_split = QSplitter(Qt.Orientation.Horizontal)
        self._vp_bot_split = QSplitter(Qt.Orientation.Horizontal)

        pane_defaults = [
            (0, "perspective", "pbr"),
            (1, "top", "shaded_wire"),
            (2, "front", "shaded_wire"),
            (3, "right", "shaded_wire"),
        ]
        for pid, view_key, shading_key in pane_defaults:
            pane = ViewportPane(
                self._session,
                pane_id=pid,
                initial_view=view_key,
                initial_shading=shading_key,
            )
            pane.activated.connect(self._set_active_pane)
            pane.maximize_requested.connect(self._toggle_maximize_pane)
            pane.shading_changed.connect(
                lambda p, m: self._log(f"Viewport {p + 1} shading: {m}")
            )
            pane.view_changed.connect(
                lambda p, v: self._log(f"Viewport {p + 1} view: {v.capitalize()}")
            )
            pane.canvas.stats_updated.connect(self._on_stats_updated)
            pane.canvas.pick_completed.connect(self._on_pick_completed)
            pane.canvas.files_dropped.connect(self._on_files_dropped)
            self._viewport_panes.append(pane)

        self._vp_top_split.addWidget(self._viewport_panes[0])
        self._vp_top_split.addWidget(self._viewport_panes[1])
        self._vp_bot_split.addWidget(self._viewport_panes[2])
        self._vp_bot_split.addWidget(self._viewport_panes[3])

        self._vp_v_split.addWidget(self._vp_top_split)
        self._vp_v_split.addWidget(self._vp_bot_split)
        self._vp_v_split.setSizes([500, 500])

        # Bottom Modo Command History / Python Script Console Drawer
        self._bottom_drawer = self._build_command_history_drawer()

        self._center_v_split.addWidget(self._vp_v_split)
        self._center_v_split.addWidget(self._bottom_drawer)
        self._center_v_split.setStretchFactor(0, 6)
        self._center_v_split.setStretchFactor(1, 1)
        self._center_v_split.setSizes([690, 115])
        return self._center_v_split

    def _build_command_history_drawer(self) -> QTabWidget:
        tabs = QTabWidget()
        tabs.setMinimumHeight(76)

        self._output_log = QPlainTextEdit()
        self._output_log.setReadOnly(True)

        self._repl_page = QWidget()
        repl_lay = QVBoxLayout(self._repl_page)
        repl_lay.setContentsMargins(4, 3, 4, 3)
        repl_lay.setSpacing(3)

        self._repl_out = QPlainTextEdit()
        self._repl_out.setReadOnly(True)
        self._repl_out.appendPlainText("# MatCAD Python TD-SDK Console (globals: session, window, viewport)")
        repl_lay.addWidget(self._repl_out, 1)

        in_row = QHBoxLayout()
        in_row.setSpacing(4)
        self._repl_input = QLineEdit()
        self._repl_input.setPlaceholderText(">>> session.add_primitive('torus'); window.refresh_all()")
        self._repl_input.returnPressed.connect(self._exec_python_repl)
        run_b = QPushButton("Run")
        run_b.clicked.connect(self._exec_python_repl)
        in_row.addWidget(self._repl_input, 1)
        in_row.addWidget(run_b)
        repl_lay.addLayout(in_row)

        tabs.addTab(self._output_log, "Command History")
        tabs.addTab(self._repl_page, "Python Script")
        return tabs

    def _sync_console_drawer(self) -> None:
        """Shows/hides Command History and Python Script tabs independently."""
        tabs = self._bottom_drawer
        tabs.blockSignals(True)
        while tabs.count() > 0:
            tabs.removeTab(0)

        if self._show_cmd_history:
            tabs.addTab(self._output_log, "Command History")
            self._output_log.show()
        else:
            self._output_log.hide()

        if self._show_python_script:
            tabs.addTab(self._repl_page, "Python Script")
            self._repl_page.show()
        else:
            self._repl_page.hide()

        tabs.blockSignals(False)
        any_vis = self._show_cmd_history or self._show_python_script
        tabs.setVisible(any_vis)

        # Keep menu actions and status bar pills synchronized
        for w, val in [
            (self._act_show_cmd, self._show_cmd_history),
            (self._act_show_py, self._show_python_script),
            (getattr(self, "_btn_toggle_cmd", None), self._show_cmd_history),
            (getattr(self, "_btn_toggle_py", None), self._show_python_script),
        ]:
            if w is not None:
                w.blockSignals(True)
                w.setChecked(val)
                w.blockSignals(False)

        self.request_render_all()

    def _set_cmd_history_visible(self, visible: bool) -> None:
        self._show_cmd_history = bool(visible)
        self._sync_console_drawer()

    def _set_python_script_visible(self, visible: bool) -> None:
        self._show_python_script = bool(visible)
        self._sync_console_drawer()

    # ------------------------------------------------------------------
    # Multi-Viewport Layout Switching (Single / Dual / Quad / Maximize)
    # ------------------------------------------------------------------
    def _set_active_pane(self, pane_id: int) -> None:
        self._active_pane_id = max(0, min(3, int(pane_id)))
        for pane in self._viewport_panes:
            pane.set_active(pane.pane_id == self._active_pane_id)

    def _set_viewport_layout(self, mode: str) -> None:
        mode = mode.lower()
        if mode not in ("single", "dual", "quad"):
            mode = "single"
        self._viewport_layout_mode = mode

        if mode in self._vp_layout_btns:
            self._vp_layout_btns[mode].blockSignals(True)
            self._vp_layout_btns[mode].setChecked(True)
            self._vp_layout_btns[mode].blockSignals(False)

        p0, p1, p2, p3 = self._viewport_panes
        if mode == "single":
            # Show whichever pane is currently active (default pane 0)
            act = self._active_pane_id
            top_vis = act in (0, 1)
            bot_vis = act in (2, 3)
            self._vp_top_split.setVisible(top_vis)
            self._vp_bot_split.setVisible(bot_vis)
            p0.setVisible(act == 0)
            p1.setVisible(act == 1)
            p2.setVisible(act == 2)
            p3.setVisible(act == 3)
        elif mode == "dual":
            self._vp_top_split.setVisible(True)
            self._vp_bot_split.setVisible(False)
            p0.setVisible(True)
            p1.setVisible(True)
            p2.setVisible(False)
            p3.setVisible(False)
            self._vp_top_split.setSizes([500, 500])
            if self._active_pane_id > 1:
                self._set_active_pane(0)
        else:  # quad
            self._vp_top_split.setVisible(True)
            self._vp_bot_split.setVisible(True)
            p0.setVisible(True)
            p1.setVisible(True)
            p2.setVisible(True)
            p3.setVisible(True)
            self._vp_top_split.setSizes([500, 500])
            self._vp_bot_split.setSizes([500, 500])
            self._vp_v_split.setSizes([500, 500])

        compact = mode != "single"
        for p in self._viewport_panes:
            p.canvas.set_compact_hud(compact)

        self.request_render_all()

    def _toggle_maximize_pane(self, pane_id: int) -> None:
        self._set_active_pane(pane_id)
        if self._viewport_layout_mode == "single":
            target = self._pre_max_layout if self._pre_max_layout in ("dual", "quad") else "quad"
            self._set_viewport_layout(target)
        else:
            self._pre_max_layout = self._viewport_layout_mode
            self._set_viewport_layout("single")

    # ------------------------------------------------------------------
    # Right Dock (Authentic Modo Vertical Split)
    # ------------------------------------------------------------------
    def _build_right_modo_docks(self) -> QWidget:
        v_split = QSplitter(Qt.Orientation.Vertical)
        v_split.setMinimumWidth(250)
        v_split.setMaximumWidth(360)

        self._right_top_tabs = QTabWidget()
        self._right_top_tabs.addTab(self._build_items_tab(), "Items")
        self._right_top_tabs.addTab(self._build_shader_tree_tab(), "Shader Tree")
        self._right_top_tabs.addTab(self._build_io_tab(), "I/O")

        self._right_bot_tabs = QTabWidget()
        self._right_bot_tabs.addTab(self._build_properties_tab(), "Properties")
        self._right_bot_tabs.addTab(self._build_tool_pipe_tab(), "Tool Pipe")
        self._right_bot_tabs.addTab(self._build_lists_tab(), "Lists")

        v_split.addWidget(self._right_top_tabs)
        v_split.addWidget(self._right_bot_tabs)
        v_split.setSizes([380, 420])
        return v_split

    def _build_items_tab(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(4, 4, 4, 4)
        lay.setSpacing(4)

        self._item_filter = QLineEdit()
        self._item_filter.setPlaceholderText("Filter Items...")
        self._item_filter.textChanged.connect(self._refresh_item_list)
        lay.addWidget(self._item_filter)

        self._item_tree = QTreeWidget()
        self._item_tree.setHeaderLabels(["Item", "Tris"])
        self._item_tree.setAlternatingRowColors(True)
        self._item_tree.setRootIsDecorated(False)
        self._item_tree.setColumnWidth(0, 165)
        self._item_tree.itemClicked.connect(self._on_item_clicked)
        self._item_tree.itemDoubleClicked.connect(lambda *_: self._frame_selected())
        self._item_tree.itemChanged.connect(self._on_item_changed)
        lay.addWidget(self._item_tree, 1)
        return w

    def _build_shader_tree_tab(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(4, 4, 4, 4)
        lay.setSpacing(4)

        self._shader_tree = QTreeWidget()
        self._shader_tree.setHeaderLabels(["Render / Material Layer", "Type"])
        self._shader_tree.setAlternatingRowColors(True)
        self._shader_tree.setColumnWidth(0, 160)
        lay.addWidget(self._shader_tree, 1)

        pbox = QGroupBox("Maya + Modo Shader Presets")
        pgrid = QGridLayout(pbox)
        pgrid.setContentsMargins(4, 5, 4, 4)
        pgrid.setSpacing(3)
        for idx, (key, (title, _, _, _)) in enumerate(SHADER_PRESETS.items()):
            b = QPushButton(title)
            b.clicked.connect(lambda _=False, k=key: self._apply_shader_preset(k))
            pgrid.addWidget(b, idx // 2, idx % 2)
        lay.addWidget(pbox)
        return w

    def _build_io_tab(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(6, 6, 6, 6)
        lay.setSpacing(5)

        b_imp = QPushButton("Import OBJ / STL / glTF / GLB...")
        b_imp.clicked.connect(self._open_import_dialog)
        lay.addWidget(b_imp)

        for fmt, label in [
            ("obj", "Export Selected as .OBJ (N-gon)"),
            ("stl", "Export Selected as Binary .STL"),
            ("glb", "Export Selected as Binary .GLB"),
        ]:
            b = QPushButton(label)
            b.clicked.connect(lambda _=False, f=fmt: self._open_export_dialog(f))
            lay.addWidget(b)

        hint = QLabel("Async C++ background worker keeps viewport responsive. Drag & drop mesh files onto any viewport.")
        hint.setWordWrap(True)
        hint.setObjectName("HintLabel")
        lay.addWidget(hint)
        lay.addStretch()
        return w

    def _build_properties_tab(self) -> QWidget:
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)

        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(5, 5, 5, 6)
        lay.setSpacing(5)

        tbox = QGroupBox("Transform (Item)")
        tform = QFormLayout(tbox)
        tform.setContentsMargins(4, 5, 4, 4)
        tform.setSpacing(3)

        self._item_name_lbl = QLabel("(none)")
        self._item_name_lbl.setStyleSheet("color: #f0821e; font-weight: 700;")
        tform.addRow("Item:", self._item_name_lbl)

        self._pos_spins: list[QDoubleSpinBox] = []
        prow = QHBoxLayout()
        prow.setSpacing(2)
        for axis in ("X", "Y", "Z"):
            sp = QDoubleSpinBox()
            sp.setButtonSymbols(QDoubleSpinBox.ButtonSymbols.NoButtons)
            sp.setRange(-1000.0, 1000.0)
            sp.setSingleStep(0.1)
            sp.setDecimals(2)
            sp.setPrefix(f"{axis} ")
            sp.setMinimumWidth(56)
            sp.valueChanged.connect(self._apply_transform_from_ui)
            self._pos_spins.append(sp)
            prow.addWidget(sp)
        tform.addRow("Position:", prow)

        self._scale_spins: list[QDoubleSpinBox] = []
        srow = QHBoxLayout()
        srow.setSpacing(2)
        for axis in ("X", "Y", "Z"):
            sp = QDoubleSpinBox()
            sp.setButtonSymbols(QDoubleSpinBox.ButtonSymbols.NoButtons)
            sp.setRange(0.05, 100.0)
            sp.setSingleStep(0.1)
            sp.setDecimals(2)
            sp.setValue(1.0)
            sp.setPrefix(f"{axis} ")
            sp.setMinimumWidth(56)
            sp.valueChanged.connect(self._apply_transform_from_ui)
            self._scale_spins.append(sp)
            srow.addWidget(sp)
        tform.addRow("Scale:", srow)

        self._mesh_stats_lbl = QLabel("0v / 0e / 0f / 0 tris")
        self._mesh_stats_lbl.setObjectName("HintLabel")
        tform.addRow("Mesh:", self._mesh_stats_lbl)
        lay.addWidget(tbox)

        mbox = QGroupBox("Material Ref (PBR)")
        mform = QFormLayout(mbox)
        mform.setContentsMargins(4, 5, 4, 4)
        mform.setSpacing(4)

        self._color_btn = QPushButton("Diffuse / Albedo")
        self._color_btn.clicked.connect(self._pick_material_color)
        mform.addRow("Color:", self._color_btn)

        self._metallic_slider = QSlider(Qt.Orientation.Horizontal)
        self._metallic_slider.setRange(0, 100)
        self._metallic_slider.valueChanged.connect(self._apply_material_from_ui)
        mform.addRow("Metallic:", self._metallic_slider)

        self._roughness_slider = QSlider(Qt.Orientation.Horizontal)
        self._roughness_slider.setRange(4, 100)
        self._roughness_slider.valueChanged.connect(self._apply_material_from_ui)
        mform.addRow("Roughness:", self._roughness_slider)
        lay.addWidget(mbox)

        lay.addStretch()
        scroll.setWidget(w)
        return scroll

    def _build_tool_pipe_tab(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(4, 4, 4, 4)
        lay.setSpacing(4)

        self._pipe_table = QTableWidget(7, 2)
        self._pipe_table.setHorizontalHeaderLabels(["Tool Pipe Stage", "Active Preset"])
        self._pipe_table.verticalHeader().setVisible(False)
        self._pipe_table.horizontalHeader().setSectionResizeMode(0, QHeaderView.ResizeMode.ResizeToContents)
        self._pipe_table.horizontalHeader().setSectionResizeMode(1, QHeaderView.ResizeMode.Stretch)
        self._pipe_table.setEditTriggers(QTableWidget.EditTrigger.NoEditTriggers)
        self._pipe_table.setAlternatingRowColors(True)
        lay.addWidget(self._pipe_table, 1)
        return w

    def _build_lists_tab(self) -> QWidget:
        w = QWidget()
        lay = QVBoxLayout(w)
        lay.setContentsMargins(4, 4, 4, 4)
        tree = QTreeWidget()
        tree.setHeaderLabels(["Maps & Selection Sets", "Info"])
        for grp, child in [
            ("UV Maps", "Texture (Phase 4)"),
            ("Weight Maps", "Subdivision Edge Crease (Phase 2)"),
            ("Vertex Normal Maps", "Auto-Smooth 55° (Live)"),
            ("Selection Sets", "Saved Component Sets (Phase 2)"),
        ]:
            top = QTreeWidgetItem([grp, ""])
            top.addChild(QTreeWidgetItem([child, ""]))
            tree.addTopLevelItem(top)
            top.setExpanded(True)
        lay.addWidget(tree)
        return w

    # ------------------------------------------------------------------
    # Minimal 21px Bottom Status Bar (GPU badge -> Preferences + Cmd History / Python toggles)
    # ------------------------------------------------------------------
    def _build_status_bar(self) -> None:
        sb = QStatusBar(self)
        self.setStatusBar(sb)

        self._status_backend_btn = QPushButton("VULKAN 1.3")
        self._status_backend_btn.setObjectName("BackendBadge")
        self._status_backend_btn.setToolTip("Click to open GPU & Graphics Preferences")
        self._status_backend_btn.clicked.connect(
            lambda: self.open_preferences(PreferencesDialog.PAGE_GPU)
        )
        sb.addWidget(self._status_backend_btn)

        self._status_msg = QLabel("Ready — Modo/Maya Studio")
        sb.addWidget(self._status_msg, 1)

        # Independent Show/Hide toggle pills for Command History & Python Script
        self._btn_toggle_cmd = QToolButton(sb)
        self._btn_toggle_cmd.setObjectName("StatusToggleBtn")
        self._btn_toggle_cmd.setText("Cmd History")
        self._btn_toggle_cmd.setToolTip("Show / Hide Command History (Ctrl+`)")
        self._btn_toggle_cmd.setCheckable(True)
        self._btn_toggle_cmd.setChecked(True)
        self._btn_toggle_cmd.toggled.connect(self._set_cmd_history_visible)
        sb.addPermanentWidget(self._btn_toggle_cmd)

        self._btn_toggle_py = QToolButton(sb)
        self._btn_toggle_py.setObjectName("StatusToggleBtn")
        self._btn_toggle_py.setText("Python")
        self._btn_toggle_py.setToolTip("Show / Hide Python Script Console (Ctrl+Shift+Y)")
        self._btn_toggle_py.setCheckable(True)
        self._btn_toggle_py.setChecked(True)
        self._btn_toggle_py.toggled.connect(self._set_python_script_visible)
        sb.addPermanentWidget(self._btn_toggle_py)

        self._status_sel = QLabel("Sel: 0v / 0e / 0f")
        sb.addPermanentWidget(self._status_sel)

        self._status_grid = QLabel("Grid: Finite 10m")
        sb.addPermanentWidget(self._status_grid)

        self._status_fps = QLabel("60.0 FPS")
        sb.addPermanentWidget(self._status_fps)

    # ------------------------------------------------------------------
    # Preferences Dialog & Live Settings Application
    # ------------------------------------------------------------------
    def open_preferences(self, initial_page: int = 0) -> None:
        dlg = PreferencesDialog(
            settings=self._settings,
            backend_info=self._session.backend_info(),
            on_apply=lambda s: self._apply_settings(s, allow_backend_switch=True),
            initial_page=initial_page,
            parent=self,
        )
        dlg.exec()

    def _apply_settings(self, s: AppSettings, allow_backend_switch: bool = True) -> None:
        prev_backend = self._settings.gpu_backend
        prev_theme = self._settings.ui_theme
        self._settings = s.copy()

        # 1. UI Theme
        if s.ui_theme != prev_theme or not self.styleSheet():
            self.setStyleSheet(get_ui_stylesheet(s.ui_theme))

        # 2. Viewport Background Theme
        _, rgb = VIEWPORT_BG_THEMES.get(s.viewport_bg_theme, VIEWPORT_BG_THEMES["modo_slate"])
        self._session.set_viewport_bg(rgb[0], rgb[1], rgb[2])

        # 3. GPU Backend switch if requested
        if allow_backend_switch and s.gpu_backend != prev_backend:
            self._switch_backend(s.gpu_backend)

        # 4. Grid Settings (Finite vs Infinite + standard dimensions)
        self._session.set_grid_settings(
            s.grid_infinite,
            s.grid_extent,
            s.grid_minor_spacing,
            s.grid_major_spacing,
            s.grid_macro_spacing,
            s.grid_fade_distance,
            s.grid_opacity,
            s.grid_show_axes,
        )
        for pane in self._viewport_panes:
            pane.set_grid_visible(s.show_grid)

        # 5. Render pipeline flags & exposure
        self._session.set_hdr_tonemap(s.hdr_tonemap)
        self._session.set_render_flags(
            s.show_grid,
            s.depth_prepass,
            s.frustum_culling,
            self._btn_heatmap.isChecked() if hasattr(self, "_btn_heatmap") else False,
            s.exposure,
        )
        if hasattr(self, "_exposure_slider"):
            self._exposure_slider.blockSignals(True)
            self._exposure_slider.setValue(int(round(s.exposure * 100)))
            self._exposure_slider.blockSignals(False)

        # 6. High-refresh pacing & input sensitivity across all viewport panes
        interval_ms = 8 if s.high_refresh else 16
        for pane in self._viewport_panes:
            pane.canvas.set_refresh_interval_ms(interval_ms)
            pane.canvas.set_input_sensitivity(s.orbit_sensitivity, s.zoom_sensitivity)

        if hasattr(self, "_status_grid"):
            grid_txt = "Infinite" if s.grid_infinite else f"Finite {s.grid_extent:g}m"
            self._status_grid.setText(f"Grid: {grid_txt}")

        self.request_render_all()

    # ------------------------------------------------------------------
    # Shortcuts & Command Palette
    # ------------------------------------------------------------------
    def _register_shortcuts_and_palette(self) -> None:
        QShortcut(QKeySequence("Escape"), self, self._clear_selection)

        self._commands = [
            PaletteCommand("Preferences", "Open Preferences (GPU / Grid / Themes)...", "Ctrl+,",
                           lambda: self.open_preferences(PreferencesDialog.PAGE_GPU)),
            PaletteCommand("Preferences", "Grid & Workplane Settings (Finite/Infinite)...", "",
                           lambda: self.open_preferences(PreferencesDialog.PAGE_GRID)),
            PaletteCommand("Preferences", "UI & Viewport Themes...", "",
                           lambda: self.open_preferences(PreferencesDialog.PAGE_THEMES)),
            PaletteCommand("View", "Single Viewport", "Ctrl+1", lambda: self._set_viewport_layout("single")),
            PaletteCommand("View", "Dual Viewport", "Ctrl+2", lambda: self._set_viewport_layout("dual")),
            PaletteCommand("View", "Quad Viewport", "Ctrl+4", lambda: self._set_viewport_layout("quad")),
            PaletteCommand("View", "Frame All", "A", self._frame_all),
            PaletteCommand("View", "Frame Selected", "F", self._frame_selected),
            PaletteCommand("View", "Toggle Workplane Grid", "G", self._toggle_grid),
            PaletteCommand("View", "Toggle Falloff Heatmap", "H", self._toggle_heatmap),
            PaletteCommand("View", "Toggle Command History", "Ctrl+`",
                           lambda: self._set_cmd_history_visible(not self._show_cmd_history)),
            PaletteCommand("View", "Toggle Python Script Console", "Ctrl+Shift+Y",
                           lambda: self._set_python_script_visible(not self._show_python_script)),
            PaletteCommand("Shading", "Advanced (PBR)", "", lambda: self._set_shading("pbr")),
            PaletteCommand("Shading", "Default (Modo Clay)", "", lambda: self._set_shading("clay")),
            PaletteCommand("Shading", "Maya Shaded + Wire", "", lambda: self._set_shading("shaded_wire")),
            PaletteCommand("Shading", "Wireframe", "", lambda: self._set_shading("wireframe")),
            PaletteCommand("Preset", "Studio Trio Showcase", "", lambda: self._load_preset("studio")),
            PaletteCommand("Preset", "Starter Unit Cube", "", lambda: self._load_preset("cube")),
            PaletteCommand("Preset", "100x Instanced Grid", "", lambda: self._load_preset("100x")),
            PaletteCommand("Preset", "1M Triangle Stress", "", lambda: self._load_preset("1m")),
            PaletteCommand("Preset", "10M Triangle Stress", "", lambda: self._load_preset("10m")),
            PaletteCommand("Edit", "Drop Active Tool", "Space", self._drop_active_tool),
            PaletteCommand("Edit", "Undo", "Ctrl+Z", self._do_undo),
            PaletteCommand("Edit", "Redo", "Ctrl+Shift+Z", self._do_redo),
            PaletteCommand("File", "Import OBJ / STL / glTF / GLB...", "Ctrl+I", self._open_import_dialog),
        ]
        for spec in all_modo_tools():
            self._commands.append(
                PaletteCommand(
                    f"Tool ({spec.category})",
                    spec.label,
                    spec.shortcut,
                    lambda s=spec: self._activate_modo_tool(s),
                )
            )

    def _open_command_palette(self) -> None:
        dlg = CommandPaletteDialog(self._commands, self)
        pos = self.mapToGlobal(self.rect().topLeft())
        dlg.move(pos.x() + (self.width() - dlg.width()) // 2, pos.y() + 56)
        dlg.exec()

    # ------------------------------------------------------------------
    # Modo Tool Activation & State Sync
    # ------------------------------------------------------------------
    def _activate_modo_tool(self, spec: ModoToolSpec) -> None:
        for tid, btn in self._tool_buttons.items():
            btn.blockSignals(True)
            btn.setChecked(tid == spec.id)
            btn.blockSignals(False)

        self._active_tool = spec
        lbl = spec.label if spec.implemented else f"{spec.label} ({spec.phase})"
        for p in self._viewport_panes:
            p.canvas.set_active_tool_label(lbl)
        self._show_tool_properties(spec)
        self._refresh_tool_pipe_table()

        if spec.id == "prim.cube":
            self._add_primitive("cube")
        elif spec.id == "prim.sphere":
            self._add_primitive("sphere")
        elif spec.id == "prim.torus":
            self._add_primitive("torus")
        elif spec.id == "prim.cylinder":
            self._add_primitive("cylinder")
        elif spec.id == "prim.plane":
            self._add_primitive("plane")
        elif spec.id == "xform.move":
            self._log("Tool 'Move (W)' active — use Quick Edit +Y/-Y/+X or Channel Box Translate")
        elif spec.id == "snap.wp_reset":
            self._log("Workplane reset to World XZ")
        else:
            self._log(f"Selected '{spec.label}' ({spec.category}) — UI placement ready ({spec.phase})")

    def _drop_active_tool(self) -> None:
        for btn in self._tool_buttons.values():
            btn.blockSignals(True)
            btn.setChecked(False)
            btn.blockSignals(False)
        self._active_tool = None
        for p in self._viewport_panes:
            p.canvas.set_active_tool_label("None (Select)")
        self._show_tool_properties(None)
        self._refresh_tool_pipe_table()
        self._log("Dropped active tool (Space)")

    def _switch_modo_layout(self, layout_id: str, tool_tab: str) -> None:
        if tool_tab in self._rail_tab_index:
            idx = self._rail_tab_index[tool_tab]
            self._tool_pages.setCurrentIndex(idx)
            btn = self._rail_group.button(idx)
            if btn:
                btn.setChecked(True)
        if layout_id in ("shading", "render"):
            self._right_top_tabs.setCurrentIndex(1)
        else:
            self._right_top_tabs.setCurrentIndex(0)
        self._log(f"Workspace layout: {layout_id.capitalize()}")

    def refresh_all(self) -> None:
        self._refresh_item_list()
        self._refresh_shader_tree()
        self._refresh_properties()
        self._refresh_tool_pipe_table()
        self.request_render_all()

    def _log(self, msg: str) -> None:
        ts = datetime.datetime.now().strftime("%H:%M:%S")
        self._output_log.appendPlainText(f"[{ts}] {msg}")
        self._status_msg.setText(msg)

    def _toggle_left_dock(self) -> None:
        self._left_dock.setVisible(not self._left_dock.isVisible())

    def _refresh_backend_ui(self) -> None:
        info = self._session.backend_info()
        b_name = info.get("backend_name", "Vulkan")
        api_ver = info.get("api_version", "")
        badge = f"{b_name.upper()} {api_ver}"
        self._status_backend_btn.setText(badge)

    def _switch_backend(self, backend_key: str) -> None:
        try:
            self._session.switch_backend(backend_key)
            self._refresh_backend_ui()
            self.request_render_all()
            info = self._session.backend_info()
            self._log(f"Switched GPU backend to {info['backend_name']} ({info['adapter_name']})")
        except Exception as exc:
            self._refresh_backend_ui()
            self._log(f"Backend notice: {exc}")
            QMessageBox.information(self, "Graphics Backend", str(exc))

    def _set_shading(self, mode: str) -> None:
        self._viewport_panes[self._active_pane_id].set_shading(mode, emit=False)
        self._log(f"Viewport {self._active_pane_id + 1} shading: {mode}")

    def _apply_shader_preset(self, key: str) -> None:
        sel_id = self._session.selected_item_id()
        if sel_id is None or key not in SHADER_PRESETS:
            return
        title, rgb, metallic, roughness = SHADER_PRESETS[key]
        self._session.set_item_material(sel_id, rgb[0], rgb[1], rgb[2], metallic, roughness)
        self._refresh_properties()
        self._refresh_shader_tree()
        self.request_render_all()
        self._log(f"Applied shader preset '{title}' to active item")

    def _load_preset(self, preset_id: str) -> None:
        self._session.load_preset(preset_id)
        idx = self._preset_combo.findData(preset_id)
        if idx >= 0:
            self._preset_combo.blockSignals(True)
            self._preset_combo.setCurrentIndex(idx)
            self._preset_combo.blockSignals(False)
        # Re-apply default pane views/shading combos after C++ reset_panes
        for pane in self._viewport_panes:
            pane.set_view(self._session.get_pane_view(pane.pane_id), emit=False)
            pane.set_shading(self._session.get_pane_shading(pane.pane_id), emit=False)
        self.refresh_all()
        self._log(f"Loaded preset '{preset_id}' ({len(self._session.list_items())} items)")

    def _add_primitive(self, kind: str) -> None:
        self._session.add_primitive(kind)
        self.refresh_all()
        self._log(f"Created primitive: {kind}")

    def _frame_all(self) -> None:
        self._viewport_panes[self._active_pane_id].frame_all()

    def _frame_selected(self) -> None:
        self._viewport_panes[self._active_pane_id].frame_selected()

    def _toggle_grid(self) -> None:
        cur = self._session.get_pane_grid(self._active_pane_id)
        self._viewport_panes[self._active_pane_id].set_grid_visible(not cur)

    def _toggle_heatmap(self) -> None:
        self._btn_heatmap.setChecked(not self._btn_heatmap.isChecked())

    def _apply_render_flags(self, *_args) -> None:
        exposure = self._exposure_slider.value() / 100.0 if hasattr(self, "_exposure_slider") else self._settings.exposure
        self._settings.exposure = exposure
        self._session.set_render_flags(
            self._session.get_pane_grid(0),
            self._settings.depth_prepass,
            self._settings.frustum_culling,
            self._btn_heatmap.isChecked(),
            exposure,
        )
        self.request_render_all()

    def _set_selection_mode(self, mode: str) -> None:
        self._current_sel_mode = mode
        self._session.set_selection_mode(mode)
        if mode in self._mode_btns:
            self._mode_btns[mode].setChecked(True)
        self._refresh_tool_pipe_table()
        self.request_render_all()

    def _on_action_center_changed(self, idx: int) -> None:
        self._current_action_center = self._ac_combo.itemText(idx)
        self._session.set_action_center(self._ac_combo.itemData(idx))
        self._refresh_tool_pipe_table()

    def _on_falloff_changed(self, *_args) -> None:
        self._current_falloff = self._falloff_combo.currentText()
        kind = self._falloff_combo.currentData() or "radial"
        rad = float(self._radius_spin.value()) if hasattr(self, "_radius_spin") else 1.4
        self._session.set_falloff(kind, rad)
        self._refresh_tool_pipe_table()
        self.request_render_all()

    def _on_symmetry_changed(self, idx: int) -> None:
        self._current_symmetry = self._sym_combo.itemText(idx)
        self._refresh_tool_pipe_table()

    def _clear_selection(self) -> None:
        self._session.clear_component_selection()
        self._update_sel_labels()
        self.request_render_all()

    def _nudge(self, dx: float, dy: float, dz: float) -> None:
        if self._session.nudge_selection(dx, dy, dz):
            self.request_render_all()
            self._log(f"Move delta ({dx:+.2f}, {dy:+.2f}, {dz:+.2f}) — VRAM staging DMA dirty-chunk sync")

    def _do_undo(self) -> None:
        if self._session.undo():
            self.request_render_all()
            self._log(f"Undo (stack={self._session.undo_depth()})")

    def _do_redo(self) -> None:
        if self._session.redo():
            self.request_render_all()
            self._log(f"Redo (stack={self._session.undo_depth()})")

    def _update_sel_labels(self) -> None:
        c = self._session.selection_counts()
        self._status_sel.setText(f"Sel: {c['vertices']}v / {c['edges']}e / {c['faces']}f")

    def _refresh_item_list(self) -> None:
        self._syncing_ui = True
        self._item_tree.clear()
        filt = self._item_filter.text().strip().lower()
        items = self._session.list_items()
        shown = 0
        for item in items:
            if filt and filt not in item["name"].lower():
                continue
            if shown >= 200:
                more = QTreeWidgetItem([f"... ({len(items) - shown} more)", ""])
                more.setFlags(Qt.ItemFlag.NoItemFlags)
                self._item_tree.addTopLevelItem(more)
                break
            row = QTreeWidgetItem([item["name"], f"{item['tris']:,}"])
            row.setData(0, Qt.ItemDataRole.UserRole, int(item["id"]))
            row.setFlags(row.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            row.setCheckState(0, Qt.CheckState.Checked if item["visible"] else Qt.CheckState.Unchecked)
            self._item_tree.addTopLevelItem(row)
            if item["selected"]:
                row.setSelected(True)
            shown += 1
        self._syncing_ui = False

    def _refresh_shader_tree(self) -> None:
        self._shader_tree.clear()
        root_render = QTreeWidgetItem(["Render", "Scene"])
        root_render.addChild(QTreeWidgetItem(["ACES Filmic Tonemap", "Final Color Output"]))
        root_render.addChild(QTreeWidgetItem(["Base Shader", "Forward PBR / Clay"]))
        items = self._session.list_items()
        for item in items[:24]:
            m_lbl = f"M={item.get('metallic', 0.0):.2f} R={item.get('roughness', 0.4):.2f}"
            root_render.addChild(QTreeWidgetItem([f"Mat: {item['name']}", m_lbl]))
        root_render.addChild(QTreeWidgetItem(["Studio Environment", "Hemisphere + Key"]))
        self._shader_tree.addTopLevelItem(root_render)
        root_render.setExpanded(True)

    def _refresh_tool_pipe_table(self) -> None:
        rows = [
            ("Selection Mode", self._current_sel_mode.capitalize()),
            ("Action Center", self._current_action_center),
            ("Action Axis", "Auto (Workplane)"),
            ("Falloff", self._current_falloff),
            ("Symmetry", self._current_symmetry),
            ("Workplane", "World XZ"),
            ("Active Tool", self._active_tool.label if self._active_tool else "(None)"),
        ]
        for r, (stage, val) in enumerate(rows):
            self._pipe_table.setItem(r, 0, QTableWidgetItem(stage))
            self._pipe_table.setItem(r, 1, QTableWidgetItem(val))
            self._pipe_table.setRowHeight(r, 20)

    def _on_item_clicked(self, item: QTreeWidgetItem, _col: int) -> None:
        raw_id = item.data(0, Qt.ItemDataRole.UserRole)
        if raw_id is not None:
            self._session.select_item(int(raw_id))
            self._refresh_properties()
            self._update_sel_labels()
            self.request_render_all()

    def _on_item_changed(self, item: QTreeWidgetItem, col: int) -> None:
        if self._syncing_ui or col != 0:
            return
        raw_id = item.data(0, Qt.ItemDataRole.UserRole)
        if raw_id is not None:
            self._session.set_item_visible(int(raw_id), item.checkState(0) == Qt.CheckState.Checked)
            self.request_render_all()

    def _refresh_properties(self) -> None:
        self._syncing_ui = True
        sel_id = self._session.selected_item_id()
        active = None
        if sel_id is not None:
            for it in self._session.list_items():
                if it["id"] == sel_id:
                    active = it
                    break
        if active:
            self._item_name_lbl.setText(active["name"])
            for i, sp in enumerate(self._pos_spins):
                sp.setValue(float(active["position"][i]))
            for i, sp in enumerate(self._scale_spins):
                sp.setValue(float(active["scale"][i]))
            self._mesh_stats_lbl.setText(
                f"{active['verts']}v / {active['edges']}e / {active['faces']}f / {active['tris']:,} tris"
            )
            col = active.get("base_color", [0.62, 0.65, 0.70, 1.0])
            self._current_color = (float(col[0]), float(col[1]), float(col[2]))
            qcol = QColor.fromRgbF(*self._current_color)
            self._color_btn.setStyleSheet(
                f"background-color: {qcol.name()}; color: #111111; font-weight: 700;"
            )
            self._metallic_slider.setValue(int(round(float(active.get("metallic", 0.05)) * 100)))
            self._roughness_slider.setValue(int(round(float(active.get("roughness", 0.42)) * 100)))
        else:
            self._item_name_lbl.setText("(none)")
            self._mesh_stats_lbl.setText("0v / 0e / 0f")
        self._syncing_ui = False

    def _apply_transform_from_ui(self, *_args) -> None:
        if self._syncing_ui:
            return
        sel_id = self._session.selected_item_id()
        if sel_id is None:
            return
        self._session.set_item_position(
            sel_id,
            float(self._pos_spins[0].value()),
            float(self._pos_spins[1].value()),
            float(self._pos_spins[2].value()),
        )
        self._session.set_item_scale(
            sel_id,
            float(self._scale_spins[0].value()),
            float(self._scale_spins[1].value()),
            float(self._scale_spins[2].value()),
        )
        self.request_render_all()

    def _pick_material_color(self) -> None:
        chosen = QColorDialog.getColor(QColor.fromRgbF(*self._current_color), self, "Material Albedo")
        if chosen.isValid():
            self._current_color = (chosen.redF(), chosen.greenF(), chosen.blueF())
            self._color_btn.setStyleSheet(
                f"background-color: {chosen.name()}; color: #111111; font-weight: 700;"
            )
            self._apply_material_from_ui()

    def _apply_material_from_ui(self, *_args) -> None:
        if self._syncing_ui:
            return
        sel_id = self._session.selected_item_id()
        if sel_id is None:
            return
        r, g, b = self._current_color
        self._session.set_item_material(
            sel_id, r, g, b, self._metallic_slider.value() / 100.0, self._roughness_slider.value() / 100.0
        )
        self._refresh_shader_tree()
        self.request_render_all()

    def _on_stats_updated(self, stats: dict) -> None:
        self._status_fps.setText(f"{stats.get('fps', 0.0):.1f} FPS")

    def _on_pick_completed(self, res: dict) -> None:
        self._update_sel_labels()
        self._refresh_item_list()
        self._refresh_properties()
        self.request_render_all()
        if res.get("hit"):
            self._log(
                f"Picked '{res.get('item_name', '')}' ({res.get('pick_ms', 0.0):.2f} ms) — "
                f"{res.get('vertices', 0)}v / {res.get('edges', 0)}e / {res.get('faces', 0)}f"
            )

    def _on_files_dropped(self, paths: list[str]) -> None:
        for p in paths:
            self._session.enqueue_import(p)
            self._log(f"Queued async import: {Path(p).name}")

    def _dispatch_startup_files(self) -> None:
        for p in self._startup_files:
            self._session.enqueue_import(p)
            self._log(f"Queued CLI import: {p}")

    def _open_import_dialog(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self, "Import 3D Mesh", "", "3D Meshes (*.obj *.stl *.gltf *.glb);;All Files (*)"
        )
        if path:
            self._session.enqueue_import(path)
            self._log(f"Loading '{Path(path).name}' in background...")

    def _open_export_dialog(self, ext: str) -> None:
        path, _ = QFileDialog.getSaveFileName(
            self, f"Export Mesh (.{ext})", f"matcad_mesh.{ext}", f"{ext.upper()} Files (*.{ext})"
        )
        if path:
            try:
                self._session.enqueue_export_selected(path)
                self._log(f"Exporting '{Path(path).name}'...")
            except Exception as exc:
                self._log(f"Export error: {exc}")

    def _save_screenshot_dialog(self) -> None:
        path, _ = QFileDialog.getSaveFileName(
            self, "Save Viewport Screenshot", "matcad_viewport.ppm", "PPM Image (*.ppm)"
        )
        if path:
            self.viewport.render_now()
            self._session.save_screenshot_ppm(path)
            self._log(f"Saved screenshot: {path}")

    def _poll_io(self) -> None:
        events = self._session.poll_io_events()
        if not events:
            return
        for ev in events:
            self._log(ev["message"])
            if ev["kind"] == "import" and ev["ok"]:
                self.refresh_all()

    def _exec_python_repl(self) -> None:
        code = self._repl_input.text().strip()
        if not code:
            return
        self._repl_input.clear()
        self._repl_out.appendPlainText(f">>> {code}")
        buf = io.StringIO()
        env = {"session": self._session, "window": self, "viewport": self.viewport}
        try:
            with redirect_stdout(buf):
                try:
                    val = eval(code, env)
                    if val is not None:
                        print(repr(val))
                except SyntaxError:
                    exec(code, env)
            out = buf.getvalue().rstrip()
            if out:
                self._repl_out.appendPlainText(out)
            self.request_render_all()
        except Exception:
            self._repl_out.appendPlainText(traceback.format_exc().rstrip())

    def _show_about(self) -> None:
        info = self._session.backend_info()
        vram = "DEVICE_LOCAL / DEFAULT VRAM" if info.get("device_local_vram", True) else "Host"
        QMessageBox.about(
            self,
            "About MatCAD",
            f"<b>MatCAD v{__version__} — Foundry Modo / Maya Hybrid Studio</b><br>"
            f"Qt {qVersion()} (PySide6) + C++20 Core + Vulkan 1.3 &amp; DirectX 12<br><br>"
            f"Active GPU: {info['backend_name']} {info['api_version']} — {info['adapter_name']}<br>"
            f"Geometry Memory: {vram}",
        )
