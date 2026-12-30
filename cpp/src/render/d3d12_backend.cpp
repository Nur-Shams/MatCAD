#include "matcad/d3d12_backend.hpp"
#include "matcad/thread_pool.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_6.h>
#include <windows.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
#endif

namespace matcad {

#ifdef _WIN32

namespace {

void dx_check(HRESULT hr, const char* what) {
    if (FAILED(hr)) {
        throw std::runtime_error(std::string("DirectX 12 error in ") + what +
                                 " (HRESULT=" + std::to_string(static_cast<long>(hr)) + ")");
    }
}

ComPtr<ID3DBlob> compile_hlsl(const std::filesystem::path& path, const char* entry, const char* target) {
    ComPtr<ID3DBlob> bytecode;
    ComPtr<ID3DBlob> errors;
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    std::wstring wpath = path.wstring();
    HRESULT hr = D3DCompileFromFile(
        wpath.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
        entry, target, flags, 0, &bytecode, &errors);
    if (FAILED(hr)) {
        std::string msg = "HLSL compile failed (" + path.string() + ":" + entry + "): ";
        if (errors) {
            msg.append(static_cast<const char*>(errors->GetBufferPointer()), errors->GetBufferSize());
        }
        throw std::runtime_error(msg);
    }
    return bytecode;
}

D3D12_HEAP_PROPERTIES make_heap(D3D12_HEAP_TYPE type) {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = type;
    hp.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
    hp.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
    return hp;
}

D3D12_RESOURCE_DESC make_buf_desc(UINT64 bytes) {
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = std::max<UINT64>(bytes, 256);
    d.Height = 1;
    d.DepthOrArraySize = 1;
    d.MipLevels = 1;
    d.Format = DXGI_FORMAT_UNKNOWN;
    d.SampleDesc = {1, 0};
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    return d;
}

struct DxBuffer {
    ComPtr<ID3D12Resource> resource;
    UINT64 size = 0;
    void* mapped = nullptr;

    void release() {
        if (resource && mapped) {
            resource->Unmap(0, nullptr);
            mapped = nullptr;
        }
        resource.Reset();
        size = 0;
    }
};

struct DxMesh {
    RenderMeshData cpu_cache;
    std::vector<GpuVertex> cpu_vertices;
    DxBuffer vertex_buf;
    DxBuffer index_buf;
    DxBuffer wire_buf;
    uint32_t index_count = 0;
    uint32_t wire_vertex_count = 0;
    uint32_t sharp_wire_vertex_count = 0;
    uint64_t synced_generation = 0;
};

struct DxPendingCopy {
    ID3D12Resource* dst = nullptr;
    UINT64 dst_offset = 0;
    UINT64 src_offset = 0;
    UINT64 size = 0;
    D3D12_RESOURCE_STATES after_state = D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
    bool needs_pre_barrier = false;
};

} // namespace

struct D3D12Backend::Impl {
    uint32_t width = 1280;
    uint32_t height = 720;
    std::filesystem::path shader_dir;
    BackendInfo backend_info{};

    ComPtr<IDXGIFactory6> factory;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> cmd_queue;
    ComPtr<ID3D12CommandAllocator> cmd_alloc;
    ComPtr<ID3D12GraphicsCommandList> cmd_list;
    ComPtr<ID3D12Fence> fence;
    HANDLE fence_event = nullptr;
    UINT64 fence_val = 0;

    ComPtr<ID3D12DescriptorHeap> rtv_heap;
    ComPtr<ID3D12DescriptorHeap> dsv_heap;
    ComPtr<ID3D12DescriptorHeap> srv_heap;
    UINT rtv_inc = 0;

    ComPtr<ID3D12Resource> hdr_tex;
    ComPtr<ID3D12Resource> depth_tex;
    ComPtr<ID3D12Resource> ldr_tex;
    DxBuffer readback_buf;
    UINT row_pitch = 0;
    std::vector<uint8_t> tight_rgba;

    DxBuffer frame_cb;
    DxBuffer staging_buf;
    UINT64 staging_cursor = 0;
    std::vector<DxPendingCopy> pending_copies;

    DxBuffer instance_buf;
    DxBuffer overlay_tri_buf;
    uint32_t overlay_tri_count = 0;
    DxBuffer overlay_line_buf;
    uint32_t overlay_line_count = 0;

    ComPtr<ID3D12RootSignature> scene_rs;
    ComPtr<ID3D12RootSignature> tonemap_rs;
    ComPtr<ID3D12PipelineState> depth_prepass_pso;
    ComPtr<ID3D12PipelineState> pbr_pso;
    ComPtr<ID3D12PipelineState> wireframe_pso;
    ComPtr<ID3D12PipelineState> grid_pso;
    ComPtr<ID3D12PipelineState> overlay_tri_pso;
    ComPtr<ID3D12PipelineState> overlay_line_pso;
    ComPtr<ID3D12PipelineState> tonemap_pso;

    std::unordered_map<MeshId, DxMesh> gpu_meshes;
    uint32_t pending_full_uploads = 0;
    uint32_t pending_partial_uploads = 0;
    uint32_t pending_dirty_chunks = 0;
    uint64_t pending_dirty_bytes = 0;

    struct DxPaneSwapchain {
        HWND hwnd = nullptr;
        ComPtr<IDXGISwapChain3> swapchain;
        ComPtr<ID3D12DescriptorHeap> rtv_heap;
        ComPtr<ID3D12Resource> buffers[2];
        uint32_t w = 0;
        uint32_t h = 0;
    };
    std::unordered_map<int, DxPaneSwapchain> pane_swapchains;

    Impl(uint32_t w, uint32_t h, const std::filesystem::path& sdir)
        : width(std::max(w, 1u)), height(std::max(h, 1u)), shader_dir(sdir) {
        init_d3d12();
        create_root_signatures_and_psos();
        create_targets(width, height);
    }

    ~Impl() {
        wait_gpu();
        pane_swapchains.clear();
        pending_copies.clear();
        staging_buf.release();
        if (fence_event) CloseHandle(fence_event);
    }

    void wait_gpu() {
        if (!cmd_queue || !fence) return;
        const UINT64 v = ++fence_val;
        cmd_queue->Signal(fence.Get(), v);
        if (fence->GetCompletedValue() < v) {
            fence->SetEventOnCompletion(v, fence_event);
            WaitForSingleObject(fence_event, INFINITE);
        }
    }

    DxBuffer create_upload_buffer(UINT64 bytes) {
        DxBuffer b;
        b.size = std::max<UINT64>(bytes, 256);
        auto hp = make_heap(D3D12_HEAP_TYPE_UPLOAD);
        auto desc = make_buf_desc(b.size);
        dx_check(device->CreateCommittedResource(
                     &hp, D3D12_HEAP_FLAG_NONE, &desc,
                     D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&b.resource)),
                 "CreateCommittedResource(upload)");
        D3D12_RANGE rr{0, 0};
        dx_check(b.resource->Map(0, &rr, &b.mapped), "Map(upload)");
        return b;
    }

    DxBuffer create_default_buffer(UINT64 bytes, D3D12_RESOURCE_STATES initial_state) {
        DxBuffer b;
        b.size = std::max<UINT64>(bytes, 256);
        auto hp = make_heap(D3D12_HEAP_TYPE_DEFAULT);
        auto desc = make_buf_desc(b.size);
        dx_check(device->CreateCommittedResource(
                     &hp, D3D12_HEAP_FLAG_NONE, &desc,
                     initial_state, nullptr, IID_PPV_ARGS(&b.resource)),
                 "CreateCommittedResource(default)");
        return b;
    }

