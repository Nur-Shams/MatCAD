"""Automated pytest verification for MatCAD v0.3.0 Phase 2 (Gizmos, Selection Toolset, Direct Modeling, Qt 6.10.3)."""

from __future__ import annotations

import os
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import pytest
from PySide6.QtCore import qVersion
from PySide6.QtWidgets import QApplication, QGroupBox

from matcad import _matcad_core
from matcad.__main__ import resolve_shader_dir
from matcad.main_window import MatCadMainWindow
from matcad.modo_tools import MODO_TOOL_TABS, all_modo_tools
from matcad.pie_menu import ModoPieMenu
from matcad.preferences import AppSettings, PreferencesDialog
from matcad.splash import MatCadSplashScreen, resolve_splash_image
from matcad.theme import UI_THEMES, VIEWPORT_BG_THEMES


@pytest.fixture(scope="module")
def qapp():
    app = QApplication.instance() or QApplication(sys.argv)
    yield app


def test_qt_version_is_6_10_3():
    assert qVersion() == "6.10.3"


def test_modo_tool_tabs_and_phase2_live():
    tab_names = [name for name, _ in MODO_TOOL_TABS]
    for expected in ("Basic", "Mesh Edit", "Vertex", "Edge", "Polygon", "Duplicate", "Deform", "Sculpt", "UV", "Snaps"):
        assert expected in tab_names
    tools = all_modo_tools()
    live_tools = [t for t in tools if t.implemented]
    assert len(tools) >= 75
    assert len(live_tools) >= 55


def test_splash_and_pie_menu(qapp):
    img = resolve_splash_image()
    assert img is not None and img.exists()
    splash = MatCadSplashScreen(version="0.4.0")
    splash.set_progress(0.65, "Testing splash progress...")
    pix = splash.grab()
    assert pix.width() == 760 and pix.height() == 428
    splash.close()

    pie = ModoPieMenu("PIE", [("Top", lambda: None), ("Persp", lambda: None)])
    ppix = pie.grab()
    assert ppix.width() == 310 and ppix.height() == 310
    pie.close()


