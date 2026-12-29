# MatCAD Development Roadmap

MatCAD combines **Foundry Modo's direct-modeling UI and Tool Pipe** with **Autodesk Maya's viewport & shader clarity**, powered by **C++20**, **Qt 6.10.3 (`PySide6`)**, and a dual **Vulkan 1.3 / DirectX 12** GPU renderer.

Every Modo tool tab (`Basic`, `Mesh Edit`, `Vertex`, `Edge`, `Polygon`, `Duplicate`, `Deform`, `Sculpt`, `UV`, `Snaps`) is already placed in the Qt 6.10.3 UI (`python/matcad/modo_tools.py`) and wired into the dynamic **Tool Properties** & **Tool Pipe** panels so each C++20 modeling tool can be implemented cleanly iteration by iteration.

---

## Phase 1 — Core Engine, Dual GPU Viewport & Modo UI Clone (Complete)
- [x] **C++20 Geometry & Acceleration Kernel:** Generational `SlotMap` n-gon `HalfEdgeMesh`, manifold invariant validator (`validate()`), `LinearBvh` (BLAS) + `Tlas`, `Scene`, `OrbitCamera`, `ToolPipe`, compact `UndoStack`, and async background OBJ / STL / glTF 2.0 I/O.
- [x] **Vulkan 1.3 + DirectX 12 RHI:** Linear HDR (`R16G16B16A16F`), depth pre-pass, instanced PBR / Modo Clay / Maya Shaded+Wire / Wireframe, live falloff heatmap, selection overlays, infinite Workplane metric grid, and ACES Filmic tone mapping.
- [x] **Large-Scene Performance:** Hardware GPU instancing + frustum culling (1M–10M triangle stress presets in 2 draw calls) + persistent 256-vertex dirty-chunk partial GPU uploads.
- [x] **Foundry Modo UI Clone + Maya Blend (Qt 6.10.3):**
  - Minimal DCC sizing (`10–11px` fonts, compact `19–22px` tabs & buttons).
  - Top Modo Layout Switcher (`Model`, `Topology`, `UV`, `Paint`, `Shading`, `Setup`, `Animate`, `Render`, `Layout`).
  - Top Modo Modes Bar (`Vertices`, `Edges`, `Polygons`, `Items`, `Action Center`, `Falloff`, `Snapping`, `Symmetry`, `Workplane`, `GPU API`).
  - Left 10-tab Modo Tool Palette + dynamic `Tool Properties` drawer + `Space` to drop tool.
  - Right Modo split docks (`Items`, `Shader Tree`, `I/O` over `Properties`, `Tool Pipe`, `Lists`, `GPU`).
  - Standalone Windows `MatCAD.exe` & Linux release packaging via GitHub Actions.

---

## Phase 2 — Direct Modeling Tools (C++20 Core — `Basic`, `Mesh Edit`, `Vertex`, `Edge`, `Polygon`, `Duplicate`, `Deform`, `Snaps`)

### Selection, Workplane & Interactive Gizmos
- [ ] **Iter 7 — Selection Engine:** Mode conversion (`Alt+1/2/3`), Edge Loop (`L`), Edge Ring, Select Between (`Shift+G`), Grow/Shrink (`Shift+Up/Down`), Connected (`]`), and saved Selection Sets in the **Lists** tab.
- [ ] **Iter 8 — Dynamic Workplane:** Align Workplane to selection / view / 3 points, lock Workplane, named saved Workplanes, and Workplane-aligned grid rendering.
- [ ] **Iter 9 — 3D Transform Gizmos (`W`/`E`/`R`/`Y`):** Interactive Vulkan/DX12 3D Move, Rotate, Scale, and combined Transform handles driven by live **Action Centers** (`Automatic`, `Selection`, `Element`, `Origin`, `Local`, `Pivot`, `Screen`) + Element Move (`T`).
- [ ] **Iter 10 — Falloffs & Snapping (`X`):** Interactive 3D Linear, Radial, Cylindrical, and geodesic Soft-Selection falloff handles with live GPU heatmap; Grid, Vertex, Edge, and Midpoint snapping (`Snaps` tab).

