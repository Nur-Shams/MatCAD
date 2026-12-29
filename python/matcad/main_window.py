"""MatCAD Main Window — Foundry Modo UI Clone + Maya Blend with Full Phase 2 Direct Modeling & 3D Gizmos (Qt 6.10.3)."""

from __future__ import annotations

import datetime
import io
import traceback
from contextlib import redirect_stdout
from pathlib import Path
from typing import Any, Callable

from PySide6.QtCore import Qt, QTimer, qVersion
from PySide6.QtGui import QAction, QColor, QCursor, QKeySequence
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
    QInputDialog,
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
from .pie_menu import ModoPieMenu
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

# Built-in Tool Pipe Presets (Iter 20)
TOOL_PIPE_PRESETS: dict[str, tuple[str, str, str, str]] = {
    "Default Direct": ("automatic", "none", "off", "off"),
    "Soft Sculpt Pull": ("selection", "soft", "x", "off"),
    "Precision Grid Snap": ("selection", "none", "off", "grid"),
    "Origin Radial Deform": ("origin", "radial", "off", "off"),
    "Local Component Pivot": ("local", "none", "off", "off"),
}


class MatCadMainWindow(QMainWindow):
    """Authentic Foundry Modo UI clone with full Phase 2 direct-modeling tools & 3D gizmos in Qt 6.10.3."""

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
        self.resize(1480, 890)
        self.setStyleSheet(get_ui_stylesheet(self._settings.ui_theme))

        self._emit_progress(0.46, f"Initializing C++20 GPU Engine ({chosen_backend.upper()}) & VRAM...")
        self._session = _matcad_core.EngineSession(1280, 720, chosen_backend, shader_dir)
        if preset != "studio":
            self._session.load_preset(preset)

        self._syncing_ui = False
        self._startup_files = list(startup_files or [])
        self._current_color = (0.62, 0.65, 0.70)
        self._active_tool: ModoToolSpec | None = None
        self._tool_param_editors: dict[str, QLineEdit] = {}
        self._tool_buttons: dict[str, QPushButton] = {}
        self._rail_buttons: list[QToolButton] = []
        self._tool_specs_by_id: dict[str, ModoToolSpec] = {s.id: s for s in all_modo_tools()}
        self._commands: list[PaletteCommand] = []

        self._current_sel_mode = "item"
        self._current_gizmo_tool = "move"
        self._current_action_center = "Automatic"
        self._current_falloff = "None"
        self._current_symmetry = "Off"
        self._current_snap = "Off"
        self._workplane_label = "World XZ"

        self._viewport_layout_mode: str = "single"
        self._pre_max_layout: str = "quad"
        self._active_pane_id: int = 0
        self._viewport_panes: list[ViewportPane] = []

        self._show_cmd_history: bool = True
        self._show_python_script: bool = True

        self._emit_progress(0.68, "Building Modo Tool Dock, 3D Gizmos, Multi-Viewport & Inspector...")
        self._build_menus()
        self._build_modo_workspace()
        self._build_status_bar()
        self._register_shortcuts_and_palette()

        self._apply_settings(self._settings, allow_backend_switch=False)
        self._set_viewport_layout("single")
        # Default to Item mode + Move Gizmo visible immediately on startup!
        self._set_selection_mode("item")
        self._set_gizmo_tool("move")

        self._refresh_item_list()
        self._refresh_shader_tree()
        self._refresh_properties()
        self._refresh_lists_tab()
        self._refresh_tool_pipe_table()
        self._refresh_backend_ui()

        info = self._session.backend_info()
        vram_str = "DEVICE_LOCAL VRAM" if info.get("device_local_vram", True) else "Host"
        self._log(
            f"MatCAD v{__version__} Phase 2 ready — Qt {qVersion()} | "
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
                pane.canvas.update()

    def render_visible_viewports(self) -> dict[str, Any]:
        last_stats: dict[str, Any] = {}
        for pane in self._viewport_panes:
            if pane.isVisible():
                last_stats = pane.canvas.render_now()
        return last_stats

    # ------------------------------------------------------------------
    # Top Menu Bar (Standard Modo/Maya Shortcuts — Zero Conflicts)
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
        self._add_action(m_edit, "Select Tool (Drop Gizmo)", "Q", lambda: self._set_gizmo_tool("none"))
        self._add_action(m_edit, "Move Gizmo", "W", lambda: self._set_gizmo_tool("move"))
        self._add_action(m_edit, "Rotate Gizmo", "E", lambda: self._set_gizmo_tool("rotate"))
        self._add_action(m_edit, "Scale Gizmo", "R", lambda: self._set_gizmo_tool("scale"))
        self._add_action(m_edit, "Combined Transform Gizmo", "Y", lambda: self._set_gizmo_tool("combined"))
        self._add_action(m_edit, "Element Move", "T", lambda: self._set_gizmo_tool("element_move"))
        m_edit.addSeparator()
        self._add_action(m_edit, "Drop Active Tool", "Space", self._drop_active_tool)
        self._add_action(m_edit, "Modo Radial Pie Menu...", "Ctrl+Space", self._open_pie_menu)
        self._add_action(m_edit, "Command Palette...", "Ctrl+Shift+P", self._open_command_palette)

        m_geom = mb.addMenu("&Geometry")
        for kind, label in [
            ("cube", "Create Cube"),
            ("sphere", "Create Sphere"),
            ("torus", "Create Torus"),
            ("cylinder", "Create N-gon Cylinder"),
            ("plane", "Create Quad Plane"),
            ("cone", "Create Cone"),
            ("capsule", "Create Capsule"),
            ("pen", "Create Pen Quad Strip"),
        ]:
            self._add_action(m_geom, label, "", lambda k=kind: self._add_primitive(k))
        m_geom.addSeparator()
        self._add_action(m_geom, "Context Bevel", "B", lambda: self._trigger_tool_by_id("edit.bevel"))
        self._add_action(m_geom, "Extrude Polygons", "X", lambda: self._trigger_tool_by_id("edit.extrude"))
        self._add_action(m_geom, "Edge Extend", "Z", lambda: self._trigger_tool_by_id("edit.extend"))
        self._add_action(m_geom, "Loop Slice", "Alt+C", lambda: self._trigger_tool_by_id("edit.loop_slice"))
        self._add_action(m_geom, "Planar Slice", "Shift+C", lambda: self._trigger_tool_by_id("edit.slice"))
        self._add_action(m_geom, "Edge Slice", "C", lambda: self._trigger_tool_by_id("edit.edge_slice"))
        self._add_action(m_geom, "Spin Quads", "V", lambda: self._trigger_tool_by_id("edge.spin"))
        self._add_action(m_geom, "Remove / Dissolve", "Backspace", lambda: self._trigger_tool_by_id("edge.remove"))
        self._add_action(m_geom, "Flip Normals", "Shift+F", lambda: self._trigger_tool_by_id("poly.flip"))
        self._add_action(m_geom, "Triple (Triangulate)", "Shift+T", lambda: self._trigger_tool_by_id("poly.triple"))
        self._add_action(m_geom, "Make Poly", "P", lambda: self._trigger_tool_by_id("poly.make"))
        m_geom.addSeparator()
        self._add_action(m_geom, "Catmull-Clark Subdivide", "D", lambda: self._trigger_tool_by_id("poly.subdivide"))
        self._add_action(m_geom, "Toggle Live Sub-D Preview", "Tab", self._toggle_subd_preview)
        self._add_action(m_geom, "Edge Crease Weight", "Shift+W", lambda: self._trigger_tool_by_id("edge.crease"))
        self._add_action(m_geom, "Taubin Smooth", "Shift+S", lambda: self._trigger_tool_by_id("def.smooth"))
        self._add_action(m_geom, "Mirror Geometry", "Shift+V", lambda: self._trigger_tool_by_id("dup.mirror"))

        m_sel = mb.addMenu("&Select")
        self._add_action(m_sel, "Vertices", "1", lambda: self._set_selection_mode("vertex"))
        self._add_action(m_sel, "Edges", "2", lambda: self._set_selection_mode("edge"))
        self._add_action(m_sel, "Polygons", "3", lambda: self._set_selection_mode("polygon"))
        self._add_action(m_sel, "Items", "5", lambda: self._set_selection_mode("item"))
        m_sel.addSeparator()
        self._add_action(m_sel, "Convert to Vertices", "Alt+1", lambda: self._convert_selection("vertex"))
        self._add_action(m_sel, "Convert to Edges", "Alt+2", lambda: self._convert_selection("edge"))
        self._add_action(m_sel, "Convert to Polygons", "Alt+3", lambda: self._convert_selection("polygon"))
        m_sel.addSeparator()
        self._add_action(m_sel, "Select All", "Ctrl+A", lambda: self._run_selection_op("all"))
        self._add_action(m_sel, "Invert Selection", "[", lambda: self._run_selection_op("invert"))
        self._add_action(m_sel, "Select Loop", "L", lambda: self._run_selection_op("loop"))
        self._add_action(m_sel, "Select Ring", "Alt+L", lambda: self._run_selection_op("ring"))
        self._add_action(m_sel, "Grow Selection", "Shift+Up", lambda: self._run_selection_op("grow"))
        self._add_action(m_sel, "Shrink Selection", "Shift+Down", lambda: self._run_selection_op("shrink"))
        self._add_action(m_sel, "Select Connected", "]", lambda: self._run_selection_op("connected"))
        self._add_action(m_sel, "Select Between (Path)", "Shift+G", lambda: self._run_selection_op("between"))
        self._add_action(m_sel, "Select Boundary", "", lambda: self._run_selection_op("boundary"))
        m_sel.addSeparator()
        self._add_action(m_sel, "Save Selection Set...", "", self._save_selection_set_dialog)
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
    # Top Modo Modes Bar (Modes + Q/W/E/R/Y Gizmos + Action Center + Falloff + Snap + Sym + Views)
    # ------------------------------------------------------------------
    def _build_modo_modes_bar(self) -> QToolBar:
        bar = QToolBar("Modo Modes Bar", self)
        bar.setObjectName("ModoModesBar")
        bar.setMovable(False)

        # Component / Item Modes (1, 2, 3, 5)
        self._mode_group = QButtonGroup(self)
        self._mode_group.setExclusive(True)
        self._mode_btns: dict[str, QToolButton] = {}
        for key, label, tip in [
            ("vertex", "Vert", "Vertex Mode (1) | Alt+1 Convert"),
            ("edge", "Edge", "Edge Mode (2) | Alt+2 Convert"),
            ("polygon", "Poly", "Polygon Mode (3) | Alt+3 Convert"),
            ("item", "Item", "Item Mode (5)"),
        ]:
            btn = QToolButton(bar)
            btn.setObjectName("ModeBtn")
            btn.setText(label)
            btn.setToolTip(tip)
            btn.setCheckable(True)
            btn.setChecked(key == "item")
            btn.clicked.connect(lambda _=False, m=key: self._set_selection_mode(m))
            self._mode_group.addButton(btn)
            self._mode_btns[key] = btn
            bar.addWidget(btn)

        bar.addSeparator()

        # Transform Gizmo Strip (Q / W / E / R / Y / T)
        self._gizmo_group = QButtonGroup(self)
        self._gizmo_group.setExclusive(True)
        self._gizmo_btns: dict[str, QToolButton] = {}
        for gkey, glbl, gtip in [
            ("none", "Sel (Q)", "Select / Marquee Box Tool (Q)"),
            ("move", "Move (W)", "3D Move Gizmo (W)"),
            ("rotate", "Rot (E)", "3D Rotate Gizmo (E)"),
            ("scale", "Scale (R)", "3D Scale Gizmo (R)"),
            ("combined", "Comb (Y)", "Combined Move + Rotate + Scale Gizmo (Y)"),
            ("element_move", "Elem (T)", "Element Move Direct Tweak (T)"),
        ]:
            gb = QToolButton(bar)
            gb.setObjectName("VpLayoutBtn")
            gb.setText(glbl)
            gb.setToolTip(gtip)
            gb.setCheckable(True)
            gb.setChecked(gkey == "move")
            gb.clicked.connect(lambda _=False, k=gkey: self._set_gizmo_tool(k))
            self._gizmo_group.addButton(gb)
            self._gizmo_btns[gkey] = gb
            bar.addWidget(gb)

        bar.addSeparator()

        bar.addWidget(QLabel(" AC: ", bar))
        self._ac_combo = QComboBox(bar)
        self._ac_combo.setMinimumWidth(78)
        self._ac_combo.setToolTip("Action Center (Gizmo Pivot & Orientation)")
        for ac in ["Automatic", "Selection", "Element", "Origin", "Local", "Pivot", "Screen"]:
            self._ac_combo.addItem(ac, ac.lower())
        self._ac_combo.currentIndexChanged.connect(self._on_action_center_changed)
        bar.addWidget(self._ac_combo)

        bar.addWidget(QLabel(" Falloff: ", bar))
        self._falloff_combo = QComboBox(bar)
        self._falloff_combo.setMinimumWidth(74)
        for label, key in [
            ("None", "none"),
            ("Radial", "radial"),
            ("Linear", "linear"),
            ("Cylindrical", "cylindrical"),
            ("Soft Select", "soft"),
        ]:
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
        self._btn_snap.setText("Snap")
        self._btn_snap.setToolTip("Toggle Grid Snapping (hold Ctrl during gizmo drag for temporary snap)")
        self._btn_snap.setCheckable(True)
        self._btn_snap.toggled.connect(self._on_snap_toggled)
        bar.addWidget(self._btn_snap)

        self._sym_combo = QComboBox(bar)
        self._sym_combo.setMinimumWidth(52)
        self._sym_combo.setToolTip("Symmetry Axis")
        for sym in ["Off", "X", "Y", "Z"]:
            self._sym_combo.addItem(f"Sym:{sym}" if sym != "Off" else "Sym:Off", sym.lower())
        self._sym_combo.currentIndexChanged.connect(self._on_symmetry_changed)
        bar.addWidget(self._sym_combo)

        bar.addSeparator()

        # Single / Dual / Quad Viewport Switcher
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

        self._preset_combo = QComboBox(bar)
        self._preset_combo.setToolTip("Scene Preset / Stress Benchmark")
        self._preset_combo.setMinimumWidth(92)
        self._preset_combo.addItem("Studio Trio", "studio")
        self._preset_combo.addItem("Starter Cube", "cube")
        self._preset_combo.addItem("100x Inst", "100x")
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
        btn_pie = QToolButton(layout_bar)
        btn_pie.setObjectName("LayoutTabBtn")
        btn_pie.setText("Pie (Ctrl+Space)")
        btn_pie.clicked.connect(self._open_pie_menu)
        lb_lay.addWidget(btn_pie)

        btn_prefs = QToolButton(layout_bar)
        btn_prefs.setObjectName("LayoutTabBtn")
        btn_prefs.setText("Preferences")
        btn_prefs.clicked.connect(lambda: self.open_preferences(PreferencesDialog.PAGE_GPU))
        lb_lay.addWidget(btn_prefs)

        btn_palette = QToolButton(layout_bar)
        btn_palette.setObjectName("LayoutTabBtn")
        btn_palette.setText("Commands")
        btn_palette.clicked.connect(self._open_command_palette)
        lb_lay.addWidget(btn_palette)

        root_v.addWidget(layout_bar)
        root_v.addWidget(self._build_modo_modes_bar())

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
        self._h_splitter.setSizes([278, 912, 290])

        root_v.addWidget(self._h_splitter, 1)
        self.setCentralWidget(root)

    # ------------------------------------------------------------------
    # Left Dock: Equal-Width 10-Tab Rail + Grouped Toolset Palette + Live Tool Properties
    # ------------------------------------------------------------------
    def _build_left_modo_tool_dock(self) -> QWidget:
        dock = QFrame()
        dock.setObjectName("PanelSurface")
        dock.setMinimumWidth(248)
        dock.setMaximumWidth(340)
        outer = QVBoxLayout(dock)
        outer.setContentsMargins(0, 0, 0, 0)
        outer.setSpacing(0)

        v_split = QSplitter(Qt.Orientation.Vertical, dock)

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
            rbtn.setSizePolicy(QSizePolicy.Policy.Expanding, QSizePolicy.Policy.Fixed)
            rbtn.clicked.connect(lambda _=False, i=idx: self._tool_pages.setCurrentIndex(i))
            self._rail_group.addButton(rbtn, idx)
            self._rail_buttons.append(rbtn)
            rail_lay.addWidget(rbtn)

            self._tool_pages.addWidget(self._build_tool_palette_page(tab_name, specs))

        rail_lay.addStretch()
        top_h.addWidget(rail)
        top_h.addWidget(self._tool_pages, 1)

        # Bottom Half: Dynamic Modo Tool Properties Panel with Live Apply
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
        v_split.setSizes([495, 290])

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

        sections: dict[str, list[ModoToolSpec]] = {}
        for s in specs:
            sections.setdefault(s.section, []).append(s)

        for sec_name, sec_specs in sections.items():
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

        lay.addStretch()
        scroll.setWidget(page)
        return scroll

    def _show_tool_properties(self, spec: ModoToolSpec | None) -> None:
        while self._tool_props_v.count():
            item = self._tool_props_v.takeAt(0)
            w = item.widget()
            if w is not None:
                w.deleteLater()
        self._tool_param_editors.clear()

        if spec is None:
            self._tool_props_hdr.setText("TOOL PROPERTIES — SELECT")
            info = QLabel("Click to pick or LMB-drag to box-select (Shift=Add, Ctrl=Sub). Press W/E/R/Y for 3D gizmos.")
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
                    val = QLineEdit(p.default)
                    val.setReadOnly(not spec.implemented)
                    val.setPlaceholderText(p.unit)
                    if p.key:
                        self._tool_param_editors[p.key] = val
                    lbl_txt = f"{p.name} ({p.unit}):" if p.unit else f"{p.name}:"
                    pform.addRow(lbl_txt, val)
                wrap = QWidget()
                wrap.setLayout(pform)
                self._tool_props_v.addWidget(wrap)

            # Live Apply button for parametric modeling / deform / numeric transform tools
            if spec.implemented and (
                spec.params or spec.id.startswith(("edit.", "poly.", "edge.", "vert.", "def.", "dup."))
            ):
                apply_btn = QPushButton(f"Apply {spec.label}")
                apply_btn.setObjectName("DropToolBtn")
                apply_btn.clicked.connect(lambda _=False, sp=spec: self._execute_tool_with_params(sp))
                self._tool_props_v.addWidget(apply_btn)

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

    def _collect_tool_params(self) -> dict[str, Any]:
        params: dict[str, Any] = {}
        for k, ed in self._tool_param_editors.items():
            txt = ed.text().strip()
            try:
                if "." in txt:
                    params[k] = float(txt)
                else:
                    params[k] = int(txt)
            except ValueError:
                try:
                    params[k] = float(txt)
                except ValueError:
                    params[k] = txt
        return params

    # ------------------------------------------------------------------
    # Center: Single / Dual / Quad Multi-Viewport Area + Show/Hide Console Drawer
    # ------------------------------------------------------------------
    def _build_center_viewport_and_console(self) -> QWidget:
        self._center_v_split = QSplitter(Qt.Orientation.Vertical)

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
            pane.shading_changed.connect(lambda p, m: self._log(f"Viewport {p + 1} shading: {m}"))
            pane.view_changed.connect(lambda p, v: self._log(f"Viewport {p + 1} view: {v.capitalize()}"))
            pane.canvas.stats_updated.connect(self._on_stats_updated)
            pane.canvas.pick_completed.connect(self._on_pick_completed)
            pane.canvas.transform_changed.connect(self._on_gizmo_transform_changed)
            pane.canvas.files_dropped.connect(self._on_files_dropped)
            self._viewport_panes.append(pane)

        self._vp_top_split.addWidget(self._viewport_panes[0])
        self._vp_top_split.addWidget(self._viewport_panes[1])
        self._vp_bot_split.addWidget(self._viewport_panes[2])
        self._vp_bot_split.addWidget(self._viewport_panes[3])

        self._vp_v_split.addWidget(self._vp_top_split)
        self._vp_v_split.addWidget(self._vp_bot_split)
        self._vp_v_split.setSizes([500, 500])

        self._bottom_drawer = self._build_command_history_drawer()

        self._center_v_split.addWidget(self._vp_v_split)
        self._center_v_split.addWidget(self._bottom_drawer)
        self._center_v_split.setStretchFactor(0, 6)
        self._center_v_split.setStretchFactor(1, 1)
        self._center_v_split.setSizes([695, 110])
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
        self._repl_input.setPlaceholderText(">>> session.run_modeling_op('poly.subdivide', {'levels': 1}); window.refresh_all()")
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
            act = self._active_pane_id
            self._vp_top_split.setVisible(act in (0, 1))
            self._vp_bot_split.setVisible(act in (2, 3))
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
        else:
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
    # Right Dock (Items / Shader Tree / I/O over Properties / Tool Pipe / Lists)
    # ------------------------------------------------------------------
    def _build_right_modo_docks(self) -> QWidget:
        v_split = QSplitter(Qt.Orientation.Vertical)
        v_split.setMinimumWidth(256)
        v_split.setMaximumWidth(370)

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
        v_split.setSizes([360, 440])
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
        self._item_tree.setColumnWidth(0, 170)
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

        def _make_xyz_row(mn: float, mx: float, step: float, dec: int, default: float) -> tuple[QHBoxLayout, list[QDoubleSpinBox]]:
            spins: list[QDoubleSpinBox] = []
            row = QHBoxLayout()
            row.setSpacing(2)
            for axis in ("X", "Y", "Z"):
                sp = QDoubleSpinBox()
                sp.setButtonSymbols(QDoubleSpinBox.ButtonSymbols.NoButtons)
                sp.setRange(mn, mx)
                sp.setSingleStep(step)
                sp.setDecimals(dec)
                sp.setValue(default)
                sp.setPrefix(f"{axis} ")
                sp.setMinimumWidth(56)
                sp.valueChanged.connect(self._apply_transform_from_ui)
                spins.append(sp)
                row.addWidget(sp)
            return row, spins

        prow, self._pos_spins = _make_xyz_row(-1000.0, 1000.0, 0.1, 2, 0.0)
        tform.addRow("Position:", prow)

        rrow, self._rot_spins = _make_xyz_row(-360.0, 360.0, 5.0, 1, 0.0)
        tform.addRow("Rotation:", rrow)

        srow, self._scale_spins = _make_xyz_row(0.05, 100.0, 0.1, 2, 1.0)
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

        # Tool Pipe Preset Selector (Iter 20)
        prow = QHBoxLayout()
        prow.setSpacing(4)
        prow.addWidget(QLabel("Preset:"))
        self._pipe_preset_combo = QComboBox()
        for pname in TOOL_PIPE_PRESETS:
            self._pipe_preset_combo.addItem(pname)
        btn_apply_p = QPushButton("Load")
        btn_apply_p.clicked.connect(self._apply_tool_pipe_preset)
        prow.addWidget(self._pipe_preset_combo, 1)
        prow.addWidget(btn_apply_p)
        lay.addLayout(prow)

        self._pipe_table = QTableWidget(8, 2)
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
        lay.setSpacing(4)

        # Saved Selection Sets + Workplanes Controls (Iter 7 & Iter 8)
        row1 = QHBoxLayout()
        row1.setSpacing(3)
        b_save_sel = QPushButton("Save Sel Set")
        b_save_sel.clicked.connect(self._save_selection_set_dialog)
        b_save_wp = QPushButton("Save Workplane")
        b_save_wp.clicked.connect(self._save_workplane_dialog)
        row1.addWidget(b_save_sel)
        row1.addWidget(b_save_wp)
        lay.addLayout(row1)

        self._lists_tree = QTreeWidget()
        self._lists_tree.setHeaderLabels(["Selection Sets / Workplanes", "Info"])
        self._lists_tree.itemDoubleClicked.connect(self._on_list_item_activated)
        lay.addWidget(self._lists_tree, 1)
        return w

    # ------------------------------------------------------------------
    # Minimal 21px Bottom Status Bar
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

        self._status_msg = QLabel("Ready — Phase 2 Direct Modeling Studio")
        sb.addWidget(self._status_msg, 1)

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

        if s.ui_theme != prev_theme or not self.styleSheet():
            self.setStyleSheet(get_ui_stylesheet(s.ui_theme))

        _, rgb = VIEWPORT_BG_THEMES.get(s.viewport_bg_theme, VIEWPORT_BG_THEMES["modo_slate"])
        self._session.set_viewport_bg(rgb[0], rgb[1], rgb[2])

        if allow_backend_switch and s.gpu_backend != prev_backend:
            self._switch_backend(s.gpu_backend)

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

        interval_ms = 8 if s.high_refresh else 16
        for pane in self._viewport_panes:
            pane.canvas.set_refresh_interval_ms(interval_ms)
            pane.canvas.set_input_sensitivity(s.orbit_sensitivity, s.zoom_sensitivity)

        if hasattr(self, "_status_grid"):
            grid_txt = "Infinite" if s.grid_infinite else f"Finite {s.grid_extent:g}m"
            self._status_grid.setText(f"Grid: {grid_txt}")

        self.request_render_all()

    # ------------------------------------------------------------------
    # Command Palette & Modo Radial Pie Menu (Ctrl+Space)
    # ------------------------------------------------------------------
    def _register_shortcuts_and_palette(self) -> None:
        self._commands = [
            PaletteCommand("Gizmo", "Select Tool (Drop Gizmo)", "Q", lambda: self._set_gizmo_tool("none")),
            PaletteCommand("Gizmo", "Move Gizmo", "W", lambda: self._set_gizmo_tool("move")),
            PaletteCommand("Gizmo", "Rotate Gizmo", "E", lambda: self._set_gizmo_tool("rotate")),
            PaletteCommand("Gizmo", "Scale Gizmo", "R", lambda: self._set_gizmo_tool("scale")),
            PaletteCommand("Gizmo", "Combined Transform Gizmo", "Y", lambda: self._set_gizmo_tool("combined")),
            PaletteCommand("Gizmo", "Element Move", "T", lambda: self._set_gizmo_tool("element_move")),
            PaletteCommand("Selection", "Select All", "Ctrl+A", lambda: self._run_selection_op("all")),
            PaletteCommand("Selection", "Invert Selection", "[", lambda: self._run_selection_op("invert")),
            PaletteCommand("Selection", "Select Loop", "L", lambda: self._run_selection_op("loop")),
            PaletteCommand("Selection", "Select Ring", "Alt+L", lambda: self._run_selection_op("ring")),
            PaletteCommand("Selection", "Grow Selection", "Shift+Up", lambda: self._run_selection_op("grow")),
            PaletteCommand("Selection", "Shrink Selection", "Shift+Down", lambda: self._run_selection_op("shrink")),
            PaletteCommand("Selection", "Select Connected", "]", lambda: self._run_selection_op("connected")),
            PaletteCommand("Selection", "Select Between", "Shift+G", lambda: self._run_selection_op("between")),
            PaletteCommand("Selection", "Convert to Vertices", "Alt+1", lambda: self._convert_selection("vertex")),
            PaletteCommand("Selection", "Convert to Edges", "Alt+2", lambda: self._convert_selection("edge")),
            PaletteCommand("Selection", "Convert to Polygons", "Alt+3", lambda: self._convert_selection("polygon")),
            PaletteCommand("Preferences", "Open Preferences (GPU / Grid / Themes)...", "Ctrl+,",
                           lambda: self.open_preferences(PreferencesDialog.PAGE_GPU)),
            PaletteCommand("View", "Single Viewport", "Ctrl+1", lambda: self._set_viewport_layout("single")),
            PaletteCommand("View", "Dual Viewport", "Ctrl+2", lambda: self._set_viewport_layout("dual")),
            PaletteCommand("View", "Quad Viewport", "Ctrl+4", lambda: self._set_viewport_layout("quad")),
            PaletteCommand("View", "Modo Radial Pie Menu", "Ctrl+Space", self._open_pie_menu),
            PaletteCommand("View", "Frame All", "A", self._frame_all),
            PaletteCommand("View", "Frame Selected", "F", self._frame_selected),
            PaletteCommand("View", "Toggle Workplane Grid", "G", self._toggle_grid),
            PaletteCommand("View", "Toggle Falloff Heatmap", "H", self._toggle_heatmap),
            PaletteCommand("Shading", "Advanced (PBR)", "", lambda: self._set_shading("pbr")),
            PaletteCommand("Shading", "Default (Modo Clay)", "", lambda: self._set_shading("clay")),
            PaletteCommand("Shading", "Maya Shaded + Wire", "", lambda: self._set_shading("shaded_wire")),
            PaletteCommand("Shading", "Wireframe", "", lambda: self._set_shading("wireframe")),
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

    def _open_pie_menu(self) -> None:
        pane = self._viewport_panes[self._active_pane_id]
        items = [
            ("Top", lambda: pane.set_view("top")),
            ("Persp", lambda: pane.set_view("perspective")),
            ("Right", lambda: pane.set_view("right")),
            ("Shaded+W", lambda: self._set_shading("shaded_wire")),
            ("Front", lambda: pane.set_view("front")),
            ("PBR", lambda: self._set_shading("pbr")),
            ("Combined Y", lambda: self._set_gizmo_tool("combined")),
            ("Sub-D Tab", self._toggle_subd_preview),
        ]
        pie = ModoPieMenu("MODO PIE", items, self)
        pie.show_at(QCursor.pos())

    # ------------------------------------------------------------------
    # Gizmo Tool, Selection Operations & Phase 2 Direct Modeling Dispatch
    # ------------------------------------------------------------------
    def _set_gizmo_tool(self, tool_key: str) -> None:
        self._current_gizmo_tool = tool_key
        self._session.set_transform_tool(tool_key)
        if tool_key in self._gizmo_btns:
            self._gizmo_btns[tool_key].blockSignals(True)
            self._gizmo_btns[tool_key].setChecked(True)
            self._gizmo_btns[tool_key].blockSignals(False)

        tool_id_map = {
            "none": "sel.select",
            "move": "xform.move",
            "rotate": "xform.rotate",
            "scale": "xform.scale",
            "combined": "xform.transform",
            "element_move": "xform.element_move",
        }
        tid = tool_id_map.get(tool_key)
        spec = self._tool_specs_by_id.get(tid) if tid else None
        self._active_tool = spec
        for bid, btn in self._tool_buttons.items():
            btn.blockSignals(True)
            btn.setChecked(bid == tid)
            btn.blockSignals(False)

        label_map = {
            "none": "Select (Q)",
            "move": "Move Gizmo (W)",
            "rotate": "Rotate Gizmo (E)",
            "scale": "Scale Gizmo (R)",
            "combined": "Combined Transform Gizmo (Y)",
            "element_move": "Element Move (T)",
        }
        lbl = label_map.get(tool_key, tool_key)
        for p in self._viewport_panes:
            p.canvas.set_active_tool_label(lbl)
        self._show_tool_properties(spec)
        self._refresh_tool_pipe_table()
        self.request_render_all()
        self._log(f"Active tool: {lbl} ({self._current_sel_mode.capitalize()} mode)")

    def _trigger_tool_by_id(self, tool_id: str) -> None:
        spec = self._tool_specs_by_id.get(tool_id)
        if spec is not None:
            self._activate_modo_tool(spec)

    def _activate_modo_tool(self, spec: ModoToolSpec) -> None:
        # 1. Selection & Gizmo tools
        if spec.id == "sel.select":
            self._set_gizmo_tool("none"); return
        if spec.id == "xform.move":
            self._set_gizmo_tool("move"); return
        if spec.id == "xform.rotate":
            self._set_gizmo_tool("rotate"); return
        if spec.id == "xform.scale":
            self._set_gizmo_tool("scale"); return
        if spec.id == "xform.transform":
            self._set_gizmo_tool("combined"); return
        if spec.id == "xform.element_move":
            self._set_gizmo_tool("element_move"); return

        sel_map = {
            "sel.all": "all",
            "sel.loop": "loop",
            "edge.loop_sel": "loop",
            "sel.ring": "ring",
            "sel.grow": "grow",
            "sel.shrink": "shrink",
            "sel.connected": "connected",
            "sel.invert": "invert",
            "sel.between": "between",
            "sel.boundary": "boundary",
        }
        if spec.id in sel_map:
            self._run_selection_op(sel_map[spec.id])
            return

        # 2. Primitives
        prim_map = {
            "prim.cube": "cube",
            "prim.sphere": "sphere",
            "prim.torus": "torus",
            "prim.cylinder": "cylinder",
            "prim.plane": "plane",
            "prim.cone": "cone",
            "prim.capsule": "capsule",
            "prim.pen": "pen",
        }
        if spec.id in prim_map:
            self._add_primitive(prim_map[spec.id])
            return

        # 3. Sub-D Toggle & Workplane / Snap tools
        if spec.id == "poly.subd_toggle":
            self._toggle_subd_preview()
            return
        if spec.id == "snap.grid":
            self._btn_snap.setChecked(True)
            self._session.set_snapping("grid", 0.25)
            self._current_snap = "Grid (0.25m)"
            self._refresh_tool_pipe_table()
            self._log("Snapping: Grid (0.25m)")
            return
        if spec.id == "snap.vertex":
            self._btn_snap.setChecked(True)
            self._session.set_snapping("vertex", 0.25)
            self._current_snap = "Vertex"
            self._refresh_tool_pipe_table()
            self._log("Snapping: Vertex")
            return
        if spec.id == "snap.edge":
            self._btn_snap.setChecked(True)
            self._session.set_snapping("midpoint", 0.25)
            self._current_snap = "Midpoint"
            self._refresh_tool_pipe_table()
            self._log("Snapping: Edge / Midpoint")
            return
        if spec.id == "snap.wp_align":
            msg = self._session.align_workplane_to_selection()
            self._workplane_label = "Aligned (Sel)"
            self._refresh_tool_pipe_table()
            self._log(msg)
            return
        if spec.id == "snap.wp_view":
            msg = self._session.align_workplane_to_view(self._active_pane_id)
            self._workplane_label = "Aligned (View)"
            self._refresh_tool_pipe_table()
            self._log(msg)
            return
        if spec.id == "snap.wp_reset":
            self._session.reset_workplane()
            self._workplane_label = "World XZ"
            self._refresh_tool_pipe_table()
            self._log("Workplane reset to World XZ")
            return

        # 4. Highlight active tool & show live Tool Properties
        for tid, btn in self._tool_buttons.items():
            btn.blockSignals(True)
            btn.setChecked(tid == spec.id)
            btn.blockSignals(False)
        self._active_tool = spec
        for p in self._viewport_panes:
            p.canvas.set_active_tool_label(spec.label if spec.implemented else f"{spec.label} ({spec.phase})")
        self._show_tool_properties(spec)
        self._refresh_tool_pipe_table()

        if not spec.implemented:
            self._log(f"Selected '{spec.label}' ({spec.category}) — UI placement ready ({spec.phase})")
            return

        # 5. Execute immediate Phase 2 C++20 modeling op right away (and user can tweak params & click Apply again!)
        self._execute_tool_with_params(spec)

    def _execute_tool_with_params(self, spec: ModoToolSpec) -> None:
        params = self._collect_tool_params()
        if spec.id in ("xform.move", "xform.rotate", "xform.scale", "xform.transform"):
            tx = float(params.get("tx", 0.0))
            ty = float(params.get("ty", 0.0))
            tz = float(params.get("tz", 0.0))
            rx = float(params.get("rx", 0.0))
            ry = float(params.get("ry", 0.0))
            rz = float(params.get("rz", 0.0))
            sx = float(params.get("sx", 1.0))
            sy = float(params.get("sy", sx if spec.id == "xform.transform" else 1.0))
            sz = float(params.get("sz", sx if spec.id == "xform.transform" else 1.0))
            if self._session.apply_numeric_transform(tx, ty, tz, rx, ry, rz, sx, sy, sz):
                self.refresh_all()
                self._log(f"Applied numeric {spec.label} ({self._current_sel_mode})")
            return

        res = self._session.run_modeling_op(spec.id, params)
        self._log(res.get("message", spec.label))
        if res.get("ok"):
            self.refresh_all()

    def _run_selection_op(self, op: str) -> None:
        fn_map = {
            "all": self._session.select_all,
            "invert": self._session.invert_selection,
            "grow": self._session.grow_selection,
            "shrink": self._session.shrink_selection,
            "connected": self._session.select_connected,
            "loop": self._session.select_loop,
            "ring": self._session.select_ring,
            "between": self._session.select_between,
            "boundary": self._session.select_boundary,
        }
        fn = fn_map.get(op)
        if fn is None:
            return
        counts = fn()
        self._update_sel_labels()
        self._refresh_item_list()
        self.request_render_all()
        self._log(
            f"Selection '{op}': {counts['vertices']}v / {counts['edges']}e / "
            f"{counts['faces']}f ({counts.get('items', 0)} items)"
        )

    def _convert_selection(self, target_mode: str) -> None:
        counts = self._session.convert_selection(target_mode)
        self._current_sel_mode = target_mode
        if target_mode in self._mode_btns:
            self._mode_btns[target_mode].blockSignals(True)
            self._mode_btns[target_mode].setChecked(True)
            self._mode_btns[target_mode].blockSignals(False)
        self._update_sel_labels()
        self._refresh_tool_pipe_table()
        self.request_render_all()
        self._log(
            f"Converted selection -> {target_mode.capitalize()} "
            f"({counts['vertices']}v / {counts['edges']}e / {counts['faces']}f)"
        )

    def _toggle_subd_preview(self) -> None:
        res = self._session.toggle_subd_preview(2)
        self._log(res.get("message", "Sub-D Toggle"))
        if res.get("ok"):
            self.refresh_all()

    def _drop_active_tool(self) -> None:
        self._set_gizmo_tool("none")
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
        self._refresh_lists_tab()
        self._refresh_tool_pipe_table()
        self._update_sel_labels()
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
        self._status_backend_btn.setText(f"{b_name.upper()} {api_ver}")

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
            self._mode_btns[mode].blockSignals(True)
            self._mode_btns[mode].setChecked(True)
            self._mode_btns[mode].blockSignals(False)
        self._refresh_tool_pipe_table()
        self.request_render_all()

    def _on_action_center_changed(self, idx: int) -> None:
        self._current_action_center = self._ac_combo.itemText(idx)
        self._session.set_action_center(self._ac_combo.itemData(idx))
        self._refresh_tool_pipe_table()
        self.request_render_all()

    def _on_falloff_changed(self, *_args) -> None:
        self._current_falloff = self._falloff_combo.currentText()
        kind = self._falloff_combo.currentData() or "none"
        rad = float(self._radius_spin.value()) if hasattr(self, "_radius_spin") else 1.4
        self._session.set_falloff(kind, rad)
        self._refresh_tool_pipe_table()
        self.request_render_all()

    def _on_symmetry_changed(self, idx: int) -> None:
        key = str(self._sym_combo.itemData(idx) or "off")
        self._current_symmetry = key.upper() if key != "off" else "Off"
        self._session.set_symmetry(key)
        self._refresh_tool_pipe_table()

    def _on_snap_toggled(self, on: bool) -> None:
        if on:
            self._session.set_snapping("grid", 0.25)
            self._current_snap = "Grid (0.25m)"
        else:
            self._session.set_snapping("off", 0.25)
            self._current_snap = "Off"
        self._refresh_tool_pipe_table()
        self._log(f"Snapping: {self._current_snap}")

    def _apply_tool_pipe_preset(self) -> None:
        name = self._pipe_preset_combo.currentText()
        if name not in TOOL_PIPE_PRESETS:
            return
        ac, fo, sym, snap = TOOL_PIPE_PRESETS[name]
        for combo, val in [(self._ac_combo, ac), (self._falloff_combo, fo), (self._sym_combo, sym)]:
            i = combo.findData(val)
            if i >= 0:
                combo.setCurrentIndex(i)
        self._btn_snap.setChecked(snap != "off")
        self._log(f"Loaded Tool Pipe Preset: {name}")

    def _clear_selection(self) -> None:
        self._session.clear_component_selection()
        self._update_sel_labels()
        self._refresh_item_list()
        self.request_render_all()

    def _do_undo(self) -> None:
        if self._session.undo():
            self.refresh_all()
            self._log(f"Undo (stack={self._session.undo_depth()})")

    def _do_redo(self) -> None:
        if self._session.redo():
            self.refresh_all()
            self._log(f"Redo (stack={self._session.undo_depth()})")

    def _update_sel_labels(self) -> None:
        c = self._session.selection_counts()
        self._status_sel.setText(
            f"Sel: {c['vertices']}v / {c['edges']}e / {c['faces']}f ({c.get('items', 0)}i)"
        )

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

    def _refresh_lists_tab(self) -> None:
        self._lists_tree.clear()
        sel_root = QTreeWidgetItem(["Selection Sets (Double-click to restore)", ""])
        for ss in self._session.list_selection_sets():
            ch = QTreeWidgetItem([ss["name"], f"{ss['mode']} ({ss['count']})"])
            ch.setData(0, Qt.ItemDataRole.UserRole, ("sel_set", ss["name"]))
            sel_root.addChild(ch)
        if sel_root.childCount() == 0:
            sel_root.addChild(QTreeWidgetItem(["(none saved yet)", ""]))
        self._lists_tree.addTopLevelItem(sel_root)
        sel_root.setExpanded(True)

        wp_root = QTreeWidgetItem(["Saved Workplanes (Double-click to restore)", ""])
        for wp in self._session.list_workplanes():
            ch = QTreeWidgetItem([wp, "Workplane"])
            ch.setData(0, Qt.ItemDataRole.UserRole, ("workplane", wp))
            wp_root.addChild(ch)
        if wp_root.childCount() == 0:
            wp_root.addChild(QTreeWidgetItem(["World XZ (Default)", ""]))
        self._lists_tree.addTopLevelItem(wp_root)
        wp_root.setExpanded(True)

        maps_root = QTreeWidgetItem(["Vertex / Edge Maps", ""])
        maps_root.addChild(QTreeWidgetItem(["Sub-D Edge Crease", "Shift+W (Live)"]))
        maps_root.addChild(QTreeWidgetItem(["Auto-Smooth Normals", "55° (Live)"]))
        self._lists_tree.addTopLevelItem(maps_root)
        maps_root.setExpanded(True)

    def _save_selection_set_dialog(self) -> None:
        name, ok = QInputDialog.getText(self, "Save Selection Set", "Selection set name:")
        if ok and name.strip():
            self._session.save_selection_set(name.strip())
            self._refresh_lists_tab()
            self._log(f"Saved selection set '{name.strip()}'")

    def _save_workplane_dialog(self) -> None:
        name, ok = QInputDialog.getText(self, "Save Workplane", "Workplane name:")
        if ok and name.strip():
            self._session.save_workplane(name.strip())
            self._refresh_lists_tab()
            self._log(f"Saved Workplane '{name.strip()}'")

    def _on_list_item_activated(self, item: QTreeWidgetItem, _col: int) -> None:
        data = item.data(0, Qt.ItemDataRole.UserRole)
        if not data:
            return
        kind, name = data
        if kind == "sel_set" and self._session.restore_selection_set(name):
            self._current_sel_mode = self._session.get_selection_mode()
            if self._current_sel_mode in self._mode_btns:
                self._mode_btns[self._current_sel_mode].setChecked(True)
            self._update_sel_labels()
            self.request_render_all()
            self._log(f"Restored selection set '{name}'")
        elif kind == "workplane" and self._session.restore_workplane(name):
            self._workplane_label = name
            self._refresh_tool_pipe_table()
            self._log(f"Restored Workplane '{name}'")

    def _refresh_tool_pipe_table(self) -> None:
        rows = [
            ("Selection Mode", self._current_sel_mode.capitalize()),
            ("Transform Gizmo", self._current_gizmo_tool.capitalize()),
            ("Action Center", self._current_action_center),
            ("Falloff", self._current_falloff),
            ("Symmetry", self._current_symmetry),
            ("Snapping", self._current_snap),
            ("Workplane", self._workplane_label),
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
            rot = active.get("rotation_deg", [0.0, 0.0, 0.0])
            for i, sp in enumerate(self._rot_spins):
                sp.setValue(float(rot[i]))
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
        self._session.set_item_rotation(
            sel_id,
            float(self._rot_spins[0].value()),
            float(self._rot_spins[1].value()),
            float(self._rot_spins[2].value()),
        )
        self._session.set_item_scale(
            sel_id,
            float(self._scale_spins[0].value()),
            float(self._scale_spins[1].value()),
            float(self._scale_spins[2].value()),
        )
        self.request_render_all()

    def _on_gizmo_transform_changed(self, committed: bool) -> None:
        self._refresh_properties()
        self.request_render_all()
        if committed:
            self._log(
                f"Committed {self._current_gizmo_tool} gizmo ({self._current_sel_mode}, "
                f"undo={self._session.undo_depth()})"
            )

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
        if res.get("box_select"):
            self._log(
                f"Box select ({self._current_sel_mode}): {res.get('vertices', 0)}v / "
                f"{res.get('edges', 0)}e / {res.get('faces', 0)}f ({res.get('items', 0)} items)"
            )
        elif res.get("hit"):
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
            self.refresh_all()
        except Exception:
            self._repl_out.appendPlainText(traceback.format_exc().rstrip())

    def _show_about(self) -> None:
        info = self._session.backend_info()
        vram = "DEVICE_LOCAL / DEFAULT VRAM" if info.get("device_local_vram", True) else "Host"
        QMessageBox.about(
            self,
            "About MatCAD",
            f"<b>MatCAD v{__version__} — Phase 2 Direct-Modeling Studio</b><br>"
            f"Qt {qVersion()} (PySide6) + C++20 Core + Vulkan 1.3 &amp; DirectX 12<br><br>"
            f"Active GPU: {info['backend_name']} {info['api_version']} — {info['adapter_name']}<br>"
            f"Geometry Memory: {vram}",
        )