def test_phase2_gizmos_selection_and_modeling_ops(tmp_path: Path):
    session = _matcad_core.EngineSession(320, 180, "auto", resolve_shader_dir())
    info = session.backend_info()
    assert info["backend"] in ("vulkan", "dx12")
    assert info["device_local_vram"] is True

    # 1. Item Mode Move / Rotate / Scale / Combined Gizmo Drag + Undo/Redo
    session.set_selection_mode("item")
    for tool in ("move", "rotate", "scale", "combined"):
        session.set_transform_tool(tool)
        g = session.get_gizmo_screen_data(0, 800.0, 600.0)
        assert g["visible"] is True
        assert g["tool"] == tool

    before_pos = list(session.list_items()[0]["position"])
    assert session.begin_gizmo_drag(0, "move_y", 0.0, 0.0, 16.0 / 9.0)
    upd = session.update_gizmo_drag(0, 0.0, 0.25, 16.0 / 9.0, False)
    assert upd["ok"] is True
    assert session.end_gizmo_drag(True)
    after_pos = list(session.list_items()[0]["position"])
    assert after_pos[1] != pytest.approx(before_pos[1])
    assert session.undo_depth() >= 1
    assert session.undo()
    assert session.list_items()[0]["position"][1] == pytest.approx(before_pos[1], abs=1e-4)
    assert session.redo()

    # 2. Component Selection Toolset (Box Select, All, Invert, Grow, Shrink, Loop, Ring, Convert, Saved Sets)
    session.load_preset("cube")
    session.set_selection_mode("polygon")
    c_all = session.select_all()
    assert c_all["faces"] == 6
    session.save_selection_set("all_polys")
    assert len(session.list_selection_sets()) == 1

    c_edge = session.convert_selection("edge")
    assert c_edge["edges"] == 12
    c_vert = session.convert_selection("vertex")
    assert c_vert["vertices"] == 8

    # Box select entire cube in Vertex mode
    session.clear_component_selection()
    box_res = session.box_select(0, -1.0, -1.0, 1.0, 1.0, 16.0 / 9.0, "replace")
    assert box_res["vertices"] == 8

    # Gizmo visible in Vertex mode & drag works with Undo
    session.set_transform_tool("combined")
    g_vert = session.get_gizmo_screen_data(0, 800.0, 600.0)
    assert g_vert["visible"] is True
    assert session.begin_gizmo_drag(0, "scale_uniform", 0.0, 0.0, 16.0 / 9.0)
    assert session.update_gizmo_drag(0, 0.2, 0.2, 16.0 / 9.0, False)["ok"]
    assert session.end_gizmo_drag(True)
    assert session.undo()

    # 3. Phase 2 Direct Modeling Ops + Catmull-Clark Sub-D + GPU Instance Array + Workplanes
    assert session.restore_selection_set("all_polys")
    for op_name, params in [
        ("poly.extrude", {"shift": 0.2}),
        ("poly.inset", {"inset": 0.06}),
        ("edge.bevel", {"inset": 0.04, "segments": 2}),
        ("edit.loop_slice", {"count": 1}),
        ("poly.spikey", {"strength": 0.1}),
        ("poly.triple", {}),
        ("def.push", {"distance": 0.05}),
        ("def.smooth", {"iterations": 2, "strength": 0.4}),
        ("def.twist", {"angle": 30.0, "axis": 1}),
        ("poly.subdivide", {"levels": 1}),
        ("edit.cleanup", {"distance": 0.001}),
    ]:
        r = session.run_modeling_op(op_name, params)
        assert r["ok"], f"{op_name} failed: {r}"

    # Undo back cleanly and test Sub-D Tab toggle + GPU Instance Clone + Workplane
    assert session.undo()
    subd_on = session.toggle_subd_preview(2)
    assert subd_on["ok"] and subd_on["subd_active"] is True
    subd_off = session.toggle_subd_preview(2)
    assert subd_off["ok"] and subd_off["subd_active"] is False

    before_cnt = len(session.list_items())
    inst_res = session.run_modeling_op("dup.instance", {"count": 3, "offset_x": 1.5})
    assert inst_res["ok"]
    assert len(session.list_items()) == before_cnt + 3

    session.align_workplane_to_view(0)
    session.save_workplane("cam_wp")
    assert "cam_wp" in session.list_workplanes()
    session.reset_workplane()

    # Render zero-copy memoryview across multi-viewport panes
    rgba, w, h, stats = session.render_frame()
    assert isinstance(rgba, memoryview)
    assert (w, h) == (320, 180)
    assert stats["triangles"] > 100

    ppm = tmp_path / "shot.ppm"
    session.save_screenshot_ppm(str(ppm))
    assert ppm.exists() and ppm.stat().st_size > 1000


def test_modo_maya_mainwindow_phase2_ui(qapp, tmp_path: Path):
    win = MatCadMainWindow(backend="auto", preset="studio", shader_dir=resolve_shader_dir())
    win.resize(1440, 860)
    win.show()
    qapp.processEvents()

    # Equal-width Blender-style vertical icon rail (36px rail, 30x28 buttons, 18x18 icons) & Selection toolset box in Basic tab
    widths = [b.width() for b in win.rail_buttons]
    assert len(widths) == len(MODO_TOOL_TABS)
    assert all(w == widths[0] and 24 <= w <= 34 for w in widths)
    from PySide6.QtCore import Qt
    for b, (tab_name, _) in zip(win.rail_buttons, MODO_TOOL_TABS):
        assert b.toolButtonStyle() == Qt.ToolButtonStyle.ToolButtonIconOnly
        assert not b.icon().isNull()
        assert b.iconSize().width() == 18 and b.iconSize().height() == 18
        assert tab_name in b.toolTip()

    basic_page = win._tool_pages.widget(0)
    boxes = basic_page.findChildren(QGroupBox, "ToolsetBox")
    assert len(boxes) >= 3

    # Test gizmo switching Q/W/E/R/Y across Item / Poly / Edge / Vert
    for mode in ("item", "polygon", "edge", "vertex"):
        win._set_selection_mode(mode)
        assert win.session.get_selection_mode() == mode
    win._set_selection_mode("item")
    for giz in ("move", "rotate", "scale", "combined", "none"):
        win._set_gizmo_tool(giz)
        assert win.session.get_transform_tool() == giz
    win._set_gizmo_tool("combined")

    # Test Quad viewport rendering with gizmo visible
    win._set_viewport_layout("quad")
    qapp.processEvents()
    win.render_visible_viewports()
    assert all(p.isVisible() for p in win.viewport_panes)

    # Test independent Console Show/Hide (hidden by default to maximize viewport)
    assert not win._bottom_drawer.isVisible()
    assert not win._btn_toggle_cmd.isChecked()
    assert not win._btn_toggle_py.isChecked()
    win._set_cmd_history_visible(True)
    assert win._bottom_drawer.isVisible() and win._bottom_drawer.count() == 1
    win._set_python_script_visible(True)
    assert win._bottom_drawer.isVisible() and win._bottom_drawer.count() == 2
    win._set_cmd_history_visible(False)
    assert win._bottom_drawer.isVisible() and win._bottom_drawer.count() == 1
    win._set_python_script_visible(False)
    assert not win._bottom_drawer.isVisible()

    # Test Preferences + Themes
    for theme_key in UI_THEMES:
        s = win.settings.copy()
        s.ui_theme = theme_key
        win._apply_settings(s, allow_backend_switch=False)
    assert len(VIEWPORT_BG_THEMES) == 5

    dlg = PreferencesDialog(win.settings, win.session.backend_info(), lambda _s: None, 0, win)
    assert isinstance(dlg.collect_settings(), AppSettings)
    dlg.close()

    # New Phase 2 primitives Cone & Capsule
    before = len(win.session.list_items())
    win._add_primitive("cone")
    win._add_primitive("capsule")
    assert len(win.session.list_items()) == before + 2

    pixmap = win.grab()
    out_png = tmp_path / "matcad_phase2_ui.png"
    assert pixmap.save(str(out_png))
    assert out_png.exists() and out_png.stat().st_size > 5000

    win.close()