### Core Polygon & Edge Modeling (`Mesh Edit`, `Polygon`, `Edge`, `Vertex`)
- [ ] **Iter 11 — Parametric Primitives & Pen Tool (`Basic`):** Live interactive sizing handles for Cube, Sphere, Torus, Cylinder, Plane, Cone, Capsule, and interactive Pen quad-strip drawing.
- [ ] **Iter 12 — Extrude (`X`), Edge Extend (`Z`), Thicken:** Normal/Workplane extrusion with live shift handles, Redo Popover, and manifold shell thickening.
- [ ] **Iter 13 — Polygon Inset & Outset:** Coplanar inset with automatic overlap clamping, grouped vs. per-polygon toggle.
- [ ] **Iter 14 — Context-Sensitive Bevel (`B`):** Vertex Bevel, Edge Bevel (mitering + round levels + custom profile), and Polygon Bevel with strict overlap clamping and `validate()` invariant proofs.
- [ ] **Iter 15 — Slice & Cut Suite:** Loop Slice (`Alt+C`, count, pinch, symmetry, curvature preservation), Add Loop, Edge Slice (`C`), Planar Slice (`Shift+C`), and Axis Slice.
- [ ] **Iter 16 — Topology Flow Tools:** Edge Slide (with curvature & stop-at-edges), Spin Quads (`V`), Edge & Polygon Bridge (smooth spans + twist), Collapse, Clean Remove (`Backspace`), Split, Flip (`F`), Triple, Spikey, Make Poly (`P`).
- [ ] **Iter 17 — Vertex Welding & Mesh Cleanup:** Merge by distance, Join, Join Average, interactive Drag Weld, Unify/Align normals, and automated non-manifold repair (`Mesh Cleanup`).

### Symmetry, Duplication, Deformers & Catmull-Clark Sub-D
- [ ] **Iter 18 — World & Topological Symmetry + Duplicate Suite:** Live X/Y/Z & topological symmetry with mismatch highlighting, Mirror (`Shift+V`), Clone, GPU-Instanced Clone, Grid Array, Radial Array, and Radial Sweep (Lathe).
- [ ] **Iter 19 — Deformers (`Deform`) & Catmull-Clark Sub-D (`Tab`/`D`):** Push, Taubin Smooth (`Shift+S`), Bend, Twist, Taper, Vortex, Magnet; multithreaded Catmull-Clark subdivision with Pixar edge crease weights (`Shift+W`).
- [ ] **Iter 20 — Tool Pipe Presets, Pie Menus & Keymaps:** Save/load custom Tool Pipe presets, Modo `Ctrl+Space` radial Pie Menus, haul-drag numeric scrubbing, and switchable Modo/Maya keymap profiles.

---

## Phase 3 — Maya + Modo Lookdev & EEVEE-Class Real-Time Renderer (`Shader Tree`, `Shading`, `Render`)
- [ ] **Iter 21 — Shader Tree Execution:** Real multi-layer Modo Shader Tree masks (polygon material tags, selection-set masks, item masks) + Maya StandardSurface / Blinn / Lambert material presets.
- [ ] **Iter 22 — Real-Time Shadows:** Cascaded directional shadow maps (CSM) + spot/point PCF soft shadows on both Vulkan 1.3 and DirectX 12.
- [ ] **Iter 23 — HDRI Environment IBL:** Equirectangular `.hdr`/`.exr` loading, split-sum irradiance + GGX prefiltered specular cubemaps, and studio lighting rigs.
- [ ] **Iter 24 — Screen-Space Realism:** Ground-Truth Ambient Occlusion (GTAO), contact shadows, and roughness-aware Screen-Space Reflections (SSR).
- [ ] **Iter 25 — Post-Processing & Presentation:** MSAA / TAA, Bloom, ACES / AgX tone mapping switch, Transmission / Glass, and high-res offline PNG/EXR viewport & turntable render export.

---

## Phase 4 — UVs, Sculpting, Procedural MeshOps & Booleans (`UV`, `Sculpt`, `Mesh Edit`)
- [ ] **Iter 26 — Interactive 2D UV Viewport & Unwrap (`UV`):** Split 3D/UV layout, seam marking, ABF++/LSCM Unwrap, Adaptive UV Relax, Planar/Box/Atlas Projection, Move & Sew, Texel Density, Packing, and UDIM tiles.
- [ ] **Iter 27 — Sculpting Brushes (`Sculpt`):** Spatial BVH-accelerated Push, Smooth, Move, Inflate, Pinch, and Flatten brushes with dirty-chunk real-time GPU streaming.
- [ ] **Iter 28 — Procedural Modifier Stack (MeshOps) & Booleans:** Non-destructive cached DAG stack (Bevel, Array, Mirror, Subdivide, Lattice FFD, Curve Clone, Scatter) and robust manifold CSG Booleans + Solid Drill.
- [ ] **Iter 29 — Python TD-SDK & Plugin API:** Full Modo-style Python scripting API exposed over `_matcad_core` for custom tools, batch scene pipelines, and user Qt panels.
