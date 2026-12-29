# EEVEE-Class Real-Time Renderer Plan (Vulkan 1.3 & DirectX 12)

MatCAD's `ViewportRenderer` (`cpp/src/render/`) uses a shared C++20 RHI abstraction (`IViewportBackend`) implemented natively on **Vulkan 1.3** (primary, SPIR-V) and **DirectX 12** (Windows option, HLSL 5.1).

## Stage 1 — Foundation (Complete)
- Linear HDR render target (`R16G16B16A16F`) + `D32F` depth buffer
- Vertex-only instanced depth pre-pass (`depth_prepass`)
- Instanced metallic-roughness PBR + Modo studio clay + live falloff heatmap + selection Fresnel rim (`pbr_forward`)
- Instanced n-gon topology wireframe overlay (`wireframe`)
- World-space component selection overlays (`selection_overlay`)
- Infinite anti-aliased metric Workplane grid (`grid`)
- Fullscreen ACES Filmic tone mapping + sRGB encoding (`tonemap`)
- Persistent 256-vertex dirty-chunk buffer updates & CPU world-AABB frustum culling

## Stage 2 — Lookdev Lighting
- Cascaded directional shadow maps (CSM) + PCF soft shadows
- HDRI split-sum IBL (irradiance + prefiltered GGX specular cubemaps + BRDF LUT)
- Multi-pass Kawase Bloom + MSAA/TAA

## Stage 3 — EEVEE-Tier Screen-Space & GI
- Ground-Truth Ambient Occlusion (GTAO) + screen-space contact shadows
- Hierarchical-Z Screen-Space Reflections (SSR)
- Volumetric fog & real-time irradiance probes