def test_14_fixes_and_improvements(qapp):
    from PySide6.QtCore import Qt
    from PySide6.QtWidgets import QComboBox, QFrame, QToolButton
    from matcad.icons import ensure_chevron_assets
    from matcad.viewport_settings import ViewportSettingsDialog

    win = MatCadMainWindow(backend="auto", preset="studio", shader_dir=resolve_shader_dir())
    win.resize(1440, 860)
    win.show()
    qapp.processEvents()

    # 1. Mode & Gizmo buttons use crisp non-null vector icons
    for btn in list(win._mode_btns.values()) + list(win._gizmo_btns.values()):
        assert not btn.icon().isNull(), f"Missing icon on {btn.toolTip()}"
        assert btn.toolButtonStyle() == Qt.ToolButtonStyle.ToolButtonIconOnly

    # 2 & 8. Dropdown chevron PNG assets exist & QComboBox::down-arrow wired; Snap is a dropdown
    chev_l, chev_b = ensure_chevron_assets()
    assert chev_l.exists() and chev_b.exists()
    assert "chevron_down_light.png" in win.styleSheet()
    assert isinstance(win._snap_combo, QComboBox)
    assert win._snap_combo.count() == 4

    # 3. No top-level Presets menu; Help has Scene Presets; Modes bar has no preset/split controls
    menu_titles = [a.text() for a in win._menu_bar.actions()]
    assert "&Presets" not in menu_titles
    help_act = next(a for a in win._menu_bar.actions() if a.text() == "&Help")
    help_subtitles = [a.text() for a in help_act.menu().actions() if a.text()]
    assert "Scene Presets" in help_subtitles
    assert not hasattr(win, "_preset_combo")
    assert not hasattr(win, "_vp_layout_btns")

    # Zero orange hexes in active UI stylesheet & default selection color is light blue
    ss_low = win.styleSheet().lower()
    for bad_hex in ("#f0821e", "#d97218", "#ff8c1a"):
        assert bad_hex not in ss_low, f"Unexpected orange hex {bad_hex} in stylesheet"
    assert win.settings.selection_color.lower() == "#5cb8ff"

    # Toolbar height matches top menu bar height & maximized viewport area at 1440x860
    assert win._modes_bar.height() == win._top_bar.height()
    assert not win._bottom_drawer.isVisible()
    c0 = win.viewport_panes[0].canvas
    assert c0.width() >= 1000 and c0.height() >= 740
    # Blender-style Solid viewport shading mode present & renders cleanly
    shading_keys = [win.viewport_panes[0]._shading_combo.itemData(i) for i in range(win.viewport_panes[0]._shading_combo.count())]
    assert "solid" in shading_keys
    win.viewport_panes[0].set_shading("solid")
    win.render_visible_viewports()
    win.viewport_panes[0].set_shading("pbr")

    # Active viewport split icons visible ONLY on active pane; Grid/Fit use icons; Max removed; Settings gear present
    win._set_viewport_layout("quad")
    qapp.processEvents()
    win._set_active_pane(1)
    qapp.processEvents()
    for p in win.viewport_panes:
        assert not hasattr(p, "_btn_max")
        assert hasattr(p, "_btn_settings") and not p._btn_settings.icon().isNull()
        assert p._btn_grid.toolButtonStyle() == Qt.ToolButtonStyle.ToolButtonIconOnly
        assert not p._btn_grid.icon().isNull()
        assert p._btn_fit.toolButtonStyle() == Qt.ToolButtonStyle.ToolButtonIconOnly
        assert not p._btn_fit.icon().isNull()
        assert p._split_box.isVisible() == (p.pane_id == 1)

    # 4. Per-viewport Settings dialog overrides pane 0 without touching pane 1
    vs_dlg = ViewportSettingsDialog(
        0,
        win.session.get_pane_settings(0),
        win.settings,
        lambda ovr: win.session.set_pane_settings(0, ovr),
        lambda: win.session.reset_pane_settings(0),
        win,
    )
    vs_dlg._g_disp.setChecked(True)
    vs_dlg._spin_vert.setValue(11.5)
    vs_dlg._spin_edge.setValue(3.4)
    vs_dlg._chk_aa.setChecked(False)
    vs_dlg._apply()
    p0_s = win.session.get_pane_settings(0)
    p1_s = win.session.get_pane_settings(1)
    assert p0_s["use_local_display"] is True
    assert p0_s["vertex_point_size"] == pytest.approx(11.5)
    assert p0_s["edge_thickness"] == pytest.approx(3.4)
    assert p0_s["edge_antialiasing"] is False
    assert p1_s["use_local_display"] is False
    assert p1_s["vertex_point_size"] != pytest.approx(11.5)
    vs_dlg.close()

    # 5 & 6. Item mode selection highlight + Vertex-only picking (never switches items)
    win.session.load_preset("studio")
    win._set_selection_mode("item")
    sel_id = win.session.selected_item_id()
    assert sel_id is not None
    items = win.session.list_items()
    assert any(it["selected"] for it in items)

    win._set_selection_mode("vertex")
    active_before = win.session.selected_item_id()
    # Click across far corner / empty space — must NOT switch active item in Vertex mode
    win.session.pane_pick_at(0, 0.95, 0.95, 16.0 / 9.0, False, 1280.0, 720.0)
    assert win.session.selected_item_id() == active_before
    win.render_visible_viewports()

    # Global display settings roundtrip including FXAA toggle
    gs = win.settings.copy()
    gs.vertex_point_size = 8.0
    gs.edge_thickness = 2.5
    gs.edge_antialiasing = True
    win._apply_settings(gs, allow_backend_switch=False)
    gd = win.session.get_global_display_settings()
    assert gd["vertex_point_size"] == pytest.approx(8.0)
    assert gd["edge_thickness"] == pytest.approx(2.5)
    assert gd["edge_antialiasing"] is True

    # 7. Layout bar no longer has Pie / Preferences / Commands buttons
    layout_bar = win.findChild(QFrame, "ModoLayoutBar")
    assert layout_bar is not None
    lb_texts = [b.text() for b in layout_bar.findChildren(QToolButton)]
    for removed in ("Pie (Ctrl+Space)", "Preferences", "Commands"):
        assert removed not in lb_texts

    # 10. Dedicated layouts (Topology / UV / Paint / Shading / Setup / Animate / Render)
    win._switch_modo_layout("uv", "UV")
    qapp.processEvents()
    assert win._layout_btns["uv"].isChecked()
    assert win._uv_pane.isVisible()
    proj = win.session.project_active_mesh_uvs("box")
    assert proj["ok"] is True
    win._uv_pane.refresh_uvs()
    assert len(win.session.get_active_mesh_uvs()["edges"]) > 0

    win._switch_modo_layout("animate", "Deform")
    qapp.processEvents()
    assert win._layout_btns["animate"].isChecked()
    assert win._animate_bar.isVisible() and not win._uv_pane.isVisible()
    aid = win.session.selected_item_id()
    win._animate_bar.set_frame(1)
    win.session.set_item_position(aid, 0.0, 0.0, 0.0)
    win._animate_bar.set_keyframe_for_selected()
    win._animate_bar.set_frame(11)
    win.session.set_item_position(aid, 4.0, 2.0, 0.0)
    win._animate_bar.set_keyframe_for_selected()
    win._animate_bar.set_frame(6)
    mid_item = next(it for it in win.session.list_items() if it["id"] == aid)
    assert mid_item["position"][0] == pytest.approx(2.0, abs=1e-3)
    assert mid_item["position"][1] == pytest.approx(1.0, abs=1e-3)

    win._switch_modo_layout("render", "Basic")
    qapp.processEvents()
    assert win._render_bar.isVisible() and not win._animate_bar.isVisible()

    win._switch_modo_layout("paint", "Sculpt")
    qapp.processEvents()
    assert win._paint_bar.isVisible() and not win._render_bar.isVisible()

    win._switch_modo_layout("topology", "Mesh Edit")
    assert win.session.get_selection_mode() == "edge"
    win._switch_modo_layout("model", "Basic")

    # 12. Interactive Tool Handle begin -> drag -> cancel (reverts) -> begin -> commit (pushes undo)
    win.session.load_preset("cube")
    win._set_selection_mode("polygon")
    win.session.select_all()
    base_faces = win.session.list_items()[0]["faces"]
    start_res = win.session.begin_interactive_tool("poly.bevel", {"shift": 0.12, "inset": 0.06, "group": False})
    assert start_res["ok"] is True and win.session.is_interactive_tool_active()
    hdata = win.session.get_tool_handle_screen_data(0, 1280.0, 720.0)
    assert hdata["visible"] is True and hdata["has_primary"] is True
    assert win.session.begin_tool_handle_drag(0, "haul", 0.0, 0.0, 16.0 / 9.0)
    dres = win.session.update_tool_handle_drag(0, 0.15, 0.0, 16.0 / 9.0, False)
    assert dres["ok"] is True
    assert win.session.end_tool_handle_drag()["ok"] is True
    assert win.session.list_items()[0]["faces"] > base_faces

    # Cancel reverts completely
    assert win.session.cancel_interactive_tool()["ok"] is True
    assert not win.session.is_interactive_tool_active()
    assert win.session.list_items()[0]["faces"] == base_faces

    # Commit pushes onto undo stack
    win.session.select_all()
    assert win.session.begin_interactive_tool("poly.bevel", {"shift": 0.1, "inset": 0.05, "group": False})["ok"]
    undo_before = win.session.undo_depth()
    assert win.session.commit_interactive_tool()["ok"] is True
    assert win.session.undo_depth() == undo_before + 1
    assert win.session.list_items()[0]["faces"] > base_faces

    # 14. Frameless window chrome & unified single-row top bar (menus | layout tabs | min/max/close)
    assert bool(win.windowFlags() & Qt.WindowType.FramelessWindowHint)
    for attr in ("_btn_win_min", "_btn_win_max", "_btn_win_close"):
        b = getattr(win, attr)
        assert not b.icon().isNull()
    assert win._layout_bar.parent() is win._top_bar
    assert win._menu_bar.parent() is win._top_bar
    assert win._win_ctrl.parent() is win._top_bar
    assert win._menu_bar.geometry().right() < win._layout_bar.geometry().left()
    assert win._layout_bar.geometry().right() < win._win_ctrl.geometry().left()
    ext_btn = win._menu_bar.findChild(QToolButton, "qt_menubar_ext_button")
    assert ext_btn is None or not ext_btn.isVisible()
    for act in win._menu_bar.actions():
        assert win._menu_bar.actionGeometry(act).bottom() <= win._menu_bar.height(), act.text()

    win.close()


