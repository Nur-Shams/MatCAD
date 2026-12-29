# Modo-Style Tool Pipe Design

The **Tool Pipe** is what made Foundry Modo's direct modeling feel unmatched: instead of having dozens of disconnected tools, small composable building blocks combine live.

## Pipeline Stages

```text
[1. Selection] ──► [2. Workplane] ──► [3. Action Center & Axis]
                                                │
                                                ▼
[6. Delta Undo & Redo Popover] ◄── [5. Modeling Tool] ◄── [4. Falloff & Snapping]
```

### 1. Action Centers (`matcad_ops::ActionCenter`)
| Mode | Origin | Axis Orientation |
|---|---|---|
| `Automatic` | Selection centroid | Workplane / World |
| `Selection` | Selection centroid | Average selection normal frame |
| `Element` | Last clicked vert/edge/face | Clicked element normal frame |
| `Origin` | `(0, 0, 0)` | World axes |
| `Local` | Per-island / per-polygon centroid | Each element's local frame |
| `Pivot` | Item pivot | Item rotation |
| `Screen` | Selection centroid | Camera view plane |

**Improvement over Modo:** Pressing the Action Center hotkey previews the live transform gizmo *before* you commit a drag, and cycling centers never drops your active tool.

### 2. Falloffs (`matcad_ops::Falloff`)
Every falloff implements a pure deterministic weight function `weight(pos, element_id) -> f32` clamped to `[0.0, 1.0]`:
- `None` (uniform `1.0`)
- `Linear` (start point → end point, eased curve)
- `Radial` (sphere/ellipsoid distance from center)
- `Cylindrical` (axis + radius)
- `SoftSelection` (geodesic/topological surface distance along connected edges)

**Improvement over Modo:** Weights are uploaded as a single `f32` vertex attribute buffer to `matcad-render` so the viewport renders a **real-time falloff heatmap** directly on the GPU even on dense meshes.

### 3. Redo Popover (Blender-inspired)
When a tool drops or commits, its parameter struct remains active in a floating viewport popover (`Bevel`, `Extrude`, `Inset`, `Loop Slice`, etc.). Adjusting any slider:
1. Rewinds the last `CommandDelta`.
2. Re-runs the command with updated parameters.
3. Pushes the new `CommandDelta` and marks only the affected GPU buffers dirty.
