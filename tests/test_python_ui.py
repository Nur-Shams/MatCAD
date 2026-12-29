"""Automated pytest verification for MatCAD v0.2.1 Qt 6.10.3 Modo/Maya UI and C++20 VRAM engine."""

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
from matcad.preferences import AppSettings, PreferencesDialog
from matcad.splash import MatCadSplashScreen, resolve_splash_image
from matcad.theme import UI_THEMES, VIEWPORT_BG_THEMES


@pytest.fixture(scope="module")
def qapp():
    app = QApplication.instance() or QApplication(sys.argv)
    yield app


def test_qt_version_is_6_10_3():
    assert qVersion() == "6.10.3"


def test_modo_tool_tabs_registry_complete():
    tab_names = [name for name, _ in MODO_TOOL_TABS]
    for expected in ("Basic", "Mesh Edit", "Vertex", "Edge", "Polygon", "Duplicate", "Deform", "Sculpt", "UV", "Snaps"):
        assert expected in tab_names
    assert len(all_modo_tools()) >= 60


def test_splash_screen_and_artwork(qapp):
    img = resolve_splash_image()
    assert img is not None and img.exists()
    splash = MatCadSplashScreen(version="0.2.1")
    splash.set_progress(0.65, "Testing splash progress...")
    pix = splash.grab()
    assert pix.width() == 760 and pix.height() == 428
    splash.close()


def test_cpp_engine_vram_multiviewport_and_grid(tmp_path: Path):
    backends = _matcad_core.available_backends()
    assert len(backends) >= 1
    assert any(b in ("vulkan", "dx12") for b in backends)

    session = _matcad_core.EngineSession(320, 180, "auto", resolve_shader_dir())
    info = session.backend_info()
    assert info["backend"] in ("vulkan", "dx12")
    assert info["adapter_name"]
    assert info["device_local_vram"] is True

    # Zero-copy memoryview frame render on pane 0 (Perspective)
    rgba, w, h, stats1 = session.render_frame()
    assert isinstance(rgba, memoryview)
    assert (w, h) == (320, 180)
    assert len(rgba) == 320 * 180 * 4
    assert stats1["draw_calls"] == 4
    assert stats1["triangles"] > 1000

    # Multi-viewport Orthographic Top / Front / Right rendering sharing VRAM pool
    for pane_id, expected_view in [(1, "top"), (2, "front"), (3, "right")]:
        assert session.get_pane_view(pane_id) == expected_view
        mv, pw, ph, pstats = session.render_pane(pane_id, 240, 160)
        assert isinstance(mv, memoryview)
        assert (pw, ph) == (240, 160)
        assert pstats["full_uploads"] == 0  # Shared VRAM mesh pool — no re-uploads!
        assert pstats["triangles"] > 1000

    # Grid Finite vs Infinite + Viewport BG color
    session.set_grid_settings(False, 12.0, 0.25, 1.0, 10.0, 120.0, 0.85, True)
    g = session.get_grid_settings()
    assert g["infinite"] is False
    assert g["extent"] == pytest.approx(12.0)

    session.set_grid_settings(True, 10.0, 0.5, 2.0, 10.0, 180.0, 0.9, False)
    g2 = session.get_grid_settings()
    assert g2["infinite"] is True
    assert g2["show_axes"] is False

    session.set_viewport_bg(0.028, 0.048, 0.078)
    bg = session.get_viewport_bg()
    assert bg[2] == pytest.approx(0.078, abs=1e-4)

    # Test BVH ray picking & VRAM staging DMA dirty-chunk translation + undo/redo
    pick = session.pick_at(0.0, 0.0, False)
    assert pick["pick_ms"] >= 0.0
    assert session.nudge_selection(0.0, 0.25, 0.0)
    assert session.undo_depth() == 1
    _, _, _, stats2 = session.render_frame()
    assert stats2["full_uploads"] == 0
    assert stats2["partial_uploads"] >= 1
    assert session.undo()
    assert session.redo()

    # Test PPM screenshot export
    ppm = tmp_path / "shot.ppm"
    session.save_screenshot_ppm(str(ppm))
    assert ppm.exists() and ppm.stat().st_size > 1000


def test_modo_maya_mainwindow_v021_features(qapp, tmp_path: Path):
    win = MatCadMainWindow(backend="auto", preset="studio", shader_dir=resolve_shader_dir())
    win.resize(1400, 820)
    win.show()
    qapp.processEvents()

    # 1. Equal-width left tool rail buttons extending edge-to-edge
    widths = [b.width() for b in win.rail_buttons]
    assert len(widths) == len(MODO_TOOL_TABS)
    assert all(w == widths[0] and w >= 70 for w in widths)

    # 2. Toolset QGroupBox boundaries under Basic tab
    basic_page = win._tool_pages.widget(0)
    boxes = basic_page.findChildren(QGroupBox, "ToolsetBox")
    assert len(boxes) >= 3

    # 3. Single / Dual / Quad viewports
    stats = win.render_visible_viewports()
    assert stats["draw_calls"] == 4
    assert stats["triangles"] > 1000

    win._set_viewport_layout("dual")
    qapp.processEvents()
    assert win.viewport_panes[0].isVisible() and win.viewport_panes[1].isVisible()
    assert not win.viewport_panes[2].isVisible()

    win._set_viewport_layout("quad")
    qapp.processEvents()
    assert all(p.isVisible() for p in win.viewport_panes)
    win.render_visible_viewports()

    # 4. Show / Hide Command History and Python Script independently
    win._set_cmd_history_visible(False)
    assert win._bottom_drawer.isVisible()
    assert win._bottom_drawer.count() == 1
    win._set_python_script_visible(False)
    assert not win._bottom_drawer.isVisible()
    win._set_cmd_history_visible(True)
    win._set_python_script_visible(True)
    assert win._bottom_drawer.isVisible()
    assert win._bottom_drawer.count() == 2

    # 5. Preferences Dialog + all 3 UI themes & 5 Viewport BG themes
    for theme_key in UI_THEMES:
        s = win.settings.copy()
        s.ui_theme = theme_key
        s.viewport_bg_theme = "modo_blue" if theme_key == "modo_blue" else "modo_slate"
        win._apply_settings(s, allow_backend_switch=False)
        qapp.processEvents()
    assert len(VIEWPORT_BG_THEMES) == 5

    dlg = PreferencesDialog(
        settings=win.settings,
        backend_info=win.session.backend_info(),
        on_apply=lambda _s: None,
        initial_page=PreferencesDialog.PAGE_GRID,
        parent=win,
    )
    collected = dlg.collect_settings()
    assert isinstance(collected, AppSettings)
    dlg.close()

    # 6. Shading & primitive creation
    win._set_viewport_layout("single")
    win._set_shading("clay")
    assert win.session.get_shading_mode() == "clay"
    win._apply_shader_preset("maya_blinn")

    before = len(win.session.list_items())
    win._add_primitive("torus")
    assert len(win.session.list_items()) == before + 1

    # Grab Qt window screenshot
    pixmap = win.grab()
    assert pixmap.width() >= 1000
    assert pixmap.height() >= 600
    out_png = tmp_path / "matcad_v021_ui.png"
    assert pixmap.save(str(out_png))
    assert out_png.exists() and out_png.stat().st_size > 5000

    win.close()
