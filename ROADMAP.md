# MatCAD Roadmap

Each iteration is a small, testable, working milestone that leaves the workspace clean, CI green, and performance measured.

## Phase 1 — Foundation & Ultra-Fast Viewport (Complete — C++20 + Qt 6.10.3 + Vulkan / DirectX 12)
- [x] **Core Engine (C++20):** Generational `SlotMap` n-gon `HalfEdgeMesh`, invariant validator, `LinearBvh` (BLAS) + `Tlas`, `Scene`, `OrbitCamera`, Modo `ToolPipe` + compact `UndoStack`, and async OBJ / STL / glTF 2.0 I/O
- [x] **Vulkan 1.3 + DirectX 12 RHI:** Linear HDR (`R16G16B16A16F`), depth pre-pass, instanced PBR / Clay / Wireframe / Selection Overlay / Infinite Grid / ACES Filmic shaders in GLSL 450 (SPIR-V) and HLSL 5.1
- [x] **Large-Scene Performance:** Hardware GPU instancing + frustum culling (1M–10M triangle presets in 2 draw calls) + 256-vertex dirty-chunk partial GPU buffer uploads
- [x] **Maya + VS Code Qt 6.10.3 UI (`PySide6`):** Modeling Shelf, Outliner, Channel Box / Attribute Editor, Modo Tool Pipe inspector, VS Code Activity Bar, `Ctrl+Shift+P` Command Palette, Output Log, live Python Script Console, and runtime Vulkan / DirectX 12 switcher

## Phase 2 — Modo Direct-Modeling Core (Next)
- [ ] Selection Convert + Edge Loop (`L`), Ring, Between, Grow/Shrink, Connected
- [ ] Workplane align to selection / view / reset + named saved workplanes
- [ ] Interactive 3D Action Center & Axis transform gizmos (`W`/`E`/`R`)
- [ ] Extrude / Shift / Thicken / Inset with Redo Popover
- [ ] Overlap-clamped Bevel (`B`) & Loop Slice / Multi-Cut (`Alt+C`)
- [ ] Symmetry (World & Topological X/Y/Z) with live mismatch highlighting
- [ ] Parallel Catmull-Clark Sub-D (`Tab`)

## Phase 3 — Lookdev & EEVEE-Class Real-Time Renderer
- [ ] Cascaded directional & spot shadow maps (PCF)
- [ ] HDRI Environment IBL (split-sum prefilter + irradiance cubemap)
- [ ] Ground-Truth Ambient Occlusion (GTAO) & Screen-Space Reflections (SSR)
- [ ] TAA, Bloom, Transmission / Glass, and Turntable PNG/EXR export

## Phase 4 — UVs & Procedural MeshOps
- [ ] UV Editor (planar/box/ABF unwrap, relax, texel density, packing, UDIMs)
- [ ] Cached multithreaded DAG Procedural Modifier Stack (MeshOps)
- [ ] Robust manifold Booleans