def test_scene_outliner_lighting_and_edge_fixes(qapp):
    from PySide6.QtGui import QColor
    from matcad.viewport_settings import ViewportSettingsDialog

    win = MatCadMainWindow(backend="auto", preset="studio", shader_dir=resolve_shader_dir())
    win.resize(1440, 860)
    win.show()
    qapp.processEvents()

    # 1. Item mode empty-space deselect clears selection box/highlight/gizmo, keeps faded Outliner row
    win._set_selection_mode("item")
    win._set_gizmo_tool("move")
    active_id = win.session.selected_item_id()
    assert active_id is not None
    res = win.session.pane_pick_at(0, 0.98, 0.98, 16.0 / 9.0, False, 1024.0, 768.0)
    assert res["hit"] is False and res["items"] == 0
    assert win.session.get_gizmo_screen_data(0, 1024.0, 768.0)["visible"] is False
    items = win.session.list_items()
    act_item = next(it for it in items if it["id"] == active_id)
    assert act_item["selected"] is False
    assert act_item["active"] is True

    win._refresh_item_list()
    root = win._item_tree.topLevelItem(0)
    assert root is not None and root.text(0) == "Scene Collection"
    col_node = root.child(0)
    assert col_node is not None and col_node.text(0) == "Collection"
    found_faded = False
    found_cam = False
    found_light = False
    for i in range(col_node.childCount()):
        ch = col_node.child(i)
        if ch.text(0) == "Camera":
            found_cam = True
        elif ch.text(0) == "Key Light":
            found_light = True
        data = ch.data(0, 0x0100)  # Qt.ItemDataRole.UserRole
        if isinstance(data, tuple) and data == ("item", active_id):
            bg = ch.background(0).color()
            found_faded = (bg.alpha() > 0 and bg.blue() > bg.red())
    assert found_cam and found_light and found_faded

    # 2. Selection box toggle & color override
    win.session.select_item(active_id)
    win.session.set_pane_settings(0, {
        "use_local_display": True,
        "show_selection_box": False,
        "selection_box_color": [0.2, 0.9, 0.6],
    })
    ps = win.session.get_pane_settings(0)
    assert ps["show_selection_box"] is False
    assert ps["selection_box_color"][1] == pytest.approx(0.9, abs=1e-3)
    win.render_visible_viewports()

    # 3. Collection create / active / eye / render camera toggles
    cid2 = win.session.create_collection("Props")
    win.session.set_item_collection(active_id, cid2)
    win.session.set_collection_visible(cid2, False)
    it2 = next(it for it in win.session.list_items() if it["id"] == active_id)
    assert it2["effective_visible"] is False
    win.session.set_collection_visible(cid2, True)
    win.session.set_collection_render_enabled(cid2, False)
    assert any(c["id"] == cid2 and not c["render_enabled"] for c in win.session.list_collections())
    win.session.set_collection_active(cid2, False)
    it2 = next(it for it in win.session.list_items() if it["id"] == active_id)
    assert it2["effective_visible"] is False
    win.session.set_collection_active(cid2, True)
    win.session.set_item_render_enabled(active_id, False)
    it2 = next(it for it in win.session.list_items() if it["id"] == active_id)
    assert it2["render_enabled"] is False
    lights = win.session.list_lights()
    assert len(lights) >= 1
    win.session.set_light_visible(lights[0]["id"], False)
    win.session.set_light_render_enabled(lights[0]["id"], False)
    assert win.session.list_lights()[0]["visible"] is False
    assert win.session.list_lights()[0]["render_enabled"] is False

    # 4. Global & local viewport lighting controls + ViewportSettingsDialog
    win.session.set_global_lighting_settings({
        "key_intensity": 1.4,
        "ambient_strength": 0.5,
        "specular_strength": 0.2,
        "ao_strength": 0.15,
        "light_azimuth_deg": 30.0,
        "light_elevation_deg": 60.0,
    })
    gl = win.session.get_global_lighting_settings()
    assert gl["key_intensity"] == pytest.approx(1.4, abs=1e-3)
    assert gl["specular_strength"] == pytest.approx(0.2, abs=1e-3)

    vs = ViewportSettingsDialog(
        0, win.session.get_pane_settings(0), win.settings,
        lambda ovr: win.session.set_pane_settings(0, ovr),
        lambda: win.session.reset_pane_settings(0),
        win,
    )
    vs._g_light.setChecked(True)
    vs._spin_spec.setValue(0.10)
    vs._apply()
    assert win.session.get_pane_settings(0)["use_local_lighting"] is True
    assert win.session.get_pane_settings(0)["specular_strength"] == pytest.approx(0.10, abs=1e-3)
    vs.close()

    # 5. Solid Polygon mode, zoomed-out Edge mode, and GPU overlays path
    win.session.load_preset("studio")
    win.viewport_panes[0].set_shading("solid")
    win._set_selection_mode("polygon")
    win.render_visible_viewports()

    win._set_selection_mode("edge")
    win.session.pane_camera_zoom(0, -4500.0)
    win.render_visible_viewports()

    win.session.pane_frame_scene(0)
    win._set_selection_mode("item")
    win._set_gizmo_tool("combined")
    mv, rw, rh, stats = win.session.render_pane(0, 640, 360, True)
    assert rw == 640 and rh == 360 and len(mv) == 640 * 360 * 4
    assert stats["triangles"] > 0

    win.close()


