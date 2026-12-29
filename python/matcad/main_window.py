"""MatCAD Main Window — Autodesk Maya + VS Code Hybrid Desktop Studio in Qt 6.10.3 (PySide6)."""

from __future__ import annotations

import datetime
import io
import traceback
from contextlib import redirect_stdout
from pathlib import Path
from typing import Any

from PySide6.QtCore import Qt, QTimer, qVersion
from PySide6.QtGui import QAction, QColor, QKeySequence, QShortcut
from PySide6.QtWidgets import (
    QButtonGroup,
    QCheckBox,
    QColorDialog,
    QComboBox,
    QDoubleSpinBox,
    QFileDialog,
    QFormLayout,
    QFrame,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMainWindow,
    QMessageBox,
    QPlainTextEdit,
    QPushButton,
    QScrollArea,
    QSlider,
    QSplitter,
    QStackedWidget,
    QStatusBar,
    QTabWidget,
    QToolBar,
    QToolButton,
    QTreeWidget,
    QTreeWidgetItem,
    QVBoxLayout,
    QWidget,
)

from . import _matcad_core
from .command_palette import CommandPaletteDialog, PaletteCommand
from .theme import MAYA_VSCODE_QSS
from .viewport import ViewportWidget


class MatCadMainWindow(QMainWindow):
    """Hybrid Autodesk Maya + VS Code DCC shell built on Qt 6.10.3 and C++20 Vulkan / DirectX 12."""

    def __init__(
        self,
        backend: str = "vulkan",
        preset: str = "studio",
        startup_files: list[str] | None = None,
        shader_dir: str = "",
    ) -> None:
        super().__init__()
        self.setWindowTitle("MatCAD — Qt 6.10.3 | C++20 | Vulkan & DirectX 12 Studio")
        self.resize(1520, 920)
        self.setStyleSheet(MAYA_VSCODE_QSS)

        self._session = _matcad_core.EngineSession(1280, 720, backend, shader_dir)
        if preset != "studio":
            self._session.load_preset(preset)

        self._syncing_ui = False
        self._startup_files = list(startup_files or [])
        self._current_color = (0.62, 0.65, 0.70)
        self._commands: list[PaletteCommand] = []

        self._build_menus()
        self._build_maya_shelf()
        self._build_workspace()
        self._build_status_bar()
        self._register_shortcuts_and_palette()

        self._refresh_outliner()
        self._refresh_channel_box()
        self._refresh_backend_ui()

        info = self._session.backend_info()
        self._log(
            f"MatCAD initialized — Qt {qVersion()} | Backend: {info['backend_name']} "
            f"{info['api_version']} ({info['adapter_name']})"
        )

        # Background C++ async I/O event poller
        self._io_timer = QTimer(self)
        self._io_timer.setInterval(80)
        self._io_timer.timeout.connect(self._poll_io)
        self._io_timer.start()

        if self._startup_files:
            QTimer.singleShot(150, self._dispatch_startup_files)

    @property
    def session(self) -> Any:
        return self._session

    @property
    def viewport(self) -> ViewportWidget:
        return self._viewport

    # ------------------------------------------------------------------
    # Menus & Maya Modeling Shelf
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
        self._add_action(m_edit, "Undo Delta", "Ctrl+Z", self._do_undo)
        self._add_action(m_edit, "Redo Delta", "Ctrl+Shift+Z", self._do_redo)
        m_edit.addSeparator()
        self._add_action(m_edit, "Command Palette...", "Ctrl+Shift+P", self._open_command_palette)

        m_create = mb.addMenu("&Create")
        for kind, label in [
            ("cube", "Polygon Cube"),
            ("sphere", "UV Sphere"),
            ("torus", "Torus"),
            ("cylinder", "N-gon Cylinder"),
            ("plane", "Quad Plane"),
        ]:
            self._add_action(m_create, label, "", lambda k=kind: self._add_primitive(k))

        m_shading = mb.addMenu("&Shading")
        for mode, label, key in [
            ("pbr", "PBR Metallic-Roughness", "1"),
            ("clay", "Modo Studio Clay", "2"),
            ("shaded_wire", "Shaded + N-gon Wireframe", "3"),
            ("wireframe", "Wireframe Only", "4"),
        ]:
            self._add_action(m_shading, label, key, lambda m=mode: self._set_shading(m))

        m_render = mb.addMenu("&Renderer")
        self._add_action(m_render, "Use Vulkan 1.3 (Primary)", "", lambda: self._switch_backend("vulkan"))
        self._add_action(m_render, "Use DirectX 12 (Windows Option)", "", lambda: self._switch_backend("dx12"))
        m_render.addSeparator()
        self._add_action(m_render, "Toggle Workplane Grid", "G", self._toggle_grid)
        self._add_action(m_render, "Toggle Falloff Heatmap", "H", self._toggle_heatmap)

        m_presets = mb.addMenu("&Presets")
        for pid, label in [
            ("studio", "Studio Trio Showcase"),
            ("cube", "Starter Unit Cube"),
            ("100x", "100x Instanced Grid"),
            ("1m", "1M Triangle Stress Benchmark"),
            ("10m", "10M Triangle Stress Benchmark"),
        ]:
            self._add_action(m_presets, label, "", lambda p=pid: self._load_preset(p))

        m_view = mb.addMenu("&View")
        self._add_action(m_view, "Frame Selected", "F", self._frame_selected)
        self._add_action(m_view, "Frame All", "A", self._frame_all)
        m_view.addSeparator()
        self._add_action(m_view, "Toggle Left Sidebar", "Ctrl+B", self._toggle_left_sidebar)
        self._add_action(m_view, "Toggle Bottom Console", "Ctrl+`", self._toggle_bottom_panel)

        m_help = mb.addMenu("&Help")
        self._add_action(m_help, "About MatCAD", "", self._show_about)

    def _add_action(self, menu, text: str, shortcut: str, slot) -> QAction:
        act = QAction(text, self)
        if shortcut:
            act.setShortcut(QKeySequence(shortcut))
        act.triggered.connect(slot)
        menu.addAction(act)
        return act

    def _build_maya_shelf(self) -> None:
        shelf = QToolBar("Modeling Shelf", self)
        shelf.setObjectName("MayaShelf")
        shelf.setMovable(False)
        self.addToolBar(Qt.ToolBarArea.TopToolBarArea, shelf)

        # Maya Create Primitives Shelf
        for kind, label in [
            ("cube", "+ Cube"),
            ("sphere", "+ Sphere"),
            ("torus", "+ Torus"),
            ("cylinder", "+ Cyl"),
            ("plane", "+ Plane"),
        ]:
            btn = QToolButton(shelf)
            btn.setText(label)
            btn.clicked.connect(lambda _=False, k=kind: self._add_primitive(k))
            shelf.addWidget(btn)

        shelf.addSeparator()

        # Shading Mode Segmented Buttons
        self._shading_btns: dict[str, QToolButton] = {}
        self._shading_group = QButtonGroup(self)
        self._shading_group.setExclusive(True)
        for mode, label in [
            ("pbr", "PBR"),
            ("clay", "Clay"),
            ("shaded_wire", "Shd+Wire"),
            ("wireframe", "Wire"),
        ]:
            btn = QToolButton(shelf)
            btn.setText(label)
            btn.setCheckable(True)
            btn.setChecked(mode == "pbr")
            btn.clicked.connect(lambda _=False, m=mode: self._set_shading(m))
            self._shading_group.addButton(btn)
            self._shading_btns[mode] = btn
            shelf.addWidget(btn)

        shelf.addSeparator()

        # Scene Presets Dropdown
        self._preset_combo = QComboBox(shelf)
        self._preset_combo.setToolTip("Scene Preset")
        self._preset_combo.addItem("Studio Trio", "studio")
        self._preset_combo.addItem("Starter Cube", "cube")
        self._preset_combo.addItem("100x Instanced", "100x")
        self._preset_combo.addItem("1M Tri Stress", "1m")
        self._preset_combo.addItem("10M Tri Stress", "10m")
        self._preset_combo.currentIndexChanged.connect(
            lambda idx: self._load_preset(self._preset_combo.itemData(idx))
        )
        shelf.addWidget(self._preset_combo)

        shelf.addSeparator()

        # Quick Viewport Toggles
        self._btn_grid = QToolButton(shelf)
        self._btn_grid.setText("Grid")
        self._btn_grid.setCheckable(True)
        self._btn_grid.setChecked(True)
        self._btn_grid.toggled.connect(self._apply_render_flags)
        shelf.addWidget(self._btn_grid)

        self._btn_prepass = QToolButton(shelf)
        self._btn_prepass.setText("Z-Prepass")
        self._btn_prepass.setCheckable(True)
        self._btn_prepass.setChecked(True)
        self._btn_prepass.toggled.connect(self._apply_render_flags)
        shelf.addWidget(self._btn_prepass)

        self._btn_cull = QToolButton(shelf)
        self._btn_cull.setText("Cull")
        self._btn_cull.setToolTip("Frustum Culling")
        self._btn_cull.setCheckable(True)
        self._btn_cull.setChecked(True)
        self._btn_cull.toggled.connect(self._apply_render_flags)
        shelf.addWidget(self._btn_cull)

        self._btn_heatmap = QToolButton(shelf)
        self._btn_heatmap.setText("Heatmap")
        self._btn_heatmap.setToolTip("Falloff Heatmap (H)")
        self._btn_heatmap.setCheckable(True)
        self._btn_heatmap.setChecked(False)
        self._btn_heatmap.toggled.connect(self._apply_render_flags)
        shelf.addWidget(self._btn_heatmap)

        btn_frame = QToolButton(shelf)
        btn_frame.setText("Frame")
        btn_frame.setToolTip("Frame Scene (A)")
        btn_frame.clicked.connect(self._frame_all)
        shelf.addWidget(btn_frame)

        shelf.addSeparator()

        # Graphics Backend Switcher (Vulkan 1.3 primary + DirectX 12 Windows option)
        shelf.addWidget(QLabel(" API: ", shelf))
        self._backend_combo = QComboBox(shelf)
        self._backend_combo.setMinimumWidth(118)
        avail = set(_matcad_core.available_backends())
        self._backend_combo.addItem("Vulkan 1.3", "vulkan")
        dx_label = "DirectX 12" if "dx12" in avail else "DirectX 12 (Win)"
        self._backend_combo.addItem(dx_label, "dx12")
        self._backend_combo.activated.connect(
            lambda idx: self._switch_backend(self._backend_combo.itemData(idx))
        )
        shelf.addWidget(self._backend_combo)

    # ------------------------------------------------------------------
    # VS Code Activity Bar + Maya Outliner + Center Vulkan Viewport +
    # Maya Channel Box / Modo Tool Pipe + VS Code Bottom Script Console
    # ------------------------------------------------------------------
    def _build_workspace(self) -> None:
        root = QWidget(self)
        root_layout = QHBoxLayout(root)
        root_layout.setContentsMargins(0, 0, 0, 0)
        root_layout.setSpacing(0)

        # 1. Far-left VS Code Activity Bar
        activity_bar = QFrame(root)
        activity_bar.setObjectName("ActivityBar")
        ab_layout = QVBoxLayout(activity_bar)
        ab_layout.setContentsMargins(0, 6, 0, 6)
        ab_layout.setSpacing(2)

        self._activity_group = QButtonGroup(self)
        self._activity_group.setExclusive(True)
        for idx, (glyph, tip) in enumerate([
            ("◫", "Scene Outliner (Maya Explorer)"),
            ("⇪", "Mesh Assets & Async I/O (OBJ/STL/glTF)"),
            ("⚙", "Renderer & GPU Backend (Vulkan / DirectX 12)"),
        ]):
            btn = QToolButton(activity_bar)
            btn.setObjectName("ActivityBtn")
            btn.setText(glyph)
            btn.setToolTip(tip)
            btn.setCheckable(True)
            btn.setChecked(idx == 0)
            btn.clicked.connect(lambda _=False, i=idx: self._select_sidebar_tab(i))
            self._activity_group.addButton(btn, idx)
            ab_layout.addWidget(btn)

        ab_layout.addStretch()

        btn_palette = QToolButton(activity_bar)
        btn_palette.setObjectName("ActivityBtn")
        btn_palette.setText("⌘")
        btn_palette.setToolTip("Command Palette (Ctrl+Shift+P)")
        btn_palette.clicked.connect(self._open_command_palette)
        ab_layout.addWidget(btn_palette)

        root_layout.addWidget(activity_bar)

        # 2. Main Horizontal Splitter: [Left Sidebar | Center (Viewport + Console) | Right Inspector]
        self._h_splitter = QSplitter(Qt.Orientation.Horizontal, root)

        # Left VS Code Side Panel (stacked: Outliner, I/O, Renderer)
        self._left_sidebar = QFrame(self._h_splitter)
        self._left_sidebar.setObjectName("SidePanel")
        self._left_sidebar.setMinimumWidth(220)
        self._left_sidebar.setMaximumWidth(360)
        left_lay = QVBoxLayout(self._left_sidebar)
        left_lay.setContentsMargins(6, 6, 6, 6)
        left_lay.setSpacing(6)

        self._left_stack = QStackedWidget(self._left_sidebar)
        self._left_stack.addWidget(self._build_outliner_panel())
        self._left_stack.addWidget(self._build_io_panel())
        self._left_stack.addWidget(self._build_renderer_panel())
        left_lay.addWidget(self._left_stack)

        # Center Vertical Splitter: [Vulkan/DX12 3D Viewport / VS Code Output & Python Console]
        self._v_splitter = QSplitter(Qt.Orientation.Vertical, self._h_splitter)
        self._viewport = ViewportWidget(self._session, self._v_splitter)
        self._viewport.stats_updated.connect(self._on_stats_updated)
        self._viewport.pick_completed.connect(self._on_pick_completed)
        self._viewport.files_dropped.connect(self._on_files_dropped)

        self._bottom_panel = self._build_bottom_panel()
        self._v_splitter.addWidget(self._viewport)
        self._v_splitter.addWidget(self._bottom_panel)
        self._v_splitter.setStretchFactor(0, 5)
        self._v_splitter.setStretchFactor(1, 1)
        self._v_splitter.setSizes([660, 175])

        # Right Maya Channel Box / Attribute Editor & Modo Tool Pipe
        self._right_inspector = self._build_right_inspector()

        self._h_splitter.addWidget(self._left_sidebar)
        self._h_splitter.addWidget(self._v_splitter)
        self._h_splitter.addWidget(self._right_inspector)
        self._h_splitter.setStretchFactor(0, 0)
        self._h_splitter.setStretchFactor(1, 1)
        self._h_splitter.setStretchFactor(2, 0)
        self._h_splitter.setSizes([235, 865, 340])

        root_layout.addWidget(self._h_splitter, 1)
        self.setCentralWidget(root)

    def _build_outliner_panel(self) -> QWidget:
        panel = QWidget()
        lay = QVBoxLayout(panel)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(6)

        hdr = QLabel("OUTLINER — SCENE GRAPH")
        hdr.setObjectName("SectionHeader")
        lay.addWidget(hdr)

        self._outliner_filter = QLineEdit()
        self._outliner_filter.setPlaceholderText("Filter items...")
        self._outliner_filter.textChanged.connect(self._refresh_outliner)
        lay.addWidget(self._outliner_filter)

        self._outliner = QTreeWidget()
        self._outliner.setHeaderLabels(["Item", "Tris"])
        self._outliner.setAlternatingRowColors(True)
        self._outliner.setRootIsDecorated(False)
        self._outliner.setColumnWidth(0, 148)
        self._outliner.itemClicked.connect(self._on_outliner_clicked)
        self._outliner.itemDoubleClicked.connect(lambda *_: self._frame_selected())
        self._outliner.itemChanged.connect(self._on_outliner_changed)
        lay.addWidget(self._outliner, 1)

        btn_row = QHBoxLayout()
        b_cube = QPushButton("+ Cube")
        b_cube.clicked.connect(lambda: self._add_primitive("cube"))
        b_sphere = QPushButton("+ Sphere")
        b_sphere.clicked.connect(lambda: self._add_primitive("sphere"))
        btn_row.addWidget(b_cube)
        btn_row.addWidget(b_sphere)
        lay.addLayout(btn_row)
        return panel

    def _build_io_panel(self) -> QWidget:
        panel = QWidget()
        lay = QVBoxLayout(panel)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(8)

        hdr = QLabel("ASYNC MESH I/O (C++ THREADS)")
        hdr.setObjectName("SectionHeader")
        lay.addWidget(hdr)

        imp_btn = QPushButton("Import OBJ / STL / glTF / GLB...")
        imp_btn.setObjectName("PrimaryBtn")
        imp_btn.clicked.connect(self._open_import_dialog)
        lay.addWidget(imp_btn)

        exp_box = QGroupBox("Export Selected Mesh")
        exp_lay = QVBoxLayout(exp_box)
        for fmt, label in [
            ("obj", "Export Wavefront .OBJ (N-gon)"),
            ("stl", "Export Binary .STL"),
            ("glb", "Export glTF 2.0 Binary .GLB"),
        ]:
            b = QPushButton(label)
            b.clicked.connect(lambda _=False, f=fmt: self._open_export_dialog(f))
            exp_lay.addWidget(b)
        lay.addWidget(exp_box)

        tip = QLabel("Tip: Drag & drop .obj, .stl, .gltf, or .glb files directly onto the 3D viewport.")
        tip.setWordWrap(True)
        tip.setStyleSheet("color: #90949c;")
        lay.addWidget(tip)
        lay.addStretch()
        return panel

    def _build_renderer_panel(self) -> QWidget:
        panel = QWidget()
        lay = QVBoxLayout(panel)
        lay.setContentsMargins(0, 0, 0, 0)
        lay.setSpacing(8)

        hdr = QLabel("GRAPHICS BACKEND & PIPELINE")
        hdr.setObjectName("SectionHeader")
        lay.addWidget(hdr)

        self._gpu_card = QLabel()
        self._gpu_card.setWordWrap(True)
        self._gpu_card.setStyleSheet(
            "background-color: #1e1e1e; border: 1px solid #3c3c40; border-radius: 4px; padding: 8px;"
        )
        lay.addWidget(self._gpu_card)

        btn_vk = QPushButton("Activate Vulkan 1.3 (Primary)")
        btn_vk.setObjectName("PrimaryBtn")
        btn_vk.clicked.connect(lambda: self._switch_backend("vulkan"))
        lay.addWidget(btn_vk)

        btn_dx = QPushButton("Activate DirectX 12 (Windows Option)")
        btn_dx.clicked.connect(lambda: self._switch_backend("dx12"))
        lay.addWidget(btn_dx)

        exp_group = QGroupBox("HDR & ACES Exposure")
        exp_form = QFormLayout(exp_group)
        self._exposure_slider = QSlider(Qt.Orientation.Horizontal)
        self._exposure_slider.setRange(20, 300)
        self._exposure_slider.setValue(100)
        self._exposure_slider.valueChanged.connect(self._apply_render_flags)
        exp_form.addRow("Exposure:", self._exposure_slider)
        lay.addWidget(exp_group)

        lay.addStretch()
        return panel

    def _build_right_inspector(self) -> QWidget:
        scroll = QScrollArea()
        scroll.setWidgetResizable(True)
        scroll.setFrameShape(QFrame.Shape.NoFrame)
        scroll.setHorizontalScrollBarPolicy(Qt.ScrollBarPolicy.ScrollBarAlwaysOff)
        scroll.setMinimumWidth(305)
        scroll.setMaximumWidth(380)

        container = QWidget()
        lay = QVBoxLayout(container)
        lay.setContentsMargins(6, 6, 6, 8)
        lay.setSpacing(8)

        hdr = QLabel("CHANNEL BOX & MODO TOOL PIPE")
        hdr.setObjectName("SectionHeader")
        lay.addWidget(hdr)

        # --- Modo Tool Pipe Group ---
        pipe_box = QGroupBox("Tool Pipe — Component Picking")
        pipe_lay = QVBoxLayout(pipe_box)
        pipe_lay.setSpacing(6)

        mode_row = QHBoxLayout()
        mode_row.setSpacing(4)
        self._sel_mode_group = QButtonGroup(self)
        self._sel_mode_group.setExclusive(True)
        self._sel_mode_btns: dict[str, QPushButton] = {}
        for key, label in [("vertex", "Vert"), ("edge", "Edge"), ("polygon", "Poly"), ("item", "Item")]:
            b = QPushButton(label)
            b.setCheckable(True)
            b.setChecked(key == "polygon")
            b.setMinimumWidth(48)
            b.clicked.connect(lambda _=False, m=key: self._set_selection_mode(m))
            self._sel_mode_group.addButton(b)
            self._sel_mode_btns[key] = b
            mode_row.addWidget(b)
        pipe_lay.addLayout(mode_row)

        self._sel_summary = QLabel("Selected: 0v / 0e / 0f  (Shift+Click adds)")
        self._sel_summary.setStyleSheet("color: #9aa0a8; font-size: 11px;")
        pipe_lay.addWidget(self._sel_summary)

        pipe_form = QFormLayout()
        pipe_form.setSpacing(5)
        self._ac_combo = QComboBox()
        for ac in ["Automatic", "Selection", "Element", "Origin", "Local", "Pivot", "Screen"]:
            self._ac_combo.addItem(ac, ac.lower())
        self._ac_combo.currentIndexChanged.connect(
            lambda idx: self._session.set_action_center(self._ac_combo.itemData(idx))
        )
        pipe_form.addRow("Action Center:", self._ac_combo)

        self._falloff_combo = QComboBox()
        for fk in ["Radial", "Linear", "None"]:
            self._falloff_combo.addItem(fk, fk.lower())
        self._falloff_combo.currentIndexChanged.connect(self._update_falloff)
        pipe_form.addRow("Falloff:", self._falloff_combo)

        self._radius_spin = QDoubleSpinBox()
        self._radius_spin.setRange(0.2, 6.0)
        self._radius_spin.setSingleStep(0.1)
        self._radius_spin.setValue(1.4)
        self._radius_spin.valueChanged.connect(self._update_falloff)
        pipe_form.addRow("Falloff Radius:", self._radius_spin)
        pipe_lay.addLayout(pipe_form)

        # Quick Dirty-Chunk Deform & Delta Undo/Redo
        nudge_row = QGridLayout()
        nudge_row.setSpacing(4)
        b_py = QPushButton("+Y")
        b_py.setToolTip("Nudge Selection +Y")
        b_py.clicked.connect(lambda: self._nudge(0.0, 0.20, 0.0))
        b_my = QPushButton("-Y")
        b_my.setToolTip("Nudge Selection -Y")
        b_my.clicked.connect(lambda: self._nudge(0.0, -0.20, 0.0))
        b_px = QPushButton("+X")
        b_px.setToolTip("Nudge Selection +X")
        b_px.clicked.connect(lambda: self._nudge(0.20, 0.0, 0.0))
        b_clr = QPushButton("Clear")
        b_clr.clicked.connect(self._clear_selection)
        b_undo = QPushButton("Undo")
        b_undo.clicked.connect(self._do_undo)
        b_redo = QPushButton("Redo")
        b_redo.clicked.connect(self._do_redo)
        nudge_row.addWidget(b_py, 0, 0)
        nudge_row.addWidget(b_my, 0, 1)
        nudge_row.addWidget(b_px, 0, 2)
        nudge_row.addWidget(b_undo, 1, 0)
        nudge_row.addWidget(b_redo, 1, 1)
        nudge_row.addWidget(b_clr, 1, 2)
        pipe_lay.addLayout(nudge_row)
        lay.addWidget(pipe_box)

        # --- Maya Channel Box (Transform) ---
        xform_box = QGroupBox("Channel Box — Transform")
        xform_lay = QFormLayout(xform_box)
        xform_lay.setSpacing(5)
        self._item_name_lbl = QLabel("(none)")
        self._item_name_lbl.setStyleSheet("color: #f58a2e; font-weight: 600;")
        xform_lay.addRow("Active Item:", self._item_name_lbl)

        self._pos_spins: list[QDoubleSpinBox] = []
        pos_row = QHBoxLayout()
        pos_row.setSpacing(3)
        for axis in ("X", "Y", "Z"):
            sp = QDoubleSpinBox()
            sp.setButtonSymbols(QDoubleSpinBox.ButtonSymbols.NoButtons)
            sp.setRange(-1000.0, 1000.0)
            sp.setSingleStep(0.1)
            sp.setDecimals(2)
            sp.setPrefix(f"{axis} ")
            sp.setMinimumWidth(62)
            sp.valueChanged.connect(self._apply_transform_from_ui)
            self._pos_spins.append(sp)
            pos_row.addWidget(sp)
        xform_lay.addRow("Translate:", pos_row)

        self._scale_spins: list[QDoubleSpinBox] = []
        scl_row = QHBoxLayout()
        scl_row.setSpacing(3)
        for axis in ("X", "Y", "Z"):
            sp = QDoubleSpinBox()
            sp.setButtonSymbols(QDoubleSpinBox.ButtonSymbols.NoButtons)
            sp.setRange(0.05, 100.0)
            sp.setSingleStep(0.1)
            sp.setDecimals(2)
            sp.setValue(1.0)
            sp.setPrefix(f"{axis} ")
            sp.setMinimumWidth(62)
            sp.valueChanged.connect(self._apply_transform_from_ui)
            self._scale_spins.append(sp)
            scl_row.addWidget(sp)
        xform_lay.addRow("Scale:", scl_row)
        lay.addWidget(xform_box)

        # --- Maya Attribute Editor (PBR Material) ---
        mat_box = QGroupBox("Attribute Editor — PBR Material")
        mat_lay = QFormLayout(mat_box)
        mat_lay.setSpacing(6)

        self._color_btn = QPushButton("Base Albedo")
        self._color_btn.clicked.connect(self._pick_material_color)
        mat_lay.addRow("Albedo:", self._color_btn)

        self._metallic_slider = QSlider(Qt.Orientation.Horizontal)
        self._metallic_slider.setRange(0, 100)
        self._metallic_slider.valueChanged.connect(self._apply_material_from_ui)
        mat_lay.addRow("Metallic:", self._metallic_slider)

        self._roughness_slider = QSlider(Qt.Orientation.Horizontal)
        self._roughness_slider.setRange(4, 100)
        self._roughness_slider.valueChanged.connect(self._apply_material_from_ui)
        mat_lay.addRow("Roughness:", self._roughness_slider)
        lay.addWidget(mat_box)

        lay.addStretch()
        scroll.setWidget(container)
        return scroll

    def _build_bottom_panel(self) -> QTabWidget:
        tabs = QTabWidget()
        tabs.setMinimumHeight(110)

        # Tab 1: Output Log
        self._output_log = QPlainTextEdit()
        self._output_log.setReadOnly(True)
        tabs.addTab(self._output_log, "OUTPUT")

        # Tab 2: Live Python TD Script Console (Maya Script Editor + VS Code Terminal)
        repl_widget = QWidget()
        repl_lay = QVBoxLayout(repl_widget)
        repl_lay.setContentsMargins(6, 4, 6, 4)
        repl_lay.setSpacing(4)

        self._repl_out = QPlainTextEdit()
        self._repl_out.setReadOnly(True)
        self._repl_out.appendPlainText(
            "# MatCAD Python Script Console (globals: session, window, viewport)\n"
            "# Example: session.add_primitive('torus'); window.refresh_all()"
        )
        repl_lay.addWidget(self._repl_out, 1)

        in_row = QHBoxLayout()
        self._repl_input = QLineEdit()
        self._repl_input.setPlaceholderText(">>> Enter Python command and press Enter...")
        self._repl_input.returnPressed.connect(self._exec_python_repl)
        run_btn = QPushButton("Run")
        run_btn.setObjectName("PrimaryBtn")
        run_btn.clicked.connect(self._exec_python_repl)
        in_row.addWidget(self._repl_input, 1)
        in_row.addWidget(run_btn)
        repl_lay.addLayout(in_row)

        tabs.addTab(repl_widget, "PYTHON CONSOLE")
        return tabs

    def _build_status_bar(self) -> None:
        sb = QStatusBar(self)
        self.setStatusBar(sb)

        self._status_backend_btn = QPushButton("⚡ VULKAN 1.3")
        self._status_backend_btn.setObjectName("BackendBadge")
        self._status_backend_btn.setToolTip("Click to toggle Vulkan / DirectX 12 backend")
        self._status_backend_btn.clicked.connect(self._cycle_backend)
        sb.addWidget(self._status_backend_btn)

        self._status_msg = QLabel("Ready — Alt+LMB Orbit | LMB Pick | Drop OBJ/STL/glTF")
        sb.addWidget(self._status_msg, 1)

        self._status_sel = QLabel("Sel: 0v / 0e / 0f")
        sb.addPermanentWidget(self._status_sel)

        self._status_wp = QLabel("Workplane: XZ")
        sb.addPermanentWidget(self._status_wp)

        self._status_fps = QLabel("60.0 FPS")
        sb.addPermanentWidget(self._status_fps)

    # ------------------------------------------------------------------
    # Shortcuts & VS Code Command Palette
    # ------------------------------------------------------------------
    def _register_shortcuts_and_palette(self) -> None:
        QShortcut(QKeySequence("Escape"), self, self._clear_selection)

        self._commands = [
            PaletteCommand("Renderer", "Switch to Vulkan 1.3 Backend", "", lambda: self._switch_backend("vulkan")),
            PaletteCommand("Renderer", "Switch to DirectX 12 Backend (Windows)", "", lambda: self._switch_backend("dx12")),
            PaletteCommand("Shading", "PBR Metallic-Roughness", "1", lambda: self._set_shading("pbr")),
            PaletteCommand("Shading", "Modo Studio Clay", "2", lambda: self._set_shading("clay")),
            PaletteCommand("Shading", "Shaded + N-gon Wireframe", "3", lambda: self._set_shading("shaded_wire")),
            PaletteCommand("Shading", "Wireframe Only", "4", lambda: self._set_shading("wireframe")),
            PaletteCommand("Create", "Add Polygon Cube", "", lambda: self._add_primitive("cube")),
            PaletteCommand("Create", "Add UV Sphere", "", lambda: self._add_primitive("sphere")),
            PaletteCommand("Create", "Add Torus", "", lambda: self._add_primitive("torus")),
            PaletteCommand("Create", "Add N-gon Cylinder", "", lambda: self._add_primitive("cylinder")),
            PaletteCommand("Create", "Add Quad Plane", "", lambda: self._add_primitive("plane")),
            PaletteCommand("Preset", "Load Studio Trio Showcase", "", lambda: self._load_preset("studio")),
            PaletteCommand("Preset", "Load Starter Unit Cube", "", lambda: self._load_preset("cube")),
            PaletteCommand("Preset", "Load 100x Instanced Grid", "", lambda: self._load_preset("100x")),
            PaletteCommand("Preset", "Load 1M Triangle Stress Test", "", lambda: self._load_preset("1m")),
            PaletteCommand("Preset", "Load 10M Triangle Stress Test", "", lambda: self._load_preset("10m")),
            PaletteCommand("View", "Frame All Scene", "A", self._frame_all),
            PaletteCommand("View", "Frame Selected Item", "F", self._frame_selected),
            PaletteCommand("View", "Toggle Workplane Grid", "G", self._toggle_grid),
            PaletteCommand("View", "Toggle Falloff Heatmap", "H", self._toggle_heatmap),
            PaletteCommand("View", "Toggle Left Sidebar", "Ctrl+B", self._toggle_left_sidebar),
            PaletteCommand("View", "Toggle Bottom Console", "Ctrl+`", self._toggle_bottom_panel),
            PaletteCommand("File", "Import OBJ / STL / glTF / GLB...", "Ctrl+I", self._open_import_dialog),
            PaletteCommand("File", "Export Selected as GLB...", "", lambda: self._open_export_dialog("glb")),
            PaletteCommand("File", "Save Viewport Screenshot (.ppm)...", "Ctrl+Shift+S", self._save_screenshot_dialog),
            PaletteCommand("Edit", "Undo Delta", "Ctrl+Z", self._do_undo),
            PaletteCommand("Edit", "Redo Delta", "Ctrl+Shift+Z", self._do_redo),
        ]

    def _open_command_palette(self) -> None:
        dlg = CommandPaletteDialog(self._commands, self)
        pos = self.mapToGlobal(self.rect().topLeft())
        dlg.move(pos.x() + (self.width() - dlg.width()) // 2, pos.y() + 64)
        dlg.exec()

    # ------------------------------------------------------------------
    # Actions & State Sync
    # ------------------------------------------------------------------
    def refresh_all(self) -> None:
        self._refresh_outliner()
        self._refresh_channel_box()
        self._viewport.request_render()

    def _log(self, msg: str) -> None:
        ts = datetime.datetime.now().strftime("%H:%M:%S")
        self._output_log.appendPlainText(f"[{ts}] {msg}")
        self._status_msg.setText(msg)

    def _select_sidebar_tab(self, index: int) -> None:
        if not self._left_sidebar.isVisible():
            self._left_sidebar.setVisible(True)
        self._left_stack.setCurrentIndex(index)

    def _toggle_left_sidebar(self) -> None:
        self._left_sidebar.setVisible(not self._left_sidebar.isVisible())

    def _toggle_bottom_panel(self) -> None:
        self._bottom_panel.setVisible(not self._bottom_panel.isVisible())

    def _refresh_backend_ui(self) -> None:
        info = self._session.backend_info()
        b_key = info.get("backend", "vulkan")
        b_name = info.get("backend_name", "Vulkan")
        api_ver = info.get("api_version", "")
        adapter = info.get("adapter_name", "Unknown")

        self._status_backend_btn.setText(f"⚡ {b_name.upper()} {api_ver}")
        self._gpu_card.setText(
            f"<b>Active Backend:</b> {b_name} {api_ver}<br>"
            f"<b>GPU Adapter:</b> {adapter}<br>"
            f"<b>Qt Runtime:</b> PySide6 {qVersion()}<br>"
            f"<b>Available APIs:</b> {', '.join(_matcad_core.available_backends())}"
        )
        idx = self._backend_combo.findData(b_key)
        if idx >= 0:
            self._backend_combo.blockSignals(True)
            self._backend_combo.setCurrentIndex(idx)
            self._backend_combo.blockSignals(False)

    def _switch_backend(self, backend_key: str) -> None:
        try:
            self._session.switch_backend(backend_key)
            self._refresh_backend_ui()
            self._viewport.request_render()
            info = self._session.backend_info()
            self._log(f"Switched GPU backend to {info['backend_name']} ({info['adapter_name']})")
        except Exception as exc:
            self._refresh_backend_ui()
            self._log(f"Backend switch notice: {exc}")
            QMessageBox.information(self, "Graphics Backend", str(exc))

    def _cycle_backend(self) -> None:
        cur = self._session.backend_info().get("backend", "vulkan")
        nxt = "dx12" if cur == "vulkan" else "vulkan"
        self._switch_backend(nxt)

    def _set_shading(self, mode: str) -> None:
        self._session.set_shading_mode(mode)
        if mode in self._shading_btns:
            self._shading_btns[mode].setChecked(True)
        self._viewport.request_render()
        self._log(f"Shading mode: {mode}")

    def _load_preset(self, preset_id: str) -> None:
        self._session.load_preset(preset_id)
        idx = self._preset_combo.findData(preset_id)
        if idx >= 0:
            self._preset_combo.blockSignals(True)
            self._preset_combo.setCurrentIndex(idx)
            self._preset_combo.blockSignals(False)
        self.refresh_all()
        self._log(f"Loaded preset '{preset_id}' ({len(self._session.list_items())} items)")

    def _add_primitive(self, kind: str) -> None:
        self._session.add_primitive(kind)
        self.refresh_all()
        self._log(f"Created primitive: {kind}")

    def _frame_all(self) -> None:
        self._session.frame_scene()
        self._viewport.request_render()

    def _frame_selected(self) -> None:
        self._session.frame_selected()
        self._viewport.request_render()

    def _toggle_grid(self) -> None:
        self._btn_grid.setChecked(not self._btn_grid.isChecked())

    def _toggle_heatmap(self) -> None:
        self._btn_heatmap.setChecked(not self._btn_heatmap.isChecked())

    def _apply_render_flags(self, *_args) -> None:
        exposure = self._exposure_slider.value() / 100.0 if hasattr(self, "_exposure_slider") else 1.0
        self._session.set_render_flags(
            self._btn_grid.isChecked(),
            self._btn_prepass.isChecked(),
            self._btn_cull.isChecked(),
            self._btn_heatmap.isChecked(),
            exposure,
        )
        self._viewport.request_render()

    def _set_selection_mode(self, mode: str) -> None:
        self._session.set_selection_mode(mode)
        if mode in self._sel_mode_btns:
            self._sel_mode_btns[mode].setChecked(True)
        self._viewport.request_render()

    def _update_falloff(self, *_args) -> None:
        kind = self._falloff_combo.currentData() or "radial"
        self._session.set_falloff(kind, float(self._radius_spin.value()))
        self._viewport.request_render()

    def _clear_selection(self) -> None:
        self._session.clear_component_selection()
        self._update_sel_labels()
        self._viewport.request_render()

    def _nudge(self, dx: float, dy: float, dz: float) -> None:
        if self._session.nudge_selection(dx, dy, dz):
            self._viewport.request_render()
            self._log(f"Translated selection ({dx:+.2f}, {dy:+.2f}, {dz:+.2f}) — dirty-chunk GPU sync queued")

    def _do_undo(self) -> None:
        if self._session.undo():
            self._viewport.request_render()
            self._log(f"Undo applied (depth={self._session.undo_depth()})")

    def _do_redo(self) -> None:
        if self._session.redo():
            self._viewport.request_render()
            self._log(f"Redo applied (depth={self._session.undo_depth()})")

    def _update_sel_labels(self) -> None:
        c = self._session.selection_counts()
        txt = f"{c['vertices']}v / {c['edges']}e / {c['faces']}f"
        self._sel_summary.setText(f"Selected: {txt}  (Shift+Click adds)")
        self._status_sel.setText(f"Sel: {txt}")

    def _refresh_outliner(self) -> None:
        self._syncing_ui = True
        self._outliner.clear()
        filt = self._outliner_filter.text().strip().lower()
        items = self._session.list_items()
        # Cap tree rows for 2500-instance stress benchmarks so Outliner remains instant
        display_limit = 200
        shown = 0
        for item in items:
            if filt and filt not in item["name"].lower():
                continue
            if shown >= display_limit:
                more = QTreeWidgetItem([f"... ({len(items) - shown} more instances)", ""])
                more.setFlags(Qt.ItemFlag.NoItemFlags)
                self._outliner.addTopLevelItem(more)
                break
            row = QTreeWidgetItem([item["name"], f"{item['tris']:,}"])
            row.setData(0, Qt.ItemDataRole.UserRole, int(item["id"]))
            row.setFlags(row.flags() | Qt.ItemFlag.ItemIsUserCheckable)
            row.setCheckState(0, Qt.CheckState.Checked if item["visible"] else Qt.CheckState.Unchecked)
            self._outliner.addTopLevelItem(row)
            if item["selected"]:
                row.setSelected(True)
            shown += 1
        self._syncing_ui = False

    def _on_outliner_clicked(self, item: QTreeWidgetItem, _col: int) -> None:
        raw_id = item.data(0, Qt.ItemDataRole.UserRole)
        if raw_id is not None:
            self._session.select_item(int(raw_id))
            self._refresh_channel_box()
            self._update_sel_labels()
            self._viewport.request_render()

    def _on_outliner_changed(self, item: QTreeWidgetItem, col: int) -> None:
        if self._syncing_ui or col != 0:
            return
        raw_id = item.data(0, Qt.ItemDataRole.UserRole)
        if raw_id is not None:
            vis = item.checkState(0) == Qt.CheckState.Checked
            self._session.set_item_visible(int(raw_id), vis)
            self._viewport.request_render()

    def _refresh_channel_box(self) -> None:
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
        self._viewport.request_render()

    def _pick_material_color(self) -> None:
        initial = QColor.fromRgbF(*self._current_color)
        chosen = QColorDialog.getColor(initial, self, "Select PBR Base Color")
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
        metallic = self._metallic_slider.value() / 100.0
        roughness = self._roughness_slider.value() / 100.0
        self._session.set_item_material(sel_id, r, g, b, metallic, roughness)
        self._viewport.request_render()

    def _on_stats_updated(self, stats: dict) -> None:
        self._status_fps.setText(f"{stats.get('fps', 0.0):.1f} FPS")

    def _on_pick_completed(self, res: dict) -> None:
        self._update_sel_labels()
        self._refresh_outliner()
        self._refresh_channel_box()
        if res.get("hit"):
            self._log(
                f"Picked '{res.get('item_name', '')}' in {res.get('pick_ms', 0.0):.2f} ms "
                f"({res.get('vertices', 0)}v / {res.get('edges', 0)}e / {res.get('faces', 0)}f)"
            )

    def _on_files_dropped(self, paths: list[str]) -> None:
        for p in paths:
            self._session.enqueue_import(p)
            self._log(f"Queued background import: {Path(p).name}")

    def _dispatch_startup_files(self) -> None:
        for p in self._startup_files:
            self._session.enqueue_import(p)
            self._log(f"Queued CLI import: {p}")

    def _open_import_dialog(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self,
            "Import 3D Mesh (OBJ / STL / glTF / GLB)",
            "",
            "3D Meshes (*.obj *.stl *.gltf *.glb);;All Files (*)",
        )
        if path:
            self._session.enqueue_import(path)
            self._log(f"Loading '{Path(path).name}' in C++ background thread...")

    def _open_export_dialog(self, ext: str) -> None:
        path, _ = QFileDialog.getSaveFileName(
            self,
            f"Export Selected Mesh (.{ext})",
            f"matcad_mesh.{ext}",
            f"{ext.upper()} Files (*.{ext})",
        )
        if path:
            try:
                self._session.enqueue_export_selected(path)
                self._log(f"Exporting '{Path(path).name}' in background...")
            except Exception as exc:
                self._log(f"Export error: {exc}")

    def _save_screenshot_dialog(self) -> None:
        path, _ = QFileDialog.getSaveFileName(
            self, "Save Viewport Screenshot", "matcad_viewport.ppm", "PPM Image (*.ppm)"
        )
        if path:
            self._viewport.render_now()
            self._session.save_screenshot_ppm(path)
            self._log(f"Saved viewport screenshot to {path}")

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
        env = {"session": self._session, "window": self, "viewport": self._viewport}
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
            self._viewport.request_render()
        except Exception:
            self._repl_out.appendPlainText(traceback.format_exc().rstrip())

    def _show_about(self) -> None:
        info = self._session.backend_info()
        QMessageBox.about(
            self,
            "About MatCAD",
            f"<b>MatCAD v0.2.0</b><br>"
            f"Qt {qVersion()} (PySide6) + C++20 Core + Vulkan 1.3 &amp; DirectX 12<br><br>"
            f"Active GPU: {info['backend_name']} {info['api_version']} — {info['adapter_name']}<br>"
            f"Controls: Alt+LMB Orbit | Alt+MMB Pan | Alt+RMB/Wheel Zoom | LMB Pick | Ctrl+Shift+P Command Palette",
        )
