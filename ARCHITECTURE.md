# MatCAD Architecture (Qt 6.10.3 + C++20 + Python + Vulkan / DirectX 12)

MatCAD separates **artist-facing UI ergonomics** (Python + Qt 6.10.3) from **bare-metal geometry, BVH, I/O, and GPU rendering** (C++20 + Vulkan 1.3 / DirectX 12).

---

## 1. Layered Dependency Graph

```mermaid
flowchart TD
    ui["python/matcad (Qt 6.10.3 PySide6 — Maya + VS Code UI)"]
    py["cpp/src/bindings/py_module.cpp (pybind11 _matcad_core)"]
    rhi["ViewportRenderer (IViewportBackend)"]
    vk["VulkanBackend (Vulkan 1.3 + SPIR-V)"]
    dx["D3D12Backend (DirectX 12 + HLSL, Windows)"]
    ops["ops (Modo Tool Pipe + Delta Undo)"]
    io["io (OBJ / STL / glTF + AsyncMeshLoader)"]
    scene["scene (Items, Instances, Materials, Camera)"]
    bvh["bvh (LinearBvh BLAS + Tlas)"]
    mesh["mesh (N-gon HalfEdgeMesh + SlotMap + Dirty Chunks)"]
    math["math (Vec, Quat, Mat4, Ray, Aabb, Frustum, Plane)"]

    ui --> py
    py --> rhi
    py --> ops
    py --> io
    py --> scene
    rhi --> vk
    rhi --> dx
    rhi --> scene
    ops --> scene
    ops --> bvh
    ops --> mesh
    io --> mesh
    scene --> bvh
    scene --> mesh
    bvh --> math
    mesh --> math
```

---

## 2. Generational Arena Half-Edge Kernel (`cpp/include/matcad/slot_map.hpp`, `mesh.hpp`)

Classic raw-pointer C++ half-edge meshes crash on complex bevel/boolean/delete topology edits. MatCAD uses a templated generational arena (`SlotMap<Tag, T>`):

- `VertexId`, `HalfEdgeId`, `EdgeId`, and `FaceId` carry both a 32-bit slot index and a 32-bit generation counter.
- Accessing a deleted element returns `nullptr` safely instead of dereferencing dangling memory.
- Contiguous storage keeps traversal, triangulation, and crease-angle auto-smoothing cache-friendly.
- `HalfEdgeMesh::validate()` verifies twin reciprocity, next/prev loop closure, face degree `>= 3`, and finite coordinates.

---

## 3. Dual-Backend GPU Renderer (`VulkanBackend` & `D3D12Backend`)

- **Vulkan 1.3 (Primary, Linux & Windows):** GLSL 450 shaders compiled to SPIR-V via `glslc` at build time. Renders into a linear `VK_FORMAT_R16G16B16A16_SFLOAT` HDR target + `D32_SFLOAT` depth buffer, then runs an ACES Filmic + sRGB fullscreen tonemap pass into an `R8G8B8A8_UNORM` framebuffer presented inside the Qt 6.10.3 `ViewportWidget`.
- **DirectX 12 (Windows Option):** HLSL 5.1 shaders compiled via `D3DCompile` with matching `DXGI_FORMAT_R16G16B16A16_FLOAT` HDR + `D32_FLOAT` depth + ACES tonemap pipeline. Switchable at startup (`--backend dx12`) or live from the Maya Shelf / Status Bar / Command Palette.
- **Persistent 256-Vertex Dirty-Chunk Uploads:** Vertex drags update only affected 256-vertex chunks in persistently mapped GPU vertex & wireframe buffers without rebuilding index buffers.
- **Hardware GPU Instancing + Frustum Culling:** Visible instances surviving `Frustum::intersects_aabb` are batched by `(MeshId, MaterialId)` so 1M–10M triangle stress scenes draw in 2 instanced draw calls.

---

## 4. Hybrid Maya + VS Code Qt 6.10.3 Workspace (`python/matcad/`)

- **Maya Ergonomics:** Top Modeling Shelf, Left Scene Outliner, Right Channel Box (Transform) & Attribute Editor (PBR Material) + Modo Tool Pipe, `Alt+LMB/MMB/RMB` navigation, floating viewport telemetry HUD.
- **VS Code Ergonomics:** Far-left Activity Bar rail, Dark+ styling, `Ctrl+Shift+P` fuzzy Command Palette, bottom Output Log + interactive Python Script Console directly wired to the live C++ `EngineSession`, and interactive Status Bar with clickable Vulkan / DirectX 12 backend badge.