def test_item_deletion_confirmation_and_undo(qapp, monkeypatch):
    from PySide6.QtWidgets import QMessageBox

    win = MatCadMainWindow(backend="auto", preset="studio", shader_dir=resolve_shader_dir())
    win.resize(1440, 860)
    win.show()
    qapp.processEvents()

    # Minus button exists at the left of the Items toolbar with a non-null icon and active state
    assert hasattr(win, "_btn_del_item") and not win._btn_del_item.icon().isNull()
    win._set_selection_mode("item")
    win.refresh_all()
    assert win._btn_del_item.isEnabled()

    # Deselecting disables the minus button
    win._clear_selection()
    assert not win._btn_del_item.isEnabled()

    # Re-select an item and verify cancel leaves scene intact
    initial_items = win.session.list_items()
    assert len(initial_items) >= 2
    target = initial_items[0]
    win.session.select_item(target["id"])
    win.refresh_all()
    assert win._btn_del_item.isEnabled()

    seen_calls = []

    def fake_confirm_cancel(targets):
        seen_calls.append(("cancel", [t["name"] for t in targets]))
        return False

    monkeypatch.setattr(win, "_confirm_delete_items", fake_confirm_cancel)
    assert win._request_delete_selected_items(from_outliner=True, confirm=True) is False
    assert len(win.session.list_items()) == len(initial_items)
    assert seen_calls[-1] == ("cancel", [target["name"]])

    # Focus guard: Delete in filter box must NOT trigger deletion
    win._item_filter.setFocus()
    qapp.processEvents()
    called_before = len(seen_calls)
    win._on_delete_pressed()
    assert len(seen_calls) == called_before
    assert len(win.session.list_items()) == len(initial_items)

    # Mode guard: Delete in Polygon mode with viewport focus must NOT delete the whole item
    win._set_selection_mode("polygon")
    win.viewport_panes[0].canvas.setFocus()
    qapp.processEvents()
    win._on_delete_pressed()
    assert len(seen_calls) == called_before
    assert len(win.session.list_items()) == len(initial_items)

    # Confirm via QMessageBox monkeypatch (Delete button clicked) -> deletes item, Undo restores & selects, Redo re-deletes
    monkeypatch.undo()
    monkeypatch.setattr(QMessageBox, "exec", lambda self: (self.clickedButton() or self.buttons()[0], 0)[1])
    orig_add_button = QMessageBox.addButton
    created_boxes = []

    def spy_add_button(self, text, role):
        btn = orig_add_button(self, text, role)
        created_boxes.append((self, text, btn))
        return btn

    def fake_exec(self):
        # Verify single-item dialog text & Undo hint, then click "Delete"
        assert target["name"] in self.text()
        assert "Undo" in self.informativeText()
        del_btn = next(b for bx, t, b in created_boxes if bx is self and t == "Delete")
        self._fake_clicked = del_btn
        return 0

    monkeypatch.setattr(QMessageBox, "addButton", spy_add_button)
    monkeypatch.setattr(QMessageBox, "exec", fake_exec)
    monkeypatch.setattr(QMessageBox, "clickedButton", lambda self: getattr(self, "_fake_clicked", None))

    win._set_selection_mode("item")
    assert win._request_delete_selected_items(from_outliner=False, confirm=True) is True
    assert len(win.session.list_items()) == len(initial_items) - 1
    assert all(it["id"] != target["id"] for it in win.session.list_items())

    win._do_undo()
    after_undo = win.session.list_items()
    assert len(after_undo) == len(initial_items)
    restored = next(it for it in after_undo if it["id"] == target["id"])
    assert restored["selected"] is True

    win._do_redo()
    assert len(win.session.list_items()) == len(initial_items) - 1

    win._do_undo()
    assert len(win.session.list_items()) == len(initial_items)
    win.close()