    void init_d3d12() {
        dx_check(CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)), "CreateDXGIFactory2");

        ComPtr<IDXGIAdapter1> chosen;
        DXGI_ADAPTER_DESC1 chosen_desc{};
        for (UINT i = 0; factory->EnumAdapterByGpuPreference(
                             i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&chosen)) != DXGI_ERROR_NOT_FOUND;
             ++i) {
            chosen->GetDesc1(&chosen_desc);
            if (chosen_desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
                chosen.Reset();
                continue;
            }
            if (SUCCEEDED(D3D12CreateDevice(chosen.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)))) {
                break;
            }
            chosen.Reset();
        }
        if (!device) {
            // Fall back to WARP software DirectX 12 adapter on headless Windows CI runners.
            dx_check(factory->EnumWarpAdapter(IID_PPV_ARGS(&chosen)), "EnumWarpAdapter");
            chosen->GetDesc1(&chosen_desc);
            dx_check(D3D12CreateDevice(chosen.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device)),
                     "D3D12CreateDevice(WARP)");
        }

        char name_buf[256]{};
        WideCharToMultiByte(CP_UTF8, 0, chosen_desc.Description, -1, name_buf, sizeof(name_buf), nullptr, nullptr);
        backend_info.backend = GraphicsBackend::DirectX12;
        backend_info.backend_name = "DirectX 12";
        backend_info.adapter_name = name_buf;
        backend_info.api_version = "12.0";
        backend_info.is_software = (chosen_desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        backend_info.device_local_vram = true;

        D3D12_COMMAND_QUEUE_DESC qd{};
        qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        dx_check(device->CreateCommandQueue(&qd, IID_PPV_ARGS(&cmd_queue)), "CreateCommandQueue");
        dx_check(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&cmd_alloc)),
                 "CreateCommandAllocator");
        dx_check(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, cmd_alloc.Get(), nullptr,
                                           IID_PPV_ARGS(&cmd_list)),
                 "CreateCommandList");
        cmd_list->Close();

        dx_check(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "CreateFence");
        fence_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        D3D12_DESCRIPTOR_HEAP_DESC rtvd{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 2, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        dx_check(device->CreateDescriptorHeap(&rtvd, IID_PPV_ARGS(&rtv_heap)), "rtv_heap");
        rtv_inc = device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

        D3D12_DESCRIPTOR_HEAP_DESC dsvd{D3D12_DESCRIPTOR_HEAP_TYPE_DSV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
        dx_check(device->CreateDescriptorHeap(&dsvd, IID_PPV_ARGS(&dsv_heap)), "dsv_heap");

        D3D12_DESCRIPTOR_HEAP_DESC srvd{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                        D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
        dx_check(device->CreateDescriptorHeap(&srvd, IID_PPV_ARGS(&srv_heap)), "srv_heap");

        frame_cb = create_upload_buffer((sizeof(FrameUniforms) + 255) & ~255ull);
    }

    void create_root_signatures_and_psos() {
        // Scene root signature: param 0 = FrameUniforms CBV (b0), param 1 = 12 32-bit root constants (b1 Material)
        {
            D3D12_ROOT_PARAMETER params[2]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
            params[0].Descriptor = {0, 0};
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[1].Constants = {1, 0, sizeof(MaterialUniforms) / 4};
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsd{};
            rsd.NumParameters = 2;
            rsd.pParameters = params;
            rsd.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;

            ComPtr<ID3DBlob> sig, err;
            dx_check(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err), "SerializeSceneRS");
            dx_check(device->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(),
                                                 IID_PPV_ARGS(&scene_rs)),
                     "CreateSceneRS");
        }

        // Tonemap root signature: param 0 = SRV table (t0), param 1 = 4 root constants (b0), static sampler s0
        {
            D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
            D3D12_ROOT_PARAMETER params[2]{};
            params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[0].DescriptorTable = {1, &range};
            params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
            params[1].Constants = {0, 0, 4};
            params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_STATIC_SAMPLER_DESC samp{};
            samp.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
            samp.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samp.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samp.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
            samp.ShaderRegister = 0;
            samp.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

            D3D12_ROOT_SIGNATURE_DESC rsd{};
            rsd.NumParameters = 2;
            rsd.pParameters = params;
            rsd.NumStaticSamplers = 1;
            rsd.pStaticSamplers = &samp;

            ComPtr<ID3DBlob> sig, err;
            dx_check(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err), "SerializeTonemapRS");
            dx_check(device->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(),
                                                 IID_PPV_ARGS(&tonemap_rs)),
                     "CreateTonemapRS");
        }

        auto default_rast = []() {
            D3D12_RASTERIZER_DESC r{};
            r.FillMode = D3D12_FILL_MODE_SOLID;
            r.CullMode = D3D12_CULL_MODE_NONE;
            r.FrontCounterClockwise = TRUE;
            r.DepthClipEnable = TRUE;
            return r;
        };
        auto opaque_blend = []() {
            D3D12_BLEND_DESC b{};
            b.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            return b;
        };
        auto alpha_blend = []() {
            D3D12_BLEND_DESC b{};
            auto& rt = b.RenderTarget[0];
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ONE;
            rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
            return b;
        };
        auto depth_state = [](bool test, bool write, D3D12_COMPARISON_FUNC op) {
            D3D12_DEPTH_STENCIL_DESC ds{};
            ds.DepthEnable = test ? TRUE : FALSE;
            ds.DepthWriteMask = write ? D3D12_DEPTH_WRITE_MASK_ALL : D3D12_DEPTH_WRITE_MASK_ZERO;
            ds.DepthFunc = op;
            return ds;
        };

        // 1. Depth Pre-Pass PSO
        {
            auto vs = compile_hlsl(shader_dir / "depth_prepass.hlsl", "VSMain", "vs_5_0");
            D3D12_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"INSTANCE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = scene_rs.Get();
            d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            d.InputLayout = {layout, _countof(layout)};
            d.RasterizerState = default_rast();
            d.DepthStencilState = depth_state(true, true, D3D12_COMPARISON_FUNC_LESS);
            d.SampleMask = UINT_MAX;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            d.SampleDesc = {1, 0};
            dx_check(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&depth_prepass_pso)), "depth_prepass_pso");
        }

        // 2. PBR Forward PSO
        {
            auto vs = compile_hlsl(shader_dir / "pbr_forward.hlsl", "VSMain", "vs_5_0");
            auto ps = compile_hlsl(shader_dir / "pbr_forward.hlsl", "PSMain", "ps_5_0");
            D3D12_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT, 0, 32, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"INSTANCE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = scene_rs.Get();
            d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            d.InputLayout = {layout, _countof(layout)};
            d.RasterizerState = default_rast();
            d.BlendState = opaque_blend();
            d.DepthStencilState = depth_state(true, true, D3D12_COMPARISON_FUNC_LESS_EQUAL);
            d.SampleMask = UINT_MAX;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            d.SampleDesc = {1, 0};
            dx_check(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&pbr_pso)), "pbr_pso");
        }

        // 3. Wireframe PSO
        {
            auto vs = compile_hlsl(shader_dir / "wireframe.hlsl", "VSMain", "vs_5_0");
            auto ps = compile_hlsl(shader_dir / "wireframe.hlsl", "PSMain", "ps_5_0");
            D3D12_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"INSTANCE", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 0, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 16, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 2, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 32, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 3, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 48, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
                {"INSTANCE", 4, DXGI_FORMAT_R32G32B32A32_FLOAT, 1, 64, D3D12_INPUT_CLASSIFICATION_PER_INSTANCE_DATA, 1},
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = scene_rs.Get();
            d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            d.InputLayout = {layout, _countof(layout)};
            d.RasterizerState = default_rast();
            d.BlendState = alpha_blend();
            d.DepthStencilState = depth_state(true, false, D3D12_COMPARISON_FUNC_LESS_EQUAL);
            d.SampleMask = UINT_MAX;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            d.SampleDesc = {1, 0};
            dx_check(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&wireframe_pso)), "wireframe_pso");
        }

        // 4. Grid PSO
        {
            auto vs = compile_hlsl(shader_dir / "grid.hlsl", "VSMain", "vs_5_0");
            auto ps = compile_hlsl(shader_dir / "grid.hlsl", "PSMain", "ps_5_0");
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = scene_rs.Get();
            d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            d.RasterizerState = default_rast();
            d.BlendState = alpha_blend();
            d.DepthStencilState = depth_state(true, false, D3D12_COMPARISON_FUNC_LESS_EQUAL);
            d.SampleMask = UINT_MAX;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            d.SampleDesc = {1, 0};
            dx_check(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&grid_pso)), "grid_pso");
        }

        // 5. Selection Overlay PSOs
        {
            auto vs = compile_hlsl(shader_dir / "selection_overlay.hlsl", "VSMain", "vs_5_0");
            auto ps = compile_hlsl(shader_dir / "selection_overlay.hlsl", "PSMain", "ps_5_0");
            D3D12_INPUT_ELEMENT_DESC layout[] = {
                {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
                {"COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0},
            };
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = scene_rs.Get();
            d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            d.InputLayout = {layout, _countof(layout)};
            d.RasterizerState = default_rast();
            d.BlendState = alpha_blend();
            d.DepthStencilState = depth_state(true, false, D3D12_COMPARISON_FUNC_LESS_EQUAL);
            d.SampleMask = UINT_MAX;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
            d.DSVFormat = DXGI_FORMAT_D32_FLOAT;
            d.SampleDesc = {1, 0};
            dx_check(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&overlay_tri_pso)), "overlay_tri_pso");
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_LINE;
            dx_check(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&overlay_line_pso)), "overlay_line_pso");
        }

        // 6. Tonemap PSO
        {
            auto vs = compile_hlsl(shader_dir / "tonemap.hlsl", "VSMain", "vs_5_0");
            auto ps = compile_hlsl(shader_dir / "tonemap.hlsl", "PSMain", "ps_5_0");
            D3D12_GRAPHICS_PIPELINE_STATE_DESC d{};
            d.pRootSignature = tonemap_rs.Get();
            d.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
            d.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
            d.RasterizerState = default_rast();
            d.BlendState = opaque_blend();
            d.DepthStencilState = depth_state(false, false, D3D12_COMPARISON_FUNC_ALWAYS);
            d.SampleMask = UINT_MAX;
            d.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
            d.NumRenderTargets = 1;
            d.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
            d.SampleDesc = {1, 0};
            dx_check(device->CreateGraphicsPipelineState(&d, IID_PPV_ARGS(&tonemap_pso)), "tonemap_pso");
        }
    }

    void create_targets(uint32_t w, uint32_t h) {
        width = std::max(w, 1u);
        height = std::max(h, 1u);
        auto def_hp = make_heap(D3D12_HEAP_TYPE_DEFAULT);

        D3D12_RESOURCE_DESC hdr_d{};
        hdr_d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        hdr_d.Width = width;
        hdr_d.Height = height;
        hdr_d.DepthOrArraySize = 1;
        hdr_d.MipLevels = 1;
        hdr_d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        hdr_d.SampleDesc = {1, 0};
        hdr_d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        D3D12_CLEAR_VALUE hdr_cv{};
        hdr_cv.Format = hdr_d.Format;
        hdr_cv.Color[0] = 0.032f; hdr_cv.Color[1] = 0.036f; hdr_cv.Color[2] = 0.044f; hdr_cv.Color[3] = 1.0f;
        dx_check(device->CreateCommittedResource(&def_hp, D3D12_HEAP_FLAG_NONE, &hdr_d,
                                                 D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &hdr_cv,
                                                 IID_PPV_ARGS(&hdr_tex)),
                 "hdr_tex");

        D3D12_RESOURCE_DESC dep_d = hdr_d;
        dep_d.Format = DXGI_FORMAT_D32_FLOAT;
        dep_d.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
        D3D12_CLEAR_VALUE dep_cv{};
        dep_cv.Format = dep_d.Format;
        dep_cv.DepthStencil.Depth = 1.0f;
        dx_check(device->CreateCommittedResource(&def_hp, D3D12_HEAP_FLAG_NONE, &dep_d,
                                                 D3D12_RESOURCE_STATE_DEPTH_WRITE, &dep_cv,
                                                 IID_PPV_ARGS(&depth_tex)),
                 "depth_tex");

        D3D12_RESOURCE_DESC ldr_d = hdr_d;
        ldr_d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        D3D12_CLEAR_VALUE ldr_cv{};
        ldr_cv.Format = ldr_d.Format;
        dx_check(device->CreateCommittedResource(&def_hp, D3D12_HEAP_FLAG_NONE, &ldr_d,
                                                 D3D12_RESOURCE_STATE_COPY_SOURCE, &ldr_cv,
                                                 IID_PPV_ARGS(&ldr_tex)),
                 "ldr_tex");

        auto rtv0 = rtv_heap->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(hdr_tex.Get(), nullptr, rtv0);
        D3D12_CPU_DESCRIPTOR_HANDLE rtv1{rtv0.ptr + rtv_inc};
        device->CreateRenderTargetView(ldr_tex.Get(), nullptr, rtv1);
        device->CreateDepthStencilView(depth_tex.Get(), nullptr, dsv_heap->GetCPUDescriptorHandleForHeapStart());
        device->CreateShaderResourceView(hdr_tex.Get(), nullptr, srv_heap->GetCPUDescriptorHandleForHeapStart());

        row_pitch = (width * 4u + 255u) & ~255u;
        readback_buf.release();
        auto rb_hp = make_heap(D3D12_HEAP_TYPE_READBACK);
        auto rb_d = make_buf_desc(static_cast<UINT64>(row_pitch) * height);
        dx_check(device->CreateCommittedResource(&rb_hp, D3D12_HEAP_FLAG_NONE, &rb_d,
                                                 D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
                                                 IID_PPV_ARGS(&readback_buf.resource)),
                 "readback_buf");
        readback_buf.size = rb_d.Width;
        tight_rgba.assign(static_cast<size_t>(width) * height * 4, 0);
    }

    void resize(uint32_t w, uint32_t h) {
        w = std::max(w, 1u);
        h = std::max(h, 1u);
        if (w == width && h == height) return;
        wait_gpu();
        hdr_tex.Reset();
        depth_tex.Reset();
        ldr_tex.Reset();
        create_targets(w, h);
    }

    void record_pending_copies() {
        if (pending_copies.empty()) return;

        struct UniqueTarget {
            ID3D12Resource* res;
            D3D12_RESOURCE_STATES after_state;
            bool needs_pre_barrier;
        };
        std::vector<UniqueTarget> unique_targets;
        unique_targets.reserve(pending_copies.size());
        for (const auto& op : pending_copies) {
            bool found = false;
            for (auto& ut : unique_targets) {
                if (ut.res == op.dst) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                unique_targets.push_back({op.dst, op.after_state, op.needs_pre_barrier});
            }
        }

        std::vector<D3D12_RESOURCE_BARRIER> pre_barriers;
        pre_barriers.reserve(unique_targets.size());
        for (const auto& ut : unique_targets) {
            if (!ut.needs_pre_barrier) continue;
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {ut.res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            ut.after_state, D3D12_RESOURCE_STATE_COPY_DEST};
            pre_barriers.push_back(b);
        }
        if (!pre_barriers.empty()) {
            cmd_list->ResourceBarrier(static_cast<UINT>(pre_barriers.size()), pre_barriers.data());
        }

        for (const auto& op : pending_copies) {
            cmd_list->CopyBufferRegion(op.dst, op.dst_offset, staging_buf.resource.Get(), op.src_offset, op.size);
        }

        std::vector<D3D12_RESOURCE_BARRIER> post_barriers;
        post_barriers.reserve(unique_targets.size());
        for (const auto& ut : unique_targets) {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {ut.res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                            D3D12_RESOURCE_STATE_COPY_DEST, ut.after_state};
            post_barriers.push_back(b);
        }
        if (!post_barriers.empty()) {
            cmd_list->ResourceBarrier(static_cast<UINT>(post_barriers.size()), post_barriers.data());
        }

        pending_copies.clear();
        staging_cursor = 0;
    }

    void flush_pending_copies_immediate() {
        if (pending_copies.empty()) return;
        dx_check(cmd_alloc->Reset(), "cmd_alloc->Reset(flush)");
        dx_check(cmd_list->Reset(cmd_alloc.Get(), nullptr), "cmd_list->Reset(flush)");
        record_pending_copies();
        dx_check(cmd_list->Close(), "cmd_list->Close(flush)");
        ID3D12CommandList* lists[] = {cmd_list.Get()};
        cmd_queue->ExecuteCommandLists(1, lists);
        wait_gpu();
    }

    void ensure_staging(UINT64 needed) {
        UINT64 aligned = (staging_cursor + 15ull) & ~15ull;
        if (staging_buf.resource && aligned + needed <= staging_buf.size) {
            return;
        }
        if (!pending_copies.empty()) {
            flush_pending_copies_immediate();
        }
        if (!staging_buf.resource || needed > staging_buf.size) {
            staging_buf.release();
            UINT64 cap = std::max<UINT64>(needed * 2, 16ull * 1024ull * 1024ull);
            staging_buf = create_upload_buffer(cap);
        }
        staging_cursor = 0;
    }

    void queue_buffer_copy(ID3D12Resource* dst, UINT64 dst_off, const void* src, UINT64 bytes,
                           D3D12_RESOURCE_STATES after_state, bool needs_pre_barrier) {
        if (bytes == 0 || !dst || !src) return;
        ensure_staging(bytes);
        UINT64 src_off = (staging_cursor + 15ull) & ~15ull;
        std::memcpy(static_cast<uint8_t*>(staging_buf.mapped) + src_off, src, static_cast<size_t>(bytes));
        staging_cursor = src_off + bytes;
        pending_copies.push_back({dst, dst_off, src_off, bytes, after_state, needs_pre_barrier});
    }

    void clear_scene_cache() {
        wait_gpu();
        pending_copies.clear();
        staging_cursor = 0;
        gpu_meshes.clear();
    }

    void upload_full_mesh(MeshId mesh_id, const HalfEdgeMesh& mesh, const FalloffCallback& falloff_fn) {
        if (gpu_meshes.find(mesh_id) != gpu_meshes.end()) {
            flush_pending_copies_immediate();
            wait_gpu();
        }
        DxMesh dm;
        dm.cpu_cache = mesh.triangulate();
        dm.synced_generation = mesh.generation;
        auto weights = falloff_fn ? falloff_fn(mesh_id, dm.cpu_cache.positions) : std::nullopt;
        dm.cpu_vertices.resize(dm.cpu_cache.positions.size());
        for (size_t i = 0; i < dm.cpu_vertices.size(); ++i) {
            auto& v = dm.cpu_vertices[i];
            std::memcpy(v.position, dm.cpu_cache.positions[i].data(), 12);
            std::memcpy(v.normal, dm.cpu_cache.normals[i].data(), 12);
            std::memcpy(v.uv, dm.cpu_cache.uvs[i].data(), 8);
            v.falloff_weight = (weights && i < weights->size()) ? (*weights)[i] : 0.0f;
        }
        if (!dm.cpu_vertices.empty()) {
            UINT64 bytes = dm.cpu_vertices.size() * sizeof(GpuVertex);
            dm.vertex_buf = create_default_buffer(bytes, D3D12_RESOURCE_STATE_COPY_DEST);
            queue_buffer_copy(dm.vertex_buf.resource.Get(), 0, dm.cpu_vertices.data(), bytes,
                              D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, false);
        }
        if (!dm.cpu_cache.indices.empty()) {
            UINT64 bytes = dm.cpu_cache.indices.size() * sizeof(uint32_t);
            dm.index_buf = create_default_buffer(bytes, D3D12_RESOURCE_STATE_COPY_DEST);
            queue_buffer_copy(dm.index_buf.resource.Get(), 0, dm.cpu_cache.indices.data(), bytes,
                              D3D12_RESOURCE_STATE_INDEX_BUFFER, false);
            dm.index_count = static_cast<uint32_t>(dm.cpu_cache.indices.size());
        }
        if (!dm.cpu_cache.wireframe_positions.empty()) {
            UINT64 bytes = dm.cpu_cache.wireframe_positions.size() * sizeof(float) * 3;
            dm.wire_buf = create_default_buffer(bytes, D3D12_RESOURCE_STATE_COPY_DEST);
            queue_buffer_copy(dm.wire_buf.resource.Get(), 0, dm.cpu_cache.wireframe_positions.data(), bytes,
                              D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, false);
            dm.wire_vertex_count = static_cast<uint32_t>(dm.cpu_cache.wireframe_positions.size());
            dm.sharp_wire_vertex_count = dm.cpu_cache.sharp_wire_vertex_count;
        }
        gpu_meshes[mesh_id] = std::move(dm);
        ++pending_full_uploads;
    }

    void sync_scene(Scene& scene, const FalloffCallback& falloff_fn) {
        bool any_removed = false;
        for (auto it = gpu_meshes.begin(); it != gpu_meshes.end();) {
            if (!scene.meshes.contains(it->first)) {
                if (!any_removed) {
                    flush_pending_copies_immediate();
                    wait_gpu();
                    any_removed = true;
                }
                it = gpu_meshes.erase(it);
            } else {
                ++it;
            }
        }
        scene.meshes.for_each([&](MeshId mesh_id, HalfEdgeMesh& mesh) {
            auto it = gpu_meshes.find(mesh_id);
            if (it == gpu_meshes.end() || mesh.dirty.topology) {
                upload_full_mesh(mesh_id, mesh, falloff_fn);
                mesh.clear_dirty();
                return;
            }
            auto& dm = it->second;
            auto weights = falloff_fn ? falloff_fn(mesh_id, dm.cpu_cache.positions) : std::nullopt;
            if (mesh.dirty.positions || mesh.dirty.normals || mesh.generation != dm.synced_generation) {
                DirtyChunkUpdate upd = dm.cpu_cache.update_dirty_chunks(mesh);
                dm.synced_generation = mesh.generation;
                for (size_t chunk : upd.vertex_chunks) {
                    size_t s = chunk * kDirtyChunkSize;
                    size_t e = std::min(s + kDirtyChunkSize, dm.cpu_vertices.size());
                    if (s >= e) continue;
                    for (size_t i = s; i < e; ++i) {
                        std::memcpy(dm.cpu_vertices[i].position, dm.cpu_cache.positions[i].data(), 12);
                        std::memcpy(dm.cpu_vertices[i].normal, dm.cpu_cache.normals[i].data(), 12);
                        if (weights && i < weights->size()) dm.cpu_vertices[i].falloff_weight = (*weights)[i];
                    }
                    if (dm.vertex_buf.resource) {
                        UINT64 off = s * sizeof(GpuVertex);
                        UINT64 len = (e - s) * sizeof(GpuVertex);
                        queue_buffer_copy(dm.vertex_buf.resource.Get(), off, dm.cpu_vertices.data() + s, len,
                                          D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, true);
                        pending_dirty_bytes += len;
                        ++pending_dirty_chunks;
                    }
                }
                for (size_t chunk : upd.wireframe_chunks) {
                    size_t s = chunk * kDirtyChunkSize;
                    size_t e = std::min(s + kDirtyChunkSize, dm.cpu_cache.wireframe_positions.size());
                    if (s >= e || !dm.wire_buf.resource) continue;
                    UINT64 off = s * sizeof(float) * 3;
                    UINT64 len = (e - s) * sizeof(float) * 3;
                    queue_buffer_copy(dm.wire_buf.resource.Get(), off,
                                      dm.cpu_cache.wireframe_positions.data() + s, len,
                                      D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, true);
                    pending_dirty_bytes += len;
                    ++pending_dirty_chunks;
                }
                ++pending_partial_uploads;
                mesh.clear_dirty();
            } else if (weights && weights->size() == dm.cpu_vertices.size() && dm.vertex_buf.resource) {
                for (size_t i = 0; i < dm.cpu_vertices.size(); ++i) dm.cpu_vertices[i].falloff_weight = (*weights)[i];
                UINT64 len = dm.cpu_vertices.size() * sizeof(GpuVertex);
                queue_buffer_copy(dm.vertex_buf.resource.Get(), 0, dm.cpu_vertices.data(), len,
                                  D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER, true);
                pending_dirty_bytes += len;
                ++pending_partial_uploads;
            }
        });
    }

    void set_selection_overlay(const std::vector<OverlayVertex>& tris,
                               const std::vector<OverlayVertex>& lines) {
        overlay_tri_count = static_cast<uint32_t>(tris.size());
        if (!tris.empty()) {
            UINT64 bytes = tris.size() * sizeof(OverlayVertex);
            if (overlay_tri_buf.size < bytes) {
                wait_gpu();
                overlay_tri_buf.release();
                overlay_tri_buf = create_upload_buffer(bytes * 2);
            }
            std::memcpy(overlay_tri_buf.mapped, tris.data(), static_cast<size_t>(bytes));
        }
        overlay_line_count = static_cast<uint32_t>(lines.size());
        if (!lines.empty()) {
            UINT64 bytes = lines.size() * sizeof(OverlayVertex);
            if (overlay_line_buf.size < bytes) {
                wait_gpu();
                overlay_line_buf.release();
                overlay_line_buf = create_upload_buffer(bytes * 2);
            }
            std::memcpy(overlay_line_buf.mapped, lines.data(), static_cast<size_t>(bytes));
        }
    }

    void destroy_swapchain_resources(DxPaneSwapchain& sc) {
        sc.buffers[0].Reset();
        sc.buffers[1].Reset();
        sc.rtv_heap.Reset();
        sc.swapchain.Reset();
        sc.w = sc.h = 0;
    }

    bool rebuild_swapchain_rtvs(DxPaneSwapchain& sc) {
        if (!sc.swapchain) return false;
        D3D12_DESCRIPTOR_HEAP_DESC hd{};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        hd.NumDescriptors = 2;
        if (FAILED(device->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&sc.rtv_heap)))) return false;
        auto h = sc.rtv_heap->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 0; i < 2; ++i) {
            if (FAILED(sc.swapchain->GetBuffer(i, IID_PPV_ARGS(&sc.buffers[i])))) return false;
            device->CreateRenderTargetView(sc.buffers[i].Get(), nullptr, h);
            h.ptr += rtv_inc;
        }
        return true;
    }

    bool attach_native_surface(int pane_id, uint64_t native_handle, uint32_t w, uint32_t h) {
        if (!native_handle || !factory || !cmd_queue) return false;
        detach_native_surface(pane_id);
        HWND hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(native_handle));
        DxPaneSwapchain sc;
        sc.hwnd = hwnd;
        sc.w = std::max(w, 1u);
        sc.h = std::max(h, 1u);
        DXGI_SWAP_CHAIN_DESC1 sd{};
        sd.Width = sc.w;
        sd.Height = sc.h;
        sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        sd.SampleDesc.Count = 1;
        sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        sd.BufferCount = 2;
        sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        ComPtr<IDXGISwapChain1> sc1;
        if (FAILED(factory->CreateSwapChainForHwnd(cmd_queue.Get(), hwnd, &sd, nullptr, nullptr, &sc1))) {
            return false;
        }
        if (FAILED(sc1.As(&sc.swapchain))) return false;
        if (!rebuild_swapchain_rtvs(sc)) return false;
        pane_swapchains[pane_id] = std::move(sc);
        return true;
    }

    void detach_native_surface(int pane_id) {
        auto it = pane_swapchains.find(pane_id);
        if (it == pane_swapchains.end()) return;
        wait_gpu();
        destroy_swapchain_resources(it->second);
        pane_swapchains.erase(it);
    }

    bool has_native_surface(int pane_id) const {
        return pane_swapchains.find(pane_id) != pane_swapchains.end();
    }

    RenderStats render_scene_to_surface(int pane_id, const Scene& scene,
                                        std::optional<InstanceId> selected_instance,
                                        const RenderGraphConfig& cfg) {
        auto it = pane_swapchains.find(pane_id);
        if (it == pane_swapchains.end()) {
            return render_scene(scene, selected_instance, cfg);
        }
        return render_scene_impl(scene, selected_instance, cfg, &it->second);
    }

    RenderStats render_scene(const Scene& scene,
                             std::optional<InstanceId> selected_instance,
                             const RenderGraphConfig& cfg) {
        return render_scene_impl(scene, selected_instance, cfg, nullptr);
    }

    RenderStats render_scene_impl(const Scene& scene,
                                  std::optional<InstanceId> /*selected_instance*/,
                                  const RenderGraphConfig& cfg,
                                  DxPaneSwapchain* target_sc) {
        auto t0 = std::chrono::steady_clock::now();
        RenderStats stats{};
        stats.shading_mode = scene.shading_mode;
        stats.full_uploads = pending_full_uploads;
        stats.partial_uploads = pending_partial_uploads;
        stats.dirty_chunks_uploaded = pending_dirty_chunks;
        stats.dirty_bytes_uploaded = pending_dirty_bytes;
        pending_full_uploads = pending_partial_uploads = pending_dirty_chunks = 0;
        pending_dirty_bytes = 0;

        float aspect = static_cast<float>(width) / static_cast<float>(std::max(height, 1u));
        Mat4 vp = scene.camera.view_proj(aspect);
        Frustum frustum = Frustum::from_view_proj(vp);

        float az = to_radians(cfg.lighting.light_azimuth_deg);
        float el = to_radians(std::clamp(cfg.lighting.light_elevation_deg, 5.0f, 89.0f));
        Vec3 to_light{std::cos(el) * std::sin(az), std::sin(el), std::cos(el) * std::cos(az)};
        Vec3 light_dir = (-to_light).normalized();
        std::array<float, 3> light_col = cfg.lighting.key_color;
        float light_int = cfg.lighting.key_intensity;
        bool has_light = false;
        bool any_light_enabled = false;
        scene.lights.for_each([&](LightId, const SceneLight& l) {
            has_light = true;
            bool en = cfg.render_preview_mode ? l.render_enabled : scene.is_light_viewport_visible(l);
            if (en) any_light_enabled = true;
        });
        if (has_light && !any_light_enabled) {
            light_int = 0.0f;
        }

        FrameUniforms frame{};
        frame.view_proj = vp.to_cols_array_2d();
        Vec3 eye = scene.camera.eye();
        frame.camera_pos_exposure = {eye.x, eye.y, eye.z, cfg.exposure};
        frame.key_light_dir_intensity = {light_dir.x, light_dir.y, light_dir.z, light_int};
        frame.key_light_color_mode = {light_col[0], light_col[1], light_col[2],
                                      static_cast<float>(static_cast<uint32_t>(scene.shading_mode))};
        frame.grid_params_0 = {
            cfg.grid.minor_spacing,
            cfg.grid.major_spacing,
            cfg.grid.macro_spacing,
            cfg.grid.extent,
        };
        frame.grid_params_1 = {
            cfg.grid.infinite ? 1.0f : 0.0f,
            cfg.grid.fade_distance,
            cfg.grid.opacity,
            cfg.grid.show_axes ? 1.0f : 0.0f,
        };
        frame.shading_color_override = {
            cfg.display.shading_color[0],
            cfg.display.shading_color[1],
            cfg.display.shading_color[2],
            cfg.display.override_shading_color ? 1.0f : 0.0f,
        };
        frame.wire_sel_color = {
            cfg.display.wire_color[0],
            cfg.display.wire_color[1],
            cfg.display.wire_color[2],
            1.0f,
        };
        auto to_lin = [](float c) { return std::pow(std::clamp(c, 0.0f, 1.0f), 2.2f); };
        frame.selection_color = {
            to_lin(cfg.display.selection_color[0]),
            to_lin(cfg.display.selection_color[1]),
            to_lin(cfg.display.selection_color[2]),
            cfg.item_mode_active ? 1.0f : 0.0f,
        };
        frame.lighting_params = {
            cfg.lighting.ambient_strength,
            cfg.lighting.specular_strength,
            cfg.lighting.ao_strength,
            1.0f,
        };
        std::memcpy(frame_cb.mapped, &frame, sizeof(FrameUniforms));

        using BatchKey = std::pair<MeshId, MaterialId>;
        struct CullItem {
            bool valid = false;
            bool visible = false;
            uint64_t tri_cnt = 0;
            BatchKey key{};
            GpuInstance gi{};
        };
        std::vector<std::pair<InstanceId, const SceneInstance*>> flat_scene;
        flat_scene.reserve(scene.instances.size());
        scene.instances.for_each([&](InstanceId inst_id, const SceneInstance& inst) {
            bool vis = cfg.render_preview_mode ? scene.is_instance_render_visible(inst)
                                               : scene.is_instance_viewport_visible(inst);
            if (!vis) return;
            flat_scene.emplace_back(inst_id, &inst);
        });
        std::vector<CullItem> cull_out(flat_scene.size());
        ThreadPool::global().parallel_for(flat_scene.size(), 1024, [&](size_t begin, size_t end) {
            for (size_t i = begin; i < end; ++i) {
                InstanceId inst_id = flat_scene[i].first;
                const SceneInstance& inst = *flat_scene[i].second;
                auto mit = gpu_meshes.find(inst.mesh);
                if (mit == gpu_meshes.end()) continue;
                CullItem ci{};
                ci.valid = true;
                ci.tri_cnt = mit->second.index_count / 3;
                Mat4 model = inst.transform.to_matrix();
                if (cfg.frustum_culling && !frustum.intersects_aabb(mit->second.cpu_cache.bounds.transform(model))) {
                    ci.visible = false;
                    cull_out[i] = ci;
                    continue;
                }
                ci.visible = true;
                bool is_sel = (std::find(cfg.selected_instances.begin(), cfg.selected_instances.end(), inst_id) !=
                               cfg.selected_instances.end());
                ci.gi.model = model.to_cols_array_2d();
                ci.gi.meta = {is_sel ? 1.0f : 0.0f,
                              cfg.show_falloff_heatmap ? 1.0f : 0.0f, 0.0f, 0.0f};
                ci.key = {inst.mesh, inst.material};
                cull_out[i] = ci;
            }
        });
        std::map<BatchKey, std::vector<GpuInstance>> batches;
        for (const auto& ci : cull_out) {
            if (!ci.valid) continue;
            ++stats.total_instances;
            stats.triangles_total += ci.tri_cnt;
            if (!ci.visible) { ++stats.culled_instances; continue; }
            ++stats.visible_instances;
            stats.triangles += ci.tri_cnt;
            batches[ci.key].push_back(ci.gi);
        }

        struct DrawBatch { MeshId mesh_id; MaterialId mat_id; uint32_t first; uint32_t count; };
        std::vector<GpuInstance> flat_inst;
        std::vector<DrawBatch> draw_batches;
        for (const auto& [k, list] : batches) {
            uint32_t first = static_cast<uint32_t>(flat_inst.size());
            flat_inst.insert(flat_inst.end(), list.begin(), list.end());
            draw_batches.push_back({k.first, k.second, first, static_cast<uint32_t>(list.size())});
        }
        if (!flat_inst.empty()) {
            UINT64 bytes = flat_inst.size() * sizeof(GpuInstance);
            if (instance_buf.size < bytes) instance_buf = create_upload_buffer(bytes * 2);
            std::memcpy(instance_buf.mapped, flat_inst.data(), static_cast<size_t>(bytes));
        }

        if (target_sc && target_sc->swapchain && (target_sc->w != width || target_sc->h != height)) {
            wait_gpu();
            target_sc->buffers[0].Reset();
            target_sc->buffers[1].Reset();
            target_sc->rtv_heap.Reset();
            if (SUCCEEDED(target_sc->swapchain->ResizeBuffers(2, width, height, DXGI_FORMAT_R8G8B8A8_UNORM, 0)) &&
                rebuild_swapchain_rtvs(*target_sc)) {
                target_sc->w = width;
                target_sc->h = height;
            } else {
                target_sc = nullptr;
            }
        } else if (target_sc && (!target_sc->swapchain || !target_sc->buffers[0])) {
            target_sc = nullptr;
        }

        dx_check(cmd_alloc->Reset(), "cmd_alloc->Reset");
        dx_check(cmd_list->Reset(cmd_alloc.Get(), nullptr), "cmd_list->Reset");

        // Flush any queued staging DMA uploads into D3D12_HEAP_TYPE_DEFAULT VRAM before rendering.
        record_pending_copies();

        auto barrier = [&](ID3D12Resource* res, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
            D3D12_RESOURCE_BARRIER b{};
            b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
            b.Transition = {res, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, before, after};
            cmd_list->ResourceBarrier(1, &b);
        };

        barrier(hdr_tex.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        if (!target_sc) {
            barrier(ldr_tex.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
        }

        D3D12_VIEWPORT vp_d{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        D3D12_RECT sc_d{0, 0, static_cast<LONG>(width), static_cast<LONG>(height)};
        cmd_list->RSSetViewports(1, &vp_d);
        cmd_list->RSSetScissorRects(1, &sc_d);

        auto rtv0 = rtv_heap->GetCPUDescriptorHandleForHeapStart();
        auto dsv0 = dsv_heap->GetCPUDescriptorHandleForHeapStart();
        const float clear_col[4] = {cfg.bg_color[0], cfg.bg_color[1], cfg.bg_color[2], 1.0f};
        cmd_list->ClearRenderTargetView(rtv0, clear_col, 0, nullptr);
        cmd_list->ClearDepthStencilView(dsv0, D3D12_CLEAR_FLAG_DEPTH, 1.0f, 0, 0, nullptr);
        cmd_list->OMSetRenderTargets(1, &rtv0, FALSE, &dsv0);

        cmd_list->SetGraphicsRootSignature(scene_rs.Get());
        cmd_list->SetGraphicsRootConstantBufferView(0, frame_cb.resource->GetGPUVirtualAddress());

        bool draw_solid = (scene.shading_mode != ShadingMode::Wireframe);
        bool draw_wire = (scene.shading_mode == ShadingMode::ShadedWireframe ||
                          scene.shading_mode == ShadingMode::Wireframe ||
                          scene.shading_mode == ShadingMode::Solid);

        if (draw_solid && cfg.depth_prepass && !draw_batches.empty()) {
            cmd_list->SetPipelineState(depth_prepass_pso.Get());
            cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            for (const auto& b : draw_batches) {
                const auto& dm = gpu_meshes.at(b.mesh_id);
                if (dm.index_count == 0) continue;
                D3D12_VERTEX_BUFFER_VIEW vbvs[2]{
                    {dm.vertex_buf.resource->GetGPUVirtualAddress(), static_cast<UINT>(dm.vertex_buf.size), sizeof(GpuVertex)},
                    {instance_buf.resource->GetGPUVirtualAddress(), static_cast<UINT>(instance_buf.size), sizeof(GpuInstance)},
                };
                D3D12_INDEX_BUFFER_VIEW ibv{dm.index_buf.resource->GetGPUVirtualAddress(),
                                            static_cast<UINT>(dm.index_buf.size), DXGI_FORMAT_R32_UINT};
                cmd_list->IASetVertexBuffers(0, 2, vbvs);
                cmd_list->IASetIndexBuffer(&ibv);
                cmd_list->DrawIndexedInstanced(dm.index_count, b.count, 0, 0, b.first);
            }
        }

        if (draw_solid && !draw_batches.empty()) {
            cmd_list->SetPipelineState(pbr_pso.Get());
            cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            for (const auto& b : draw_batches) {
                const auto& dm = gpu_meshes.at(b.mesh_id);
                if (dm.index_count == 0) continue;
                PbrMaterial mat = scene.materials.contains(b.mat_id) ? scene.materials[b.mat_id] : PbrMaterial{};
                MaterialUniforms mu{};
                mu.base_color = mat.base_color;
                mu.params = {mat.metallic, mat.roughness, mat.clearcoat, 0.0f};
                mu.emissive = {mat.emissive[0], mat.emissive[1], mat.emissive[2], 0.0f};
                cmd_list->SetGraphicsRoot32BitConstants(1, sizeof(MaterialUniforms) / 4, &mu, 0);
                D3D12_VERTEX_BUFFER_VIEW vbvs[2]{
                    {dm.vertex_buf.resource->GetGPUVirtualAddress(), static_cast<UINT>(dm.vertex_buf.size), sizeof(GpuVertex)},
                    {instance_buf.resource->GetGPUVirtualAddress(), static_cast<UINT>(instance_buf.size), sizeof(GpuInstance)},
                };
                D3D12_INDEX_BUFFER_VIEW ibv{dm.index_buf.resource->GetGPUVirtualAddress(),
                                            static_cast<UINT>(dm.index_buf.size), DXGI_FORMAT_R32_UINT};
                cmd_list->IASetVertexBuffers(0, 2, vbvs);
                cmd_list->IASetIndexBuffer(&ibv);
                cmd_list->DrawIndexedInstanced(dm.index_count, b.count, 0, 0, b.first);
                ++stats.draw_calls;
            }
        }

        if (draw_wire && !draw_batches.empty()) {
            cmd_list->SetPipelineState(wireframe_pso.Get());
            cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
            for (const auto& b : draw_batches) {
                const auto& dm = gpu_meshes.at(b.mesh_id);
                uint32_t wc = (scene.shading_mode == ShadingMode::Solid)
                                  ? dm.sharp_wire_vertex_count
                                  : dm.wire_vertex_count;
                if (wc == 0) continue;
                D3D12_VERTEX_BUFFER_VIEW vbvs[2]{
                    {dm.wire_buf.resource->GetGPUVirtualAddress(), static_cast<UINT>(dm.wire_buf.size), sizeof(float) * 3},
                    {instance_buf.resource->GetGPUVirtualAddress(), static_cast<UINT>(instance_buf.size), sizeof(GpuInstance)},
                };
                cmd_list->IASetVertexBuffers(0, 2, vbvs);
                cmd_list->DrawInstanced(wc, b.count, 0, b.first);
                if (!draw_solid) ++stats.draw_calls;
            }
        }

        if (cfg.show_grid) {
            cmd_list->SetPipelineState(grid_pso.Get());
            cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmd_list->DrawInstanced(6, 1, 0, 0);
        }

        if (overlay_tri_count > 0 && overlay_tri_buf.resource) {
            cmd_list->SetPipelineState(overlay_tri_pso.Get());
            cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            D3D12_VERTEX_BUFFER_VIEW vbv{overlay_tri_buf.resource->GetGPUVirtualAddress(),
                                         static_cast<UINT>(overlay_tri_buf.size), sizeof(OverlayVertex)};
            cmd_list->IASetVertexBuffers(0, 1, &vbv);
            cmd_list->DrawInstanced(overlay_tri_count, 1, 0, 0);
        }
        if (overlay_line_count > 0 && overlay_line_buf.resource) {
            cmd_list->SetPipelineState(overlay_line_pso.Get());
            cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_LINELIST);
            D3D12_VERTEX_BUFFER_VIEW vbv{overlay_line_buf.resource->GetGPUVirtualAddress(),
                                         static_cast<UINT>(overlay_line_buf.size), sizeof(OverlayVertex)};
            cmd_list->IASetVertexBuffers(0, 1, &vbv);
            cmd_list->DrawInstanced(overlay_line_count, 1, 0, 0);
        }

        // Tonemap pass
        barrier(hdr_tex.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        if (target_sc && target_sc->swapchain) {
            UINT bb_idx = target_sc->swapchain->GetCurrentBackBufferIndex();
            ID3D12Resource* bb = target_sc->buffers[bb_idx].Get();
            barrier(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
            D3D12_CPU_DESCRIPTOR_HANDLE bb_rtv = target_sc->rtv_heap->GetCPUDescriptorHandleForHeapStart();
            bb_rtv.ptr += static_cast<SIZE_T>(bb_idx) * rtv_inc;
            cmd_list->OMSetRenderTargets(1, &bb_rtv, FALSE, nullptr);
            ID3D12DescriptorHeap* heaps[] = {srv_heap.Get()};
            cmd_list->SetDescriptorHeaps(1, heaps);
            cmd_list->SetGraphicsRootSignature(tonemap_rs.Get());
            cmd_list->SetPipelineState(tonemap_pso.Get());
            cmd_list->SetGraphicsRootDescriptorTable(0, srv_heap->GetGPUDescriptorHandleForHeapStart());
            TonemapParams tp{
                cfg.hdr_tonemap ? 1.0f : 0.0f,
                cfg.display.edge_antialiasing ? 1.0f : 0.0f,
                1.0f / static_cast<float>(std::max(width, 1u)),
                1.0f / static_cast<float>(std::max(height, 1u)),
            };
            cmd_list->SetGraphicsRoot32BitConstants(1, 4, &tp, 0);
            cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            cmd_list->DrawInstanced(3, 1, 0, 0);
            barrier(bb, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
            dx_check(cmd_list->Close(), "cmd_list->Close");
            auto t_prep = std::chrono::steady_clock::now();
            stats.cpu_prep_ms = std::chrono::duration<float, std::milli>(t_prep - t0).count();
            ID3D12CommandList* lists[] = {cmd_list.Get()};
            cmd_queue->ExecuteCommandLists(1, lists);
            target_sc->swapchain->Present(0, 0);
            wait_gpu();
            auto t_end = std::chrono::steady_clock::now();
            stats.frame_time_ms = std::chrono::duration<float, std::milli>(t_end - t0).count();
            return stats;
        }

        D3D12_CPU_DESCRIPTOR_HANDLE rtv1{rtv0.ptr + rtv_inc};
        cmd_list->OMSetRenderTargets(1, &rtv1, FALSE, nullptr);
        ID3D12DescriptorHeap* heaps[] = {srv_heap.Get()};
        cmd_list->SetDescriptorHeaps(1, heaps);
        cmd_list->SetGraphicsRootSignature(tonemap_rs.Get());
        cmd_list->SetPipelineState(tonemap_pso.Get());
        cmd_list->SetGraphicsRootDescriptorTable(0, srv_heap->GetGPUDescriptorHandleForHeapStart());
        TonemapParams tp{
            cfg.hdr_tonemap ? 1.0f : 0.0f,
            cfg.display.edge_antialiasing ? 1.0f : 0.0f,
            1.0f / static_cast<float>(std::max(width, 1u)),
            1.0f / static_cast<float>(std::max(height, 1u)),
        };
        cmd_list->SetGraphicsRoot32BitConstants(1, 4, &tp, 0);
        cmd_list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmd_list->DrawInstanced(3, 1, 0, 0);

        barrier(ldr_tex.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);

        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = ldr_tex.Get();
        src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = readback_buf.resource.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        dst.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, width, height, 1, row_pitch};
        cmd_list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);

        dx_check(cmd_list->Close(), "cmd_list->Close");
        auto t_prep = std::chrono::steady_clock::now();
        stats.cpu_prep_ms = std::chrono::duration<float, std::milli>(t_prep - t0).count();

        ID3D12CommandList* lists[] = {cmd_list.Get()};
        cmd_queue->ExecuteCommandLists(1, lists);
        wait_gpu();

        void* mapped = nullptr;
        D3D12_RANGE rr{0, static_cast<SIZE_T>(row_pitch) * height};
        dx_check(readback_buf.resource->Map(0, &rr, &mapped), "readback Map");
        for (uint32_t y = 0; y < height; ++y) {
            std::memcpy(tight_rgba.data() + static_cast<size_t>(y) * width * 4,
                        static_cast<const uint8_t*>(mapped) + static_cast<size_t>(y) * row_pitch,
                        static_cast<size_t>(width) * 4);
        }
        D3D12_RANGE wr{0, 0};
        readback_buf.resource->Unmap(0, &wr);

        auto t_end = std::chrono::steady_clock::now();
        stats.frame_time_ms = std::chrono::duration<float, std::milli>(t_end - t0).count();
        return stats;
    }
};

bool D3D12Backend::is_available() {
    ComPtr<IDXGIFactory6> fac;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(&fac)))) return false;
    ComPtr<IDXGIAdapter1> ad;
    if (SUCCEEDED(fac->EnumAdapters1(0, &ad))) {
        ComPtr<ID3D12Device> dev;
        if (SUCCEEDED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) {
            return true;
        }
    }
    if (SUCCEEDED(fac->EnumWarpAdapter(IID_PPV_ARGS(&ad)))) {
        ComPtr<ID3D12Device> dev;
        if (SUCCEEDED(D3D12CreateDevice(ad.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) {
            return true;
        }
    }
    return false;
}

#else

struct D3D12Backend::Impl {
    Impl(uint32_t, uint32_t, const std::filesystem::path&) {
        throw std::runtime_error("DirectX 12 backend is only available on Windows; use Vulkan on Linux/macOS.");
    }
    BackendInfo backend_info{};
    uint32_t width = 1;
    uint32_t height = 1;
    std::vector<uint8_t> tight_rgba;
    void resize(uint32_t, uint32_t) {}
    void clear_scene_cache() {}
    void set_selection_overlay(const std::vector<OverlayVertex>&, const std::vector<OverlayVertex>&) {}
    void sync_scene(Scene&, const FalloffCallback&) {}
    RenderStats render_scene(const Scene&, std::optional<InstanceId>, const RenderGraphConfig&) { return {}; }
    bool attach_native_surface(int, uint64_t, uint32_t, uint32_t) { return false; }
    void detach_native_surface(int) {}
    bool has_native_surface(int) const { return false; }
    RenderStats render_scene_to_surface(int, const Scene&, std::optional<InstanceId>, const RenderGraphConfig&) { return {}; }
};

bool D3D12Backend::is_available() { return false; }

#endif

D3D12Backend::D3D12Backend(uint32_t width, uint32_t height, const std::filesystem::path& shader_dir)
    : impl_(std::make_unique<Impl>(width, height, shader_dir)) {}

D3D12Backend::~D3D12Backend() = default;
BackendInfo D3D12Backend::info() const { return impl_->backend_info; }
uint32_t D3D12Backend::width() const { return impl_->width; }
uint32_t D3D12Backend::height() const { return impl_->height; }
void D3D12Backend::resize(uint32_t w, uint32_t h) { impl_->resize(w, h); }
void D3D12Backend::clear_scene_cache() { impl_->clear_scene_cache(); }
void D3D12Backend::set_selection_overlay(const std::vector<OverlayVertex>& tris,
                                         const std::vector<OverlayVertex>& lines) {
    impl_->set_selection_overlay(tris, lines);
}
void D3D12Backend::sync_scene(Scene& scene, const FalloffCallback& falloff_fn) {
    impl_->sync_scene(scene, falloff_fn);
}
RenderStats D3D12Backend::render_scene(const Scene& scene,
                                       std::optional<InstanceId> selected_instance,
                                       const RenderGraphConfig& cfg) {
    return impl_->render_scene(scene, selected_instance, cfg);
}
const uint8_t* D3D12Backend::readback_rgba() const {
    return impl_->tight_rgba.data();
}
bool D3D12Backend::attach_native_surface(int pane_id, uint64_t native_handle, uint32_t w, uint32_t h) {
    return impl_->attach_native_surface(pane_id, native_handle, w, h);
}
void D3D12Backend::detach_native_surface(int pane_id) {
    impl_->detach_native_surface(pane_id);
}
bool D3D12Backend::has_native_surface(int pane_id) const {
    return impl_->has_native_surface(pane_id);
}
RenderStats D3D12Backend::render_scene_to_surface(int pane_id, const Scene& scene,
                                                  std::optional<InstanceId> selected_instance,
                                                  const RenderGraphConfig& cfg) {
    return impl_->render_scene_to_surface(pane_id, scene, selected_instance, cfg);
}

} // namespace matcad
