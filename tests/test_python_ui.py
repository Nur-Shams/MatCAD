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
    splash = MatCadSplashScreen(version="0.3.0")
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

    # Equal-width left rail & Selection toolset box in Basic tab
    widths = [b.width() for b in win.rail_buttons]
    assert len(widths) == len(MODO_TOOL_TABS)
    assert all(w == widths[0] and w >= 78 for w in widths)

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

    # Test independent Console Show/Hide
    win._set_cmd_history_visible(False)
    assert win._bottom_drawer.isVisible() and win._bottom_drawer.count() == 1
    win._set_python_script_visible(False)
    assert not win._bottom_drawer.isVisible()
    win._set_cmd_history_visible(True)
    win._set_python_script_visible(True)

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
