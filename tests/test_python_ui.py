"""Automated pytest verification for MatCAD Qt 6.10.3 Modo/Maya UI and C++20 Vulkan/DX12 bindings."""

from __future__ import annotations

import os
import sys
from pathlib import Path

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")

import pytest
from PySide6.QtCore import qVersion
from PySide6.QtWidgets import QApplication

from matcad import _matcad_core
from matcad.__main__ import resolve_shader_dir
from matcad.main_window import MatCadMainWindow
from matcad.modo_tools import MODO_TOOL_TABS, all_modo_tools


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


def test_cpp_engine_session_gpu_and_dirty_chunks(tmp_path: Path):
    backends = _matcad_core.available_backends()
    assert len(backends) >= 1
    assert any(b in ("vulkan", "dx12") for b in backends)

    session = _matcad_core.EngineSession(320, 180, "auto", resolve_shader_dir())
    info = session.backend_info()
    assert info["backend"] in ("vulkan", "dx12")
    assert info["adapter_name"]

    rgba, w, h, stats1 = session.render_frame()
    assert (w, h) == (320, 180)
    assert len(rgba) == 320 * 180 * 4
    assert stats1["draw_calls"] == 4
    assert stats1["triangles"] > 1000

    # Test BVH ray picking & dirty-chunk translation + undo/redo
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


def test_modo_maya_mainwindow_qt_ui(qapp, tmp_path: Path):
    win = MatCadMainWindow(backend="auto", preset="studio", shader_dir=resolve_shader_dir())
    win.resize(1366, 768)
    win.show()
    qapp.processEvents()

    stats = win.viewport.render_now()
    assert stats["draw_calls"] == 4
    assert stats["triangles"] > 1000

    # Switch shading modes, apply Maya/Modo shader preset, activate planned & live Modo tools
    win._set_shading("clay")
    assert win.session.get_shading_mode() == "clay"
    win._apply_shader_preset("maya_blinn")

    before = len(win.session.list_items())
    win._add_primitive("torus")
    assert len(win.session.list_items()) == before + 1

    # Grab Qt window screenshot to verify the compact Modo + Maya UI renders cleanly
    pixmap = win.grab()
    assert pixmap.width() >= 1000
    assert pixmap.height() >= 600
    out_png = tmp_path / "matcad_modo_ui.png"
    assert pixmap.save(str(out_png))
    assert out_png.exists() and out_png.stat().st_size > 5000

    win.close()
