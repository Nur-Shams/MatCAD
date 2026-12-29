# MatCAD

A modern, high-performance, crash-resistant **3D direct-modeling DCC** built as a **Foundry Modo UI clone** with a subtle **Autodesk Maya** blend (shader themes, Channel Box, and Viewport 2.0 clarity), powered by a **C++20 core engine**, **Qt 6.10.3 (`PySide6`)**, and a **Vulkan 1.3** real-time viewport with an optional **DirectX 12** backend on Windows.

> **Mission:** Bring back the speed, compact minimal sizing, and direct-modeling ergonomics of **Foundry Modo** (**Layout Tabs, Modes Bar, 10-tab Tool Palette, Tool Properties, Tool Pipe, Shader Tree, Action Centers, Falloffs, Workplane**) blended with **Maya's** clean viewport & shader presets on a modern **C++20 + Vulkan 1.3 / DirectX 12** core.

---

## Architecture Highlights

| Layer | Technology | Why It Matters |
|---|---|---|
| **UI & Workspace Shell** | **Python + Qt 6.10.3 (`PySide6==6.10.3`)** | Authentic **Modo UI clone** with minimal DCC sizing (`10–11px` fonts, compact `19–22px` tabs & buttons): Top Layout Switcher, Modes Bar, 10-tab Left Tool Palette + Tool Properties, Items / Shader Tree / Properties / Tool Pipe / Lists right docks, and Maya+Modo shader presets. |
| **Core Modeling & Geometry** | **C++20 (`matcad_core`)** + `pybind11` | Native speed for n-gon Half-Edge topology (`SlotMap` generational handles—zero dangling pointers), linear BLAS/TLAS BVH picking, Tool Pipe, delta undo/redo, and multithreaded OBJ/STL/glTF I/O. |
| **Primary Viewport GPU API** | **Vulkan 1.3** (GLSL 450 -> SPIR-V) | Cross-platform HDR (`R16G16B16A16_SFLOAT`) forward PBR + Modo Clay + n-gon wireframe + infinite Workplane grid + ACES Filmic tonemap, hardware GPU instancing, and 256-vertex dirty-chunk partial uploads. |
| **Optional Windows GPU API** | **DirectX 12** (HLSL 5.1) | Runtime-selectable `--backend dx12` (or via Shelf / Status Bar / `Ctrl+Shift+P`) with 1-to-1 shader and render-graph parity on Windows. |

---

## Project Layout

```text
MatCAD/
├── CMakeLists.txt                   # C++20 build, SPIR-V shader compilation, pybind11 module, C++ tests & bench
├── pyproject.toml / requirements.txt # Python package metadata pinned to PySide6==6.10.3
├── shaders/
│   ├── glsl/                        # Vulkan GLSL 450 shaders (compiled to SPIR-V via glslc / glslangValidator)
│   └── hlsl/                        # DirectX 12 HLSL 5.1 shaders (1-to-1 parity on Windows)
├── cpp/
│   ├── include/matcad/              # Public C++20 headers (math, slot_map, mesh, bvh, scene, ops, io, RHI)
│   ├── src/
│   │   ├── math.cpp / mesh.cpp / bvh.cpp / scene.cpp / ops.cpp
│   │   ├── io_obj.cpp / io_stl.cpp / io_gltf.cpp / io_async.cpp
│   │   ├── render/                  # vulkan_backend.cpp, d3d12_backend.cpp, viewport_renderer.cpp
│   │   └── bindings/py_module.cpp   # pybind11 `_matcad_core` bridge to Python/Qt
│   └── tests/                       # C++ unit test runner (`matcad_tests`) & 1M/10M benchmark (`matcad_bench`)
├── python/matcad/
│   ├── main_window.py               # Maya + VS Code hybrid Qt 6.10.3 QMainWindow
│   ├── viewport.py                  # Vulkan / DirectX 12 Qt viewport widget + Maya/Modo nav + HUD
│   ├── command_palette.py           # VS Code Ctrl+Shift+P fuzzy Command Palette
│   ├── theme.py                     # Hybrid Maya + VS Code Dark+ QSS theme
│   └── __main__.py                  # CLI entry point (`python -m matcad`)
├── tests/test_python_ui.py          # Pytest verification of Qt 6.10.3 UI and C++20 Vulkan bindings
└── docs/
    ├── tool-pipe.md
    ├── renderer-eevee-plan.md
    └── testing-and-reliability.md
```

---

## Prerequisites & Build (Linux & Windows)

### 1. System Tools
- **C++20 Compiler**: GCC 13+ / Clang 16+ (Linux) or MSVC 2022 (Windows)
- **CMake 3.22+** & **Ninja**
- **Vulkan SDK** (`libvulkan-dev` + `glslc` on Linux; LunarG Vulkan SDK on Windows; Windows SDK provides DirectX 12 automatically)
- **Python 3.10–3.12**

### 2. Install Python Dependencies (Qt 6.10.3)
```bash
python3 -m pip install -r requirements.txt
```

### 3. Build C++20 Core, SPIR-V Shaders & Python Bindings
```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

### 4. Run Tests, Benchmarks, or Launch MatCAD
```bash
# C++20 core + Vulkan renderer unit tests
./build/matcad_tests

# Headless 1M / 10M triangle GPU instancing & BVH benchmark
./build/matcad_bench --preset 1m --backend vulkan
./build/matcad_bench --preset 10m --backend vulkan

# Python + Qt 6.10.3 UI & C++ binding tests
PYTHONPATH=python pytest -v

# Launch the Maya + VS Code Qt 6.10.3 desktop studio (Vulkan default; --backend dx12 on Windows)
PYTHONPATH=python python3 -m matcad
PYTHONPATH=python python3 -m matcad --backend dx12
```

---

## Controls (Maya / Modo / VS Code)

- **`Alt + LMB` drag:** Orbit camera
- **`Alt + MMB` drag (or `Alt + Shift + LMB`):** Pan camera
- **`Alt + RMB` drag / Mouse Wheel:** Dolly zoom
- **`LMB` click:** C++ BLAS/TLAS ray pick Vertex / Edge / Polygon / Item (`Shift + LMB` additive)
- **`1` / `2` / `3` / `4`:** PBR / Clay / Shaded+Wire / Wireframe
- **`A` / `F`:** Frame all / Frame selected
- **`G` / `H`:** Toggle Workplane Grid / Falloff Heatmap
- **`Ctrl + Z` / `Ctrl + Shift + Z`:** Delta Undo / Redo
- **`Ctrl + Shift + P`:** VS Code Command Palette
- **`Ctrl + B` / `` Ctrl + ` ``:** Toggle Left Sidebar / Bottom Output & Python Console
- **Drag & Drop:** Drop `.obj`, `.stl`, `.gltf`, or `.glb` directly onto the 3D viewport

## License

Licensed under the [Apache License 2.0](LICENSE).
