"""CLI entry point for MatCAD (Qt 6.10.3 + C++20 + Vulkan / DirectX 12)."""

from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

from PySide6.QtWidgets import QApplication

from . import __version__, _matcad_core
from .main_window import MatCadMainWindow
from .splash import MatCadSplashScreen


def resolve_shader_dir() -> str:
    """Finds bundled SPIR-V and HLSL shaders both in dev checkouts and PyInstaller .exe bundles."""
    candidates: list[Path] = []
    meipass = getattr(sys, "_MEIPASS", None)
    if meipass:
        candidates.append(Path(meipass) / "shaders")
    if getattr(sys, "frozen", False):
        candidates.append(Path(sys.executable).resolve().parent / "shaders")
    repo_root = Path(__file__).resolve().parents[2]
    candidates.extend([
        repo_root / "build" / "shaders",
        repo_root / "shaders",
        Path.cwd() / "build" / "shaders",
        Path.cwd() / "shaders",
    ])
    for path in candidates:
        if path.exists():
            return str(path)
    return ""


def _run_headless_bench(preset: str, backend: str, screenshot: str | None) -> int:
    shader_dir = resolve_shader_dir()
    session = _matcad_core.EngineSession(1280, 720, backend, shader_dir)
    info = session.backend_info()
    print("=== MatCAD Python/C++20 Headless Benchmark ===")
    print(f"Backend: {info['backend_name']} {info['api_version']} ({info['adapter_name']})")
    session.load_preset(preset)
    _, w, h, stats = session.render_frame()
    print(
        f"Preset '{preset}' rendered {w}x{h}: {stats['draw_calls']} draws, "
        f"{stats['triangles']:,}/{stats['triangles_total']:,} tris, "
        f"{stats['visible_instances']}/{stats['total_instances']} inst visible, "
        f"cpu_prep={stats['cpu_prep_ms']:.2f} ms, frame={stats['frame_time_ms']:.2f} ms"
    )
    if screenshot:
        session.save_screenshot_ppm(screenshot)
        print(f"Saved screenshot: {screenshot}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        prog="matcad",
        description="MatCAD — Qt 6.10.3 + C++20 + Vulkan / DirectX 12 3D Direct-Modeling Studio",
    )
    parser.add_argument(
        "--backend",
        choices=["auto", "vulkan", "dx12"],
        default=None,
        help="Override Graphics backend (default: saved Preferences or auto)",
    )
    parser.add_argument(
        "--preset",
        choices=["studio", "cube", "100x", "1m", "10m"],
        default="studio",
        help="Initial scene preset",
    )
    parser.add_argument(
        "--open",
        action="append",
        default=[],
        help="Mesh file(s) (.obj/.stl/.gltf/.glb) to import on startup",
    )
    parser.add_argument(
        "--no-splash",
        action="store_true",
        help="Skip startup splash screen",
    )
    parser.add_argument(
        "--headless-bench",
        action="store_true",
        help="Run headless GPU render benchmark without opening the Qt window",
    )
    parser.add_argument(
        "--screenshot",
        default=None,
        help="Optional output .ppm screenshot path for --headless-bench",
    )
    args = parser.parse_args(argv)

    if args.headless_bench:
        return _run_headless_bench(args.preset, args.backend or "auto", args.screenshot)

    app = QApplication(sys.argv)
    app.setApplicationName("MatCAD")
    app.setOrganizationName("MatCAD")

    use_splash = (
        not args.no_splash
        and os.environ.get("QT_QPA_PLATFORM", "").lower() != "offscreen"
    )
    splash: MatCadSplashScreen | None = None
    if use_splash:
        splash = MatCadSplashScreen(version=__version__)
        splash.show()
        splash.set_progress(0.18, "Loading Qt 6.10.3 Modo/Maya Studio & Preferences...")

    def _on_progress(frac: float, msg: str) -> None:
        if splash is not None:
            splash.set_progress(frac, msg)

    window = MatCadMainWindow(
        backend=args.backend,
        preset=args.preset,
        startup_files=args.open,
        shader_dir=resolve_shader_dir(),
        progress_cb=_on_progress,
    )
    if splash is not None:
        splash.set_progress(0.92, "Warming Vulkan 1.3 / DirectX 12 VRAM Viewport...")
    window.show()
    window.render_visible_viewports()
    if splash is not None:
        splash.set_progress(1.0, "Ready.")
        splash.close()
        splash.deleteLater()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
