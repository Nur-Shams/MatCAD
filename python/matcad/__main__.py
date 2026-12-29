"""CLI entry point for MatCAD (Qt 6.10.3 + C++20 + Vulkan / DirectX 12)."""

from __future__ import annotations

import argparse
import sys

from PySide6.QtWidgets import QApplication

from . import _matcad_core
from .main_window import MatCadMainWindow


def _run_headless_bench(preset: str, backend: str, screenshot: str | None) -> int:
    session = _matcad_core.EngineSession(1280, 720, backend)
    info = session.backend_info()
    print(f"=== MatCAD Python/C++20 Headless Benchmark ===")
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
        choices=["vulkan", "dx12", "auto"],
        default="vulkan",
        help="Graphics backend (default: vulkan; dx12 available on Windows)",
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
        return _run_headless_bench(args.preset, args.backend, args.screenshot)

    app = QApplication(sys.argv)
    app.setApplicationName("MatCAD")
    app.setOrganizationName("MatCAD")

    window = MatCadMainWindow(
        backend=args.backend,
        preset=args.preset,
        startup_files=args.open,
    )
    window.show()
    window.viewport.render_now()
    return app.exec()


if __name__ == "__main__":
    raise SystemExit(main())
