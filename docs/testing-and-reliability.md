# Testing & Reliability Strategy

MatCAD keeps all core geometry, BVH, Tool Pipe, and I/O logic in headless C++20 (`matcad_core`) so every algorithm is verified automatically in CI on both Linux and Windows:

1. **C++20 Core & Vulkan Unit Tests (`./build/matcad_tests`):**
   - Math ray/triangle, AABB, and frustum culling invariants.
   - Generational `SlotMap` safety and `HalfEdgeMesh::validate()` topology checks across all primitives.
   - 256-vertex localized dirty-chunk updates verifying zero index rebuilds on vertex moves.
   - BLAS/TLAS ray picking resolving Item, Face, Edge, and Vertex handles.
   - Falloff-weighted translation + compact delta `UndoStack` roundtrips.
   - OBJ, Binary/ASCII STL (with vertex welding), glTF/GLB, and `AsyncMeshLoader` background I/O.
   - Live Vulkan 1.3 offscreen rendering, SPIR-V pipeline compilation, pixel verification, and partial GPU buffer sync.

2. **Headless 1M–10M Triangle Benchmarks (`./build/matcad_bench`):**
   - Measures scene validation, BLAS/TLAS build, 500-ray BVH picking, frustum culling, GPU instancing draw calls, and dirty-chunk byte counts on both Vulkan and DirectX 12.

3. **Python + Qt 6.10.3 UI Suite (`pytest`):**
   - Verifies exact Qt `6.10.3` runtime (`PySide6==6.10.3`), `_matcad_core` pybind11 bindings, `MatCadMainWindow` instantiation in offscreen mode, Maya Outliner / Channel Box state sync, and full UI framebuffer capture.
