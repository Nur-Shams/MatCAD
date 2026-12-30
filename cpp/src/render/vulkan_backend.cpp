#include "matcad/vulkan_backend.hpp"
#include "matcad/thread_pool.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace matcad {

namespace {

void vk_check(VkResult res, const char* what) {
    if (res != VK_SUCCESS) {
        throw std::runtime_error(std::string("Vulkan error in ") + what + " (VkResult=" + std::to_string(res) + ")");
    }
}

std::vector<uint32_t> load_spv(const std::filesystem::path& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        throw std::runtime_error("Failed to open SPIR-V shader: " + path.string());
    }
    auto size = f.tellg();
    if (size <= 0 || (size % 4) != 0) {
        throw std::runtime_error("Invalid SPIR-V shader size: " + path.string());
    }
    std::vector<uint32_t> words(static_cast<size_t>(size) / 4);
    f.seekg(0);
    f.read(reinterpret_cast<char*>(words.data()), size);
    return words;
}

struct AllocatedBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;

    void destroy(VkDevice dev) {
        if (mapped && memory != VK_NULL_HANDLE) {
            vkUnmapMemory(dev, memory);
            mapped = nullptr;
        }
        if (buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(dev, buffer, nullptr);
            buffer = VK_NULL_HANDLE;
        }
        if (memory != VK_NULL_HANDLE) {
            vkFreeMemory(dev, memory, nullptr);
            memory = VK_NULL_HANDLE;
        }
        size = 0;
    }
};

struct AllocatedImage {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;

    void destroy(VkDevice dev) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(dev, view, nullptr);
            view = VK_NULL_HANDLE;
        }
        if (image != VK_NULL_HANDLE) {
            vkDestroyImage(dev, image, nullptr);
            image = VK_NULL_HANDLE;
        }
        if (memory != VK_NULL_HANDLE) {
            vkFreeMemory(dev, memory, nullptr);
            memory = VK_NULL_HANDLE;
        }
    }
};

struct GpuMesh {
    RenderMeshData cpu_cache;
    std::vector<GpuVertex> cpu_vertices;
    AllocatedBuffer vertex_buf;
    AllocatedBuffer index_buf;
    AllocatedBuffer wire_buf;
    uint32_t index_count = 0;
    uint32_t wire_vertex_count = 0;
    uint32_t sharp_wire_vertex_count = 0;
    uint64_t synced_generation = 0;

    void destroy(VkDevice dev) {
        vertex_buf.destroy(dev);
        index_buf.destroy(dev);
        wire_buf.destroy(dev);
    }
};

struct PendingBufferCopy {
    VkBuffer dst = VK_NULL_HANDLE;
    VkDeviceSize dst_offset = 0;
    VkDeviceSize src_offset = 0;
    VkDeviceSize size = 0;
};

} // namespace

struct VulkanBackend::Impl {
    uint32_t width = 1280;
    uint32_t height = 720;
    std::filesystem::path shader_dir;
    BackendInfo backend_info{};

    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys_device = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties mem_props{};
    uint32_t queue_family = 0;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    VkCommandBuffer cmd_buf = VK_NULL_HANDLE;
    VkFence render_fence = VK_NULL_HANDLE;

    VkDescriptorPool desc_pool = VK_NULL_HANDLE;
    VkDescriptorSetLayout frame_dsl = VK_NULL_HANDLE;
    VkDescriptorSet frame_ds = VK_NULL_HANDLE;
    VkDescriptorSetLayout tonemap_dsl = VK_NULL_HANDLE;
    VkDescriptorSet tonemap_ds = VK_NULL_HANDLE;

    VkSampler hdr_sampler = VK_NULL_HANDLE;
    AllocatedBuffer frame_ubo;

    VkRenderPass hdr_render_pass = VK_NULL_HANDLE;
    VkRenderPass tonemap_render_pass = VK_NULL_HANDLE;

    AllocatedImage hdr_color;
    AllocatedImage depth_image;
    AllocatedImage ldr_color;
    VkFramebuffer hdr_fb = VK_NULL_HANDLE;
    VkFramebuffer tonemap_fb = VK_NULL_HANDLE;
    AllocatedBuffer readback_buf;

    VkPipelineLayout scene_pipe_layout = VK_NULL_HANDLE;
    VkPipelineLayout tonemap_pipe_layout = VK_NULL_HANDLE;

    VkPipeline depth_prepass_pipe = VK_NULL_HANDLE;
    VkPipeline pbr_pipe = VK_NULL_HANDLE;
    VkPipeline wireframe_pipe = VK_NULL_HANDLE;
    VkPipeline grid_pipe = VK_NULL_HANDLE;
    VkPipeline overlay_tri_pipe = VK_NULL_HANDLE;
    VkPipeline overlay_line_pipe = VK_NULL_HANDLE;
    VkPipeline tonemap_pipe = VK_NULL_HANDLE;

    std::unordered_map<MeshId, GpuMesh> gpu_meshes;
    AllocatedBuffer staging_buf;
    VkDeviceSize staging_cursor = 0;
    std::vector<PendingBufferCopy> pending_copies;

    AllocatedBuffer instance_buf;
    AllocatedBuffer overlay_tri_buf;
    uint32_t overlay_tri_count = 0;
    AllocatedBuffer overlay_line_buf;
    uint32_t overlay_line_count = 0;

    uint32_t pending_full_uploads = 0;
    uint32_t pending_partial_uploads = 0;
    uint32_t pending_dirty_chunks = 0;
    uint64_t pending_dirty_bytes = 0;

#ifdef _WIN32
    struct PaneSwapchain {
        HWND hwnd = nullptr;
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
        VkExtent2D extent{0, 0};
        std::vector<VkImage> images;
        std::vector<VkImageView> views;
        std::vector<VkFramebuffer> framebuffers;
        VkRenderPass render_pass = VK_NULL_HANDLE;
        VkPipeline tonemap_pipe = VK_NULL_HANDLE;
        VkSemaphore img_avail_sem = VK_NULL_HANDLE;
        VkSemaphore render_done_sem = VK_NULL_HANDLE;
    };
    bool wsi_enabled = false;
    bool swapchain_ext_enabled = false;
    std::unordered_map<int, PaneSwapchain> pane_swapchains;
#endif

    Impl(uint32_t w, uint32_t h, const std::filesystem::path& sdir)
        : width(std::max(w, 1u)), height(std::max(h, 1u)), shader_dir(sdir) {
        init_vulkan();
        create_render_passes();
        create_descriptors_and_layouts();
        create_pipelines();
        create_targets(width, height);
    }

    ~Impl() {
        if (device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device);
#ifdef _WIN32
            std::vector<int> sc_ids;
            sc_ids.reserve(pane_swapchains.size());
            for (const auto& [pid, _] : pane_swapchains) sc_ids.push_back(pid);
            for (int pid : sc_ids) detach_native_surface(pid);
#endif
            pending_copies.clear();
            clear_scene_cache();
            staging_buf.destroy(device);
            instance_buf.destroy(device);
            overlay_tri_buf.destroy(device);
            overlay_line_buf.destroy(device);
            destroy_targets();
            frame_ubo.destroy(device);

            auto destroy_pipe = [&](VkPipeline& p) {
                if (p != VK_NULL_HANDLE) { vkDestroyPipeline(device, p, nullptr); p = VK_NULL_HANDLE; }
            };
            destroy_pipe(depth_prepass_pipe);
            destroy_pipe(pbr_pipe);
            destroy_pipe(wireframe_pipe);
            destroy_pipe(grid_pipe);
            destroy_pipe(overlay_tri_pipe);
            destroy_pipe(overlay_line_pipe);
            destroy_pipe(tonemap_pipe);

            if (scene_pipe_layout) vkDestroyPipelineLayout(device, scene_pipe_layout, nullptr);
            if (tonemap_pipe_layout) vkDestroyPipelineLayout(device, tonemap_pipe_layout, nullptr);
            if (hdr_render_pass) vkDestroyRenderPass(device, hdr_render_pass, nullptr);
            if (tonemap_render_pass) vkDestroyRenderPass(device, tonemap_render_pass, nullptr);
            if (hdr_sampler) vkDestroySampler(device, hdr_sampler, nullptr);
            if (desc_pool) vkDestroyDescriptorPool(device, desc_pool, nullptr);
            if (frame_dsl) vkDestroyDescriptorSetLayout(device, frame_dsl, nullptr);
            if (tonemap_dsl) vkDestroyDescriptorSetLayout(device, tonemap_dsl, nullptr);
            if (render_fence) vkDestroyFence(device, render_fence, nullptr);
            if (cmd_pool) vkDestroyCommandPool(device, cmd_pool, nullptr);
            vkDestroyDevice(device, nullptr);
        }
        if (instance != VK_NULL_HANDLE) {
            vkDestroyInstance(instance, nullptr);
        }
    }

    uint32_t find_memory_type(uint32_t type_filter, VkMemoryPropertyFlags props) const {
        for (uint32_t i = 0; i < mem_props.memoryTypeCount; ++i) {
            if ((type_filter & (1u << i)) &&
                (mem_props.memoryTypes[i].propertyFlags & props) == props) {
                return i;
            }
        }
        throw std::runtime_error("Failed to find suitable Vulkan memory type");
    }

    AllocatedBuffer create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                                  VkMemoryPropertyFlags props, bool map_persistently) {
        AllocatedBuffer out;
        out.size = std::max<VkDeviceSize>(size, 64);

        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = out.size;
        bci.usage = usage;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        vk_check(vkCreateBuffer(device, &bci, nullptr, &out.buffer), "vkCreateBuffer");

        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(device, out.buffer, &req);

        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = find_memory_type(req.memoryTypeBits, props);
        vk_check(vkAllocateMemory(device, &mai, nullptr, &out.memory), "vkAllocateMemory(buffer)");
        vk_check(vkBindBufferMemory(device, out.buffer, out.memory, 0), "vkBindBufferMemory");

        if (map_persistently) {
            vk_check(vkMapMemory(device, out.memory, 0, out.size, 0, &out.mapped), "vkMapMemory");
        }
        return out;
    }

    AllocatedImage create_image(uint32_t w, uint32_t h, VkFormat fmt,
                                VkImageUsageFlags usage, VkImageAspectFlags aspect) {
        AllocatedImage out;
        VkImageCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        ici.imageType = VK_IMAGE_TYPE_2D;
        ici.format = fmt;
        ici.extent = {w, h, 1};
        ici.mipLevels = 1;
        ici.arrayLayers = 1;
        ici.samples = VK_SAMPLE_COUNT_1_BIT;
        ici.tiling = VK_IMAGE_TILING_OPTIMAL;
        ici.usage = usage;
        ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        vk_check(vkCreateImage(device, &ici, nullptr, &out.image), "vkCreateImage");

        VkMemoryRequirements req{};
        vkGetImageMemoryRequirements(device, out.image, &req);

        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = find_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        vk_check(vkAllocateMemory(device, &mai, nullptr, &out.memory), "vkAllocateMemory(image)");
        vk_check(vkBindImageMemory(device, out.image, out.memory, 0), "vkBindImageMemory");

        VkImageViewCreateInfo vci{};
        vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vci.image = out.image;
        vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vci.format = fmt;
        vci.subresourceRange = {aspect, 0, 1, 0, 1};
        vk_check(vkCreateImageView(device, &vci, nullptr, &out.view), "vkCreateImageView");
        return out;
    }

    VkShaderModule create_shader(const std::string& filename) {
        auto code = load_spv(shader_dir / filename);
        VkShaderModuleCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = code.size() * sizeof(uint32_t);
        ci.pCode = code.data();
        VkShaderModule mod = VK_NULL_HANDLE;
        vk_check(vkCreateShaderModule(device, &ci, nullptr, &mod), filename.c_str());
        return mod;
    }

    void init_vulkan() {
        VkApplicationInfo app{};
        app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app.pApplicationName = "MatCAD";
        app.applicationVersion = VK_MAKE_VERSION(0, 2, 0);
        app.pEngineName = "MatCAD-RHI";
        app.engineVersion = VK_MAKE_VERSION(0, 2, 0);
        app.apiVersion = VK_API_VERSION_1_2;

        VkInstanceCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ici.pApplicationInfo = &app;
#ifdef _WIN32
        std::vector<const char*> inst_exts;
        {
            uint32_t ext_cnt = 0;
            vkEnumerateInstanceExtensionProperties(nullptr, &ext_cnt, nullptr);
            std::vector<VkExtensionProperties> avail(ext_cnt);
            vkEnumerateInstanceExtensionProperties(nullptr, &ext_cnt, avail.data());
            auto has_ext = [&](const char* name) {
                for (const auto& e : avail) {
                    if (std::strcmp(e.extensionName, name) == 0) return true;
                }
                return false;
            };
            if (has_ext(VK_KHR_SURFACE_EXTENSION_NAME) && has_ext(VK_KHR_WIN32_SURFACE_EXTENSION_NAME)) {
                inst_exts.push_back(VK_KHR_SURFACE_EXTENSION_NAME);
                inst_exts.push_back(VK_KHR_WIN32_SURFACE_EXTENSION_NAME);
                wsi_enabled = true;
            }
        }
        ici.enabledExtensionCount = static_cast<uint32_t>(inst_exts.size());
        ici.ppEnabledExtensionNames = inst_exts.empty() ? nullptr : inst_exts.data();
#endif
        vk_check(vkCreateInstance(&ici, nullptr, &instance), "vkCreateInstance");

        uint32_t count = 0;
        vk_check(vkEnumeratePhysicalDevices(instance, &count, nullptr), "vkEnumeratePhysicalDevices(count)");
        if (count == 0) {
            throw std::runtime_error("No Vulkan physical devices found");
        }
        std::vector<VkPhysicalDevice> devs(count);
        vk_check(vkEnumeratePhysicalDevices(instance, &count, devs.data()), "vkEnumeratePhysicalDevices");

        // Prefer discrete GPU > integrated GPU > virtual/software (Lavapipe).
        auto rank_device = [](VkPhysicalDeviceType t) -> int {
            switch (t) {
                case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 4;
                case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 3;
                case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
                case VK_PHYSICAL_DEVICE_TYPE_CPU: return 1;
                default: return 0;
            }
        };

        int best_rank = -1;
        VkPhysicalDeviceProperties best_props{};
        for (VkPhysicalDevice d : devs) {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(d, &props);
            uint32_t qcount = 0;
            vkGetPhysicalDeviceQueueFamilyProperties(d, &qcount, nullptr);
            std::vector<VkQueueFamilyProperties> qprops(qcount);
            vkGetPhysicalDeviceQueueFamilyProperties(d, &qcount, qprops.data());

            for (uint32_t qi = 0; qi < qcount; ++qi) {
                if (qprops[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                    int r = rank_device(props.deviceType);
                    if (r > best_rank) {
                        best_rank = r;
                        phys_device = d;
                        queue_family = qi;
                        best_props = props;
                    }
                    break;
                }
            }
        }
        if (phys_device == VK_NULL_HANDLE) {
            throw std::runtime_error("No Vulkan graphics queue family available");
        }

        vkGetPhysicalDeviceMemoryProperties(phys_device, &mem_props);

        uint32_t v_major = VK_API_VERSION_MAJOR(best_props.apiVersion);
        uint32_t v_minor = VK_API_VERSION_MINOR(best_props.apiVersion);
        uint32_t v_patch = VK_API_VERSION_PATCH(best_props.apiVersion);
        backend_info.backend = GraphicsBackend::Vulkan;
        backend_info.backend_name = "Vulkan";
        backend_info.adapter_name = best_props.deviceName;
        backend_info.api_version = std::to_string(v_major) + "." + std::to_string(v_minor) + "." + std::to_string(v_patch);
        backend_info.is_software = (best_props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU);
        backend_info.device_local_vram = true;

        float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci.queueFamilyIndex = queue_family;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;

        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
#ifdef _WIN32
        std::vector<const char*> dev_exts;
        if (wsi_enabled) {
            uint32_t ext_cnt = 0;
            vkEnumerateDeviceExtensionProperties(phys_device, nullptr, &ext_cnt, nullptr);
            std::vector<VkExtensionProperties> avail(ext_cnt);
            vkEnumerateDeviceExtensionProperties(phys_device, nullptr, &ext_cnt, avail.data());
            for (const auto& e : avail) {
                if (std::strcmp(e.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
                    dev_exts.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
                    swapchain_ext_enabled = true;
                    break;
                }
            }
        }
        dci.enabledExtensionCount = static_cast<uint32_t>(dev_exts.size());
        dci.ppEnabledExtensionNames = dev_exts.empty() ? nullptr : dev_exts.data();
#endif
        vk_check(vkCreateDevice(phys_device, &dci, nullptr, &device), "vkCreateDevice");

        vkGetDeviceQueue(device, queue_family, 0, &queue);

        VkCommandPoolCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpci.queueFamilyIndex = queue_family;
        vk_check(vkCreateCommandPool(device, &cpci, nullptr, &cmd_pool), "vkCreateCommandPool");

        VkCommandBufferAllocateInfo cbai{};
        cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbai.commandPool = cmd_pool;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 1;
        vk_check(vkAllocateCommandBuffers(device, &cbai, &cmd_buf), "vkAllocateCommandBuffers");

        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vk_check(vkCreateFence(device, &fci, nullptr, &render_fence), "vkCreateFence");
    }

    void create_render_passes() {
        // Pass 1: HDR color (R16G16B16A16_SFLOAT) + Depth (D32_SFLOAT)
        VkAttachmentDescription hdr_atts[2]{};
        hdr_atts[0].format = VK_FORMAT_R16G16B16A16_SFLOAT;
        hdr_atts[0].samples = VK_SAMPLE_COUNT_1_BIT;
        hdr_atts[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        hdr_atts[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        hdr_atts[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        hdr_atts[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        hdr_atts[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        hdr_atts[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        hdr_atts[1].format = VK_FORMAT_D32_SFLOAT;
        hdr_atts[1].samples = VK_SAMPLE_COUNT_1_BIT;
        hdr_atts[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        hdr_atts[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        hdr_atts[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        hdr_atts[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        hdr_atts[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        hdr_atts[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference color_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkAttachmentReference depth_ref{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};

        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &color_ref;
        sub.pDepthStencilAttachment = &depth_ref;

        VkSubpassDependency dep{};
        dep.srcSubpass = 0;
        dep.dstSubpass = VK_SUBPASS_EXTERNAL;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

        VkRenderPassCreateInfo rpci{};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 2;
        rpci.pAttachments = hdr_atts;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        vk_check(vkCreateRenderPass(device, &rpci, nullptr, &hdr_render_pass), "hdr_render_pass");

        // Pass 2: LDR Tonemap (R8G8B8A8_UNORM -> TRANSFER_SRC_OPTIMAL)
        VkAttachmentDescription ldr_att{};
        ldr_att.format = VK_FORMAT_R8G8B8A8_UNORM;
        ldr_att.samples = VK_SAMPLE_COUNT_1_BIT;
        ldr_att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        ldr_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ldr_att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        ldr_att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        ldr_att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ldr_att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;

        VkAttachmentReference ldr_ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription tsub{};
        tsub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        tsub.colorAttachmentCount = 1;
        tsub.pColorAttachments = &ldr_ref;

        VkSubpassDependency tdep{};
        tdep.srcSubpass = 0;
        tdep.dstSubpass = VK_SUBPASS_EXTERNAL;
        tdep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        tdep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        tdep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        tdep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;

        VkRenderPassCreateInfo trpci{};
        trpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        trpci.attachmentCount = 1;
        trpci.pAttachments = &ldr_att;
        trpci.subpassCount = 1;
        trpci.pSubpasses = &tsub;
        trpci.dependencyCount = 1;
        trpci.pDependencies = &tdep;
        vk_check(vkCreateRenderPass(device, &trpci, nullptr, &tonemap_render_pass), "tonemap_render_pass");
    }

    void create_descriptors_and_layouts() {
        VkDescriptorSetLayoutBinding frame_bind{};
        frame_bind.binding = 0;
        frame_bind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        frame_bind.descriptorCount = 1;
        frame_bind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorSetLayoutCreateInfo fdsl{};
        fdsl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        fdsl.bindingCount = 1;
        fdsl.pBindings = &frame_bind;
        vk_check(vkCreateDescriptorSetLayout(device, &fdsl, nullptr, &frame_dsl), "frame_dsl");

        VkDescriptorSetLayoutBinding tm_bind{};
        tm_bind.binding = 0;
        tm_bind.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        tm_bind.descriptorCount = 1;
        tm_bind.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

        VkDescriptorSetLayoutCreateInfo tdsl{};
        tdsl.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        tdsl.bindingCount = 1;
        tdsl.pBindings = &tm_bind;
        vk_check(vkCreateDescriptorSetLayout(device, &tdsl, nullptr, &tonemap_dsl), "tonemap_dsl");

        VkDescriptorPoolSize pool_sizes[2]{
            {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 4},
            {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4},
        };
        VkDescriptorPoolCreateInfo dpci{};
        dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        dpci.maxSets = 8;
        dpci.poolSizeCount = 2;
        dpci.pPoolSizes = pool_sizes;
        vk_check(vkCreateDescriptorPool(device, &dpci, nullptr, &desc_pool), "vkCreateDescriptorPool");

        VkDescriptorSetLayout layouts[2] = {frame_dsl, tonemap_dsl};
        VkDescriptorSet sets[2]{};
        VkDescriptorSetAllocateInfo dsai{};
        dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsai.descriptorPool = desc_pool;
        dsai.descriptorSetCount = 2;
        dsai.pSetLayouts = layouts;
        vk_check(vkAllocateDescriptorSets(device, &dsai, sets), "vkAllocateDescriptorSets");
        frame_ds = sets[0];
        tonemap_ds = sets[1];

        frame_ubo = create_buffer(
            sizeof(FrameUniforms),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            true);

        VkDescriptorBufferInfo dbi{frame_ubo.buffer, 0, sizeof(FrameUniforms)};
        VkWriteDescriptorSet wds{};
        wds.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wds.dstSet = frame_ds;
        wds.dstBinding = 0;
        wds.descriptorCount = 1;
        wds.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        wds.pBufferInfo = &dbi;
        vkUpdateDescriptorSets(device, 1, &wds, 0, nullptr);

        VkSamplerCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sci.magFilter = VK_FILTER_LINEAR;
        sci.minFilter = VK_FILTER_LINEAR;
        sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        vk_check(vkCreateSampler(device, &sci, nullptr, &hdr_sampler), "vkCreateSampler");

        VkPushConstantRange mat_pc{};
        mat_pc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        mat_pc.offset = 0;
        mat_pc.size = sizeof(MaterialUniforms);

        VkPipelineLayoutCreateInfo splci{};
        splci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        splci.setLayoutCount = 1;
        splci.pSetLayouts = &frame_dsl;
        splci.pushConstantRangeCount = 1;
        splci.pPushConstantRanges = &mat_pc;
        vk_check(vkCreatePipelineLayout(device, &splci, nullptr, &scene_pipe_layout), "scene_pipe_layout");

        VkPushConstantRange tm_pc{};
        tm_pc.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        tm_pc.offset = 0;
        tm_pc.size = sizeof(TonemapParams);

        VkPipelineLayoutCreateInfo tplci{};
        tplci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        tplci.setLayoutCount = 1;
        tplci.pSetLayouts = &tonemap_dsl;
        tplci.pushConstantRangeCount = 1;
        tplci.pPushConstantRanges = &tm_pc;
        vk_check(vkCreatePipelineLayout(device, &tplci, nullptr, &tonemap_pipe_layout), "tonemap_pipe_layout");
    }

    void create_pipelines() {
        VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dyn_states;

        VkPipelineViewportStateCreateInfo vp{};
        vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vp.viewportCount = 1;
        vp.scissorCount = 1;

        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineRasterizationStateCreateInfo rast{};
        rast.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_NONE;
        rast.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rast.lineWidth = 1.0f;

        auto make_stage = [](VkShaderStageFlagBits stage, VkShaderModule mod) {
            VkPipelineShaderStageCreateInfo s{};
            s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            s.stage = stage;
            s.module = mod;
            s.pName = "main";
            return s;
        };

        // Instance attribute bindings shared across instanced pipelines
        auto instance_attrs = [](uint32_t binding) {
            std::array<VkVertexInputAttributeDescription, 5> a{};
            for (uint32_t i = 0; i < 4; ++i) {
                a[i] = {4 + i, binding, VK_FORMAT_R32G32B32A32_SFLOAT, i * 16};
            }
            a[4] = {8, binding, VK_FORMAT_R32G32B32A32_SFLOAT, 64};
            return a;
        };

        // 1. Depth Pre-Pass Pipeline
        {
            VkShaderModule vs = create_shader("depth_prepass.vert.spv");
            VkPipelineShaderStageCreateInfo stages[1] = {make_stage(VK_SHADER_STAGE_VERTEX_BIT, vs)};

            VkVertexInputBindingDescription binds[2]{
                {0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX},
                {1, sizeof(GpuInstance), VK_VERTEX_INPUT_RATE_INSTANCE},
            };
            auto ia = instance_attrs(1);
            VkVertexInputAttributeDescription attrs[6]{
                {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                ia[0], ia[1], ia[2], ia[3], ia[4],
            };
            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            vi.vertexBindingDescriptionCount = 2;
            vi.pVertexBindingDescriptions = binds;
            vi.vertexAttributeDescriptionCount = 6;
            vi.pVertexAttributeDescriptions = attrs;

            VkPipelineInputAssemblyStateCreateInfo iasm{};
            iasm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            iasm.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

            VkPipelineDepthStencilStateCreateInfo ds{};
            ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.depthTestEnable = VK_TRUE;
            ds.depthWriteEnable = VK_TRUE;
            ds.depthCompareOp = VK_COMPARE_OP_LESS;

            VkPipelineColorBlendAttachmentState cba{};
            cba.colorWriteMask = 0;
            VkPipelineColorBlendStateCreateInfo cb{};
            cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            cb.attachmentCount = 1;
            cb.pAttachments = &cba;

            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 1;
            gpci.pStages = stages;
            gpci.pVertexInputState = &vi;
            gpci.pInputAssemblyState = &iasm;
            gpci.pViewportState = &vp;
            gpci.pRasterizationState = &rast;
            gpci.pMultisampleState = &ms;
            gpci.pDepthStencilState = &ds;
            gpci.pColorBlendState = &cb;
            gpci.pDynamicState = &dyn;
            gpci.layout = scene_pipe_layout;
            gpci.renderPass = hdr_render_pass;
            vk_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &depth_prepass_pipe),
                     "depth_prepass_pipe");
            vkDestroyShaderModule(device, vs, nullptr);
        }

        // 2. PBR Forward Pipeline
        {
            VkShaderModule vs = create_shader("pbr_forward.vert.spv");
            VkShaderModule fs = create_shader("pbr_forward.frag.spv");
            VkPipelineShaderStageCreateInfo stages[2] = {
                make_stage(VK_SHADER_STAGE_VERTEX_BIT, vs),
                make_stage(VK_SHADER_STAGE_FRAGMENT_BIT, fs),
            };

            VkVertexInputBindingDescription binds[2]{
                {0, sizeof(GpuVertex), VK_VERTEX_INPUT_RATE_VERTEX},
                {1, sizeof(GpuInstance), VK_VERTEX_INPUT_RATE_INSTANCE},
            };
            auto ia = instance_attrs(1);
            VkVertexInputAttributeDescription attrs[9]{
                {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
                {2, 0, VK_FORMAT_R32G32_SFLOAT, 24},
                {3, 0, VK_FORMAT_R32_SFLOAT, 32},
                ia[0], ia[1], ia[2], ia[3], ia[4],
            };
            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            vi.vertexBindingDescriptionCount = 2;
            vi.pVertexBindingDescriptions = binds;
            vi.vertexAttributeDescriptionCount = 9;
            vi.pVertexAttributeDescriptions = attrs;

            VkPipelineInputAssemblyStateCreateInfo iasm{};
            iasm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            iasm.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

            VkPipelineDepthStencilStateCreateInfo ds{};
            ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.depthTestEnable = VK_TRUE;
            ds.depthWriteEnable = VK_TRUE;
            ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

            VkPipelineColorBlendAttachmentState cba{};
            cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo cb{};
            cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            cb.attachmentCount = 1;
            cb.pAttachments = &cba;

            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 2;
            gpci.pStages = stages;
            gpci.pVertexInputState = &vi;
            gpci.pInputAssemblyState = &iasm;
            gpci.pViewportState = &vp;
            gpci.pRasterizationState = &rast;
            gpci.pMultisampleState = &ms;
            gpci.pDepthStencilState = &ds;
            gpci.pColorBlendState = &cb;
            gpci.pDynamicState = &dyn;
            gpci.layout = scene_pipe_layout;
            gpci.renderPass = hdr_render_pass;
            vk_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &pbr_pipe), "pbr_pipe");
            vkDestroyShaderModule(device, vs, nullptr);
            vkDestroyShaderModule(device, fs, nullptr);
        }

        VkPipelineColorBlendAttachmentState alpha_cba{};
        alpha_cba.blendEnable = VK_TRUE;
        alpha_cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        alpha_cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        alpha_cba.colorBlendOp = VK_BLEND_OP_ADD;
        alpha_cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        alpha_cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        alpha_cba.alphaBlendOp = VK_BLEND_OP_ADD;
        alpha_cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                   VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

        VkPipelineColorBlendStateCreateInfo alpha_cb{};
        alpha_cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        alpha_cb.attachmentCount = 1;
        alpha_cb.pAttachments = &alpha_cba;

        VkPipelineDepthStencilStateCreateInfo read_ds{};
        read_ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        read_ds.depthTestEnable = VK_TRUE;
        read_ds.depthWriteEnable = VK_FALSE;
        read_ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

        // 3. Instanced Wireframe Pipeline
        {
            VkShaderModule vs = create_shader("wireframe.vert.spv");
            VkShaderModule fs = create_shader("wireframe.frag.spv");
            VkPipelineShaderStageCreateInfo stages[2] = {
                make_stage(VK_SHADER_STAGE_VERTEX_BIT, vs),
                make_stage(VK_SHADER_STAGE_FRAGMENT_BIT, fs),
            };
            VkVertexInputBindingDescription binds[2]{
                {0, sizeof(float) * 3, VK_VERTEX_INPUT_RATE_VERTEX},
                {1, sizeof(GpuInstance), VK_VERTEX_INPUT_RATE_INSTANCE},
            };
            auto ia = instance_attrs(1);
            VkVertexInputAttributeDescription attrs[6]{
                {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                ia[0], ia[1], ia[2], ia[3], ia[4],
            };
            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            vi.vertexBindingDescriptionCount = 2;
            vi.pVertexBindingDescriptions = binds;
            vi.vertexAttributeDescriptionCount = 6;
            vi.pVertexAttributeDescriptions = attrs;

            VkPipelineInputAssemblyStateCreateInfo iasm{};
            iasm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            iasm.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;

            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 2;
            gpci.pStages = stages;
            gpci.pVertexInputState = &vi;
            gpci.pInputAssemblyState = &iasm;
            gpci.pViewportState = &vp;
            gpci.pRasterizationState = &rast;
            gpci.pMultisampleState = &ms;
            gpci.pDepthStencilState = &read_ds;
            gpci.pColorBlendState = &alpha_cb;
            gpci.pDynamicState = &dyn;
            gpci.layout = scene_pipe_layout;
            gpci.renderPass = hdr_render_pass;
            vk_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &wireframe_pipe),
                     "wireframe_pipe");
            vkDestroyShaderModule(device, vs, nullptr);
            vkDestroyShaderModule(device, fs, nullptr);
        }

        // 4. Infinite Workplane Grid Pipeline
        {
            VkShaderModule vs = create_shader("grid.vert.spv");
            VkShaderModule fs = create_shader("grid.frag.spv");
            VkPipelineShaderStageCreateInfo stages[2] = {
                make_stage(VK_SHADER_STAGE_VERTEX_BIT, vs),
                make_stage(VK_SHADER_STAGE_FRAGMENT_BIT, fs),
            };
            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

            VkPipelineInputAssemblyStateCreateInfo iasm{};
            iasm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            iasm.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 2;
            gpci.pStages = stages;
            gpci.pVertexInputState = &vi;
            gpci.pInputAssemblyState = &iasm;
            gpci.pViewportState = &vp;
            gpci.pRasterizationState = &rast;
            gpci.pMultisampleState = &ms;
            gpci.pDepthStencilState = &read_ds;
            gpci.pColorBlendState = &alpha_cb;
            gpci.pDynamicState = &dyn;
            gpci.layout = scene_pipe_layout;
            gpci.renderPass = hdr_render_pass;
            vk_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &grid_pipe), "grid_pipe");
            vkDestroyShaderModule(device, vs, nullptr);
            vkDestroyShaderModule(device, fs, nullptr);
        }

        // 5. Selection Overlay Pipelines (Triangles & Lines)
        {
            VkShaderModule vs = create_shader("selection_overlay.vert.spv");
            VkShaderModule fs = create_shader("selection_overlay.frag.spv");
            VkPipelineShaderStageCreateInfo stages[2] = {
                make_stage(VK_SHADER_STAGE_VERTEX_BIT, vs),
                make_stage(VK_SHADER_STAGE_FRAGMENT_BIT, fs),
            };
            VkVertexInputBindingDescription bind{0, sizeof(OverlayVertex), VK_VERTEX_INPUT_RATE_VERTEX};
            VkVertexInputAttributeDescription attrs[2]{
                {0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 12},
            };
            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            vi.vertexBindingDescriptionCount = 1;
            vi.pVertexBindingDescriptions = &bind;
            vi.vertexAttributeDescriptionCount = 2;
            vi.pVertexAttributeDescriptions = attrs;

            VkPipelineInputAssemblyStateCreateInfo iasm{};
            iasm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            iasm.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 2;
            gpci.pStages = stages;
            gpci.pVertexInputState = &vi;
            gpci.pInputAssemblyState = &iasm;
            gpci.pViewportState = &vp;
            gpci.pRasterizationState = &rast;
            gpci.pMultisampleState = &ms;
            gpci.pDepthStencilState = &read_ds;
            gpci.pColorBlendState = &alpha_cb;
            gpci.pDynamicState = &dyn;
            gpci.layout = scene_pipe_layout;
            gpci.renderPass = hdr_render_pass;
            vk_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &overlay_tri_pipe),
                     "overlay_tri_pipe");

            iasm.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
            vk_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &overlay_line_pipe),
                     "overlay_line_pipe");

            vkDestroyShaderModule(device, vs, nullptr);
            vkDestroyShaderModule(device, fs, nullptr);
        }

        // 6. Fullscreen ACES Filmic Tonemap Pipeline
        {
            VkShaderModule vs = create_shader("tonemap.vert.spv");
            VkShaderModule fs = create_shader("tonemap.frag.spv");
            VkPipelineShaderStageCreateInfo stages[2] = {
                make_stage(VK_SHADER_STAGE_VERTEX_BIT, vs),
                make_stage(VK_SHADER_STAGE_FRAGMENT_BIT, fs),
            };
            VkPipelineVertexInputStateCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
            VkPipelineInputAssemblyStateCreateInfo iasm{};
            iasm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
            iasm.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineDepthStencilStateCreateInfo no_ds{};
            no_ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            VkPipelineColorBlendAttachmentState cba{};
            cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo cb{};
            cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
            cb.attachmentCount = 1;
            cb.pAttachments = &cba;

            VkGraphicsPipelineCreateInfo gpci{};
            gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
            gpci.stageCount = 2;
            gpci.pStages = stages;
            gpci.pVertexInputState = &vi;
            gpci.pInputAssemblyState = &iasm;
            gpci.pViewportState = &vp;
            gpci.pRasterizationState = &rast;
            gpci.pMultisampleState = &ms;
            gpci.pDepthStencilState = &no_ds;
            gpci.pColorBlendState = &cb;
            gpci.pDynamicState = &dyn;
            gpci.layout = tonemap_pipe_layout;
            gpci.renderPass = tonemap_render_pass;
            vk_check(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &tonemap_pipe),
                     "tonemap_pipe");
            vkDestroyShaderModule(device, vs, nullptr);
            vkDestroyShaderModule(device, fs, nullptr);
        }
    }

    void destroy_targets() {
        if (hdr_fb) { vkDestroyFramebuffer(device, hdr_fb, nullptr); hdr_fb = VK_NULL_HANDLE; }
        if (tonemap_fb) { vkDestroyFramebuffer(device, tonemap_fb, nullptr); tonemap_fb = VK_NULL_HANDLE; }
        hdr_color.destroy(device);
        depth_image.destroy(device);
        ldr_color.destroy(device);
        readback_buf.destroy(device);
    }

    void create_targets(uint32_t w, uint32_t h) {
        width = std::max(w, 1u);
        height = std::max(h, 1u);

        hdr_color = create_image(
            width, height, VK_FORMAT_R16G16B16A16_SFLOAT,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT);

        depth_image = create_image(
            width, height, VK_FORMAT_D32_SFLOAT,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
            VK_IMAGE_ASPECT_DEPTH_BIT);

        ldr_color = create_image(
            width, height, VK_FORMAT_R8G8B8A8_UNORM,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            VK_IMAGE_ASPECT_COLOR_BIT);

        VkImageView hdr_views[2] = {hdr_color.view, depth_image.view};
        VkFramebufferCreateInfo fb1{};
        fb1.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fb1.renderPass = hdr_render_pass;
        fb1.attachmentCount = 2;
        fb1.pAttachments = hdr_views;
        fb1.width = width;
        fb1.height = height;
        fb1.layers = 1;
        vk_check(vkCreateFramebuffer(device, &fb1, nullptr, &hdr_fb), "hdr_fb");

        VkFramebufferCreateInfo fb2{};
        fb2.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fb2.renderPass = tonemap_render_pass;
        fb2.attachmentCount = 1;
        fb2.pAttachments = &ldr_color.view;
        fb2.width = width;
        fb2.height = height;
        fb2.layers = 1;
        vk_check(vkCreateFramebuffer(device, &fb2, nullptr, &tonemap_fb), "tonemap_fb");

        VkDescriptorImageInfo dii{hdr_sampler, hdr_color.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet wds{};
        wds.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wds.dstSet = tonemap_ds;
        wds.dstBinding = 0;
        wds.descriptorCount = 1;
        wds.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wds.pImageInfo = &dii;
        vkUpdateDescriptorSets(device, 1, &wds, 0, nullptr);

        readback_buf = create_buffer(
            static_cast<VkDeviceSize>(width) * height * 4,
            VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            true);
        std::memset(readback_buf.mapped, 0, static_cast<size_t>(width) * height * 4);
    }

    void resize(uint32_t w, uint32_t h) {
        w = std::max(w, 1u);
        h = std::max(h, 1u);
        if (w == width && h == height) return;
        vkDeviceWaitIdle(device);
        destroy_targets();
        create_targets(w, h);
    }

    void flush_pending_copies_immediate() {
        if (pending_copies.empty()) return;
        vk_check(vkWaitForFences(device, 1, &render_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences(flush)");
        vk_check(vkResetFences(device, 1, &render_fence), "vkResetFences(flush)");
        vk_check(vkResetCommandBuffer(cmd_buf, 0), "vkResetCommandBuffer(flush)");

        VkCommandBufferBeginInfo cbbi{};
        cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vk_check(vkBeginCommandBuffer(cmd_buf, &cbbi), "vkBeginCommandBuffer(flush)");
        record_pending_copies(cmd_buf);
        vk_check(vkEndCommandBuffer(cmd_buf), "vkEndCommandBuffer(flush)");

        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd_buf;
        vk_check(vkQueueSubmit(queue, 1, &si, render_fence), "vkQueueSubmit(flush)");
        vk_check(vkWaitForFences(device, 1, &render_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences(flush_end)");
    }

    void ensure_staging(VkDeviceSize needed) {
        VkDeviceSize aligned = (staging_cursor + 15) & ~VkDeviceSize(15);
        if (staging_buf.buffer != VK_NULL_HANDLE && aligned + needed <= staging_buf.size) {
            return;
        }
        if (!pending_copies.empty()) {
            flush_pending_copies_immediate();
        }
        if (staging_buf.buffer == VK_NULL_HANDLE || needed > staging_buf.size) {
            staging_buf.destroy(device);
            VkDeviceSize cap = std::max<VkDeviceSize>(needed * 2, 16ull * 1024ull * 1024ull);
            staging_buf = create_buffer(
                cap,
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                true);
        }
        staging_cursor = 0;
    }

    void queue_buffer_copy(VkBuffer dst, VkDeviceSize dst_off, const void* src, VkDeviceSize bytes) {
        if (bytes == 0 || dst == VK_NULL_HANDLE || !src) return;
        ensure_staging(bytes);
        VkDeviceSize src_off = (staging_cursor + 15) & ~VkDeviceSize(15);
        std::memcpy(static_cast<uint8_t*>(staging_buf.mapped) + src_off, src, static_cast<size_t>(bytes));
        staging_cursor = src_off + bytes;
        pending_copies.push_back({dst, dst_off, src_off, bytes});
    }

    void record_pending_copies(VkCommandBuffer cb) {
        if (pending_copies.empty()) return;
        for (const auto& op : pending_copies) {
            VkBufferCopy region{op.src_offset, op.dst_offset, op.size};
            vkCmdCopyBuffer(cb, staging_buf.buffer, op.dst, 1, &region);
        }
        VkMemoryBarrier mb{};
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_INDEX_READ_BIT;
        vkCmdPipelineBarrier(
            cb,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
            0, 1, &mb, 0, nullptr, 0, nullptr);
        pending_copies.clear();
        staging_cursor = 0;
    }

    void clear_scene_cache() {
        vkDeviceWaitIdle(device);
        pending_copies.clear();
        staging_cursor = 0;
        for (auto& [id, gm] : gpu_meshes) gm.destroy(device);
        gpu_meshes.clear();
    }

    void upload_full_mesh(MeshId mesh_id, const HalfEdgeMesh& mesh, const FalloffCallback& falloff_fn) {
        auto it = gpu_meshes.find(mesh_id);
        if (it != gpu_meshes.end()) {
            flush_pending_copies_immediate();
            vkDeviceWaitIdle(device);
            it->second.destroy(device);
            gpu_meshes.erase(it);
        }

        GpuMesh gm;
        gm.cpu_cache = mesh.triangulate();
        gm.synced_generation = mesh.generation;

        std::optional<std::vector<float>> weights =
            falloff_fn ? falloff_fn(mesh_id, gm.cpu_cache.positions) : std::nullopt;

        size_t n = gm.cpu_cache.positions.size();
        gm.cpu_vertices.resize(n);
        for (size_t i = 0; i < n; ++i) {
            GpuVertex& v = gm.cpu_vertices[i];
            std::memcpy(v.position, gm.cpu_cache.positions[i].data(), 12);
            std::memcpy(v.normal, gm.cpu_cache.normals[i].data(), 12);
            std::memcpy(v.uv, gm.cpu_cache.uvs[i].data(), 8);
            v.falloff_weight = (weights && i < weights->size()) ? (*weights)[i] : 0.0f;
        }

        // Allocate mesh buffers in DEVICE_LOCAL VRAM and DMA-stage via transfer copies.
        if (!gm.cpu_vertices.empty()) {
            VkDeviceSize bytes = gm.cpu_vertices.size() * sizeof(GpuVertex);
            gm.vertex_buf = create_buffer(
                bytes,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                false);
            queue_buffer_copy(gm.vertex_buf.buffer, 0, gm.cpu_vertices.data(), bytes);
        }
        if (!gm.cpu_cache.indices.empty()) {
            VkDeviceSize bytes = gm.cpu_cache.indices.size() * sizeof(uint32_t);
            gm.index_buf = create_buffer(
                bytes,
                VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                false);
            queue_buffer_copy(gm.index_buf.buffer, 0, gm.cpu_cache.indices.data(), bytes);
            gm.index_count = static_cast<uint32_t>(gm.cpu_cache.indices.size());
        }
        if (!gm.cpu_cache.wireframe_positions.empty()) {
            VkDeviceSize bytes = gm.cpu_cache.wireframe_positions.size() * sizeof(float) * 3;
            gm.wire_buf = create_buffer(
                bytes,
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                false);
            queue_buffer_copy(gm.wire_buf.buffer, 0, gm.cpu_cache.wireframe_positions.data(), bytes);
            gm.wire_vertex_count = static_cast<uint32_t>(gm.cpu_cache.wireframe_positions.size());
            gm.sharp_wire_vertex_count = gm.cpu_cache.sharp_wire_vertex_count;
        }

        gpu_meshes.emplace(mesh_id, std::move(gm));
        ++pending_full_uploads;
    }

    void sync_scene(Scene& scene, const FalloffCallback& falloff_fn) {
        // Drop GPU meshes no longer present in scene.
        bool any_removed = false;
        for (auto it = gpu_meshes.begin(); it != gpu_meshes.end();) {
            if (!scene.meshes.contains(it->first)) {
                if (!any_removed) {
                    flush_pending_copies_immediate();
                    vkDeviceWaitIdle(device);
                    any_removed = true;
                }
                it->second.destroy(device);
                it = gpu_meshes.erase(it);
            } else {
                ++it;
            }
        }

        scene.meshes.for_each([&](MeshId mesh_id, HalfEdgeMesh& mesh) {
            auto it = gpu_meshes.find(mesh_id);
            bool needs_full = (it == gpu_meshes.end()) || mesh.dirty.topology;
            if (needs_full) {
                upload_full_mesh(mesh_id, mesh, falloff_fn);
                mesh.clear_dirty();
                return;
            }

            GpuMesh& gm = it->second;
            std::optional<std::vector<float>> weights =
                falloff_fn ? falloff_fn(mesh_id, gm.cpu_cache.positions) : std::nullopt;

            if (mesh.dirty.positions || mesh.dirty.normals || mesh.generation != gm.synced_generation) {
                DirtyChunkUpdate upd = gm.cpu_cache.update_dirty_chunks(mesh);
                gm.synced_generation = mesh.generation;

                size_t total_verts = gm.cpu_vertices.size();
                for (size_t chunk : upd.vertex_chunks) {
                    size_t start = chunk * kDirtyChunkSize;
                    size_t end = std::min(start + kDirtyChunkSize, total_verts);
                    if (start >= end) continue;
                    for (size_t i = start; i < end; ++i) {
                        GpuVertex& v = gm.cpu_vertices[i];
                        std::memcpy(v.position, gm.cpu_cache.positions[i].data(), 12);
                        std::memcpy(v.normal, gm.cpu_cache.normals[i].data(), 12);
                        if (weights && i < weights->size()) v.falloff_weight = (*weights)[i];
                    }
                    if (gm.vertex_buf.buffer != VK_NULL_HANDLE) {
                        VkDeviceSize byte_off = start * sizeof(GpuVertex);
                        VkDeviceSize byte_len = (end - start) * sizeof(GpuVertex);
                        queue_buffer_copy(gm.vertex_buf.buffer, byte_off, gm.cpu_vertices.data() + start, byte_len);
                        pending_dirty_bytes += byte_len;
                        ++pending_dirty_chunks;
                    }
                }

                size_t total_wires = gm.cpu_cache.wireframe_positions.size();
                for (size_t chunk : upd.wireframe_chunks) {
                    size_t start = chunk * kDirtyChunkSize;
                    size_t end = std::min(start + kDirtyChunkSize, total_wires);
                    if (start >= end || gm.wire_buf.buffer == VK_NULL_HANDLE) continue;
                    VkDeviceSize byte_off = start * sizeof(float) * 3;
                    VkDeviceSize byte_len = (end - start) * sizeof(float) * 3;
                    queue_buffer_copy(gm.wire_buf.buffer, byte_off, gm.cpu_cache.wireframe_positions.data() + start, byte_len);
                    pending_dirty_bytes += byte_len;
                    ++pending_dirty_chunks;
                }

                ++pending_partial_uploads;
                mesh.clear_dirty();
            } else if (weights && weights->size() == gm.cpu_vertices.size() && gm.vertex_buf.buffer != VK_NULL_HANDLE) {
                for (size_t i = 0; i < gm.cpu_vertices.size(); ++i) {
                    gm.cpu_vertices[i].falloff_weight = (*weights)[i];
                }
                VkDeviceSize bytes = gm.cpu_vertices.size() * sizeof(GpuVertex);
                queue_buffer_copy(gm.vertex_buf.buffer, 0, gm.cpu_vertices.data(), bytes);
                pending_dirty_bytes += bytes;
                ++pending_partial_uploads;
            }
        });
    }

    void set_selection_overlay(const std::vector<OverlayVertex>& tris,
                               const std::vector<OverlayVertex>& lines) {
        VkMemoryPropertyFlags host_coh = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

        overlay_tri_count = static_cast<uint32_t>(tris.size());
        if (!tris.empty()) {
            VkDeviceSize bytes = tris.size() * sizeof(OverlayVertex);
            if (overlay_tri_buf.size < bytes) {
                vkDeviceWaitIdle(device);
                overlay_tri_buf.destroy(device);
                overlay_tri_buf = create_buffer(bytes * 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, host_coh, true);
            }
            std::memcpy(overlay_tri_buf.mapped, tris.data(), bytes);
        }

        overlay_line_count = static_cast<uint32_t>(lines.size());
        if (!lines.empty()) {
            VkDeviceSize bytes = lines.size() * sizeof(OverlayVertex);
            if (overlay_line_buf.size < bytes) {
                vkDeviceWaitIdle(device);
                overlay_line_buf.destroy(device);
                overlay_line_buf = create_buffer(bytes * 2, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, host_coh, true);
            }
            std::memcpy(overlay_line_buf.mapped, lines.data(), bytes);
        }
    }

#ifdef _WIN32
    void destroy_swapchain_views_and_fbs(PaneSwapchain& sc) {
        for (auto fb : sc.framebuffers) {
            if (fb) vkDestroyFramebuffer(device, fb, nullptr);
        }
        sc.framebuffers.clear();
        for (auto v : sc.views) {
            if (v) vkDestroyImageView(device, v, nullptr);
        }
        sc.views.clear();
        sc.images.clear();
    }

    bool create_swapchain_pass_and_pipe(PaneSwapchain& sc) {
        if (sc.tonemap_pipe) { vkDestroyPipeline(device, sc.tonemap_pipe, nullptr); sc.tonemap_pipe = VK_NULL_HANDLE; }
        if (sc.render_pass) { vkDestroyRenderPass(device, sc.render_pass, nullptr); sc.render_pass = VK_NULL_HANDLE; }

        VkAttachmentDescription att{};
        att.format = sc.format;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &ref;

        VkSubpassDependency dep{};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

        VkRenderPassCreateInfo rpci{};
        rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpci.attachmentCount = 1;
        rpci.pAttachments = &att;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (vkCreateRenderPass(device, &rpci, nullptr, &sc.render_pass) != VK_SUCCESS) return false;

        VkShaderModule vs = create_shader("tonemap.vert.spv");
        VkShaderModule fs = create_shader("tonemap.frag.spv");
        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vs;
        stages[0].pName = "main";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = fs;
        stages[1].pName = "main";

        VkPipelineVertexInputStateCreateInfo vi{};
        vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        VkPipelineInputAssemblyStateCreateInfo iasm{};
        iasm.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        iasm.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{};
        vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vp.viewportCount = 1;
        vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rast{};
        rast.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.cullMode = VK_CULL_MODE_NONE;
        rast.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo no_ds{};
        no_ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                             VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;
        VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dyn_states;

        VkGraphicsPipelineCreateInfo gpci{};
        gpci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gpci.stageCount = 2;
        gpci.pStages = stages;
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &iasm;
        gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rast;
        gpci.pMultisampleState = &ms;
        gpci.pDepthStencilState = &no_ds;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &dyn;
        gpci.layout = tonemap_pipe_layout;
        gpci.renderPass = sc.render_pass;
        VkResult r = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &sc.tonemap_pipe);
        vkDestroyShaderModule(device, vs, nullptr);
        vkDestroyShaderModule(device, fs, nullptr);
        return r == VK_SUCCESS;
    }

    bool recreate_swapchain(PaneSwapchain& sc, uint32_t w, uint32_t h) {
        if (!sc.surface) return false;
        vkDeviceWaitIdle(device);
        VkSurfaceCapabilitiesKHR caps{};
        if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys_device, sc.surface, &caps) != VK_SUCCESS) return false;
        uint32_t fmt_cnt = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(phys_device, sc.surface, &fmt_cnt, nullptr);
        if (fmt_cnt == 0) return false;
        std::vector<VkSurfaceFormatKHR> fmts(fmt_cnt);
        vkGetPhysicalDeviceSurfaceFormatsKHR(phys_device, sc.surface, &fmt_cnt, fmts.data());
        VkSurfaceFormatKHR chosen = fmts[0];
        for (const auto& f : fmts) {
            if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) {
                chosen = f;
                break;
            }
        }
        VkExtent2D ext{std::max(w, 1u), std::max(h, 1u)};
        if (caps.currentExtent.width != UINT32_MAX) {
            ext = caps.currentExtent;
        } else {
            ext.width = std::clamp(ext.width, caps.minImageExtent.width, caps.maxImageExtent.width);
            ext.height = std::clamp(ext.height, caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (ext.width == 0 || ext.height == 0) return false;

        uint32_t img_cnt = std::max(caps.minImageCount, 2u);
        if (caps.maxImageCount > 0) img_cnt = std::min(img_cnt, caps.maxImageCount);

        bool need_pass = (sc.render_pass == VK_NULL_HANDLE || sc.format != chosen.format);
        sc.format = chosen.format;
        sc.extent = ext;
        if (need_pass && !create_swapchain_pass_and_pipe(sc)) return false;

        VkSwapchainKHR old_sc = sc.swapchain;
        destroy_swapchain_views_and_fbs(sc);

        VkSwapchainCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        sci.surface = sc.surface;
        sci.minImageCount = img_cnt;
        sci.imageFormat = chosen.format;
        sci.imageColorSpace = chosen.colorSpace;
        sci.imageExtent = ext;
        sci.imageArrayLayers = 1;
        sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sci.preTransform = caps.currentTransform;
        sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        sci.clipped = VK_TRUE;
        sci.oldSwapchain = old_sc;

        VkSwapchainKHR new_sc = VK_NULL_HANDLE;
        VkResult r = vkCreateSwapchainKHR(device, &sci, nullptr, &new_sc);
        if (old_sc) vkDestroySwapchainKHR(device, old_sc, nullptr);
        if (r != VK_SUCCESS) { sc.swapchain = VK_NULL_HANDLE; return false; }
        sc.swapchain = new_sc;

        uint32_t real_cnt = 0;
        vkGetSwapchainImagesKHR(device, sc.swapchain, &real_cnt, nullptr);
        sc.images.resize(real_cnt);
        vkGetSwapchainImagesKHR(device, sc.swapchain, &real_cnt, sc.images.data());
        sc.views.resize(real_cnt, VK_NULL_HANDLE);
        sc.framebuffers.resize(real_cnt, VK_NULL_HANDLE);
        for (uint32_t i = 0; i < real_cnt; ++i) {
            VkImageViewCreateInfo vci{};
            vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vci.image = sc.images[i];
            vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vci.format = sc.format;
            vci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (vkCreateImageView(device, &vci, nullptr, &sc.views[i]) != VK_SUCCESS) return false;
            VkFramebufferCreateInfo fci{};
            fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fci.renderPass = sc.render_pass;
            fci.attachmentCount = 1;
            fci.pAttachments = &sc.views[i];
            fci.width = sc.extent.width;
            fci.height = sc.extent.height;
            fci.layers = 1;
            if (vkCreateFramebuffer(device, &fci, nullptr, &sc.framebuffers[i]) != VK_SUCCESS) return false;
        }
        return true;
    }

    bool attach_native_surface(int pane_id, uint64_t native_handle, uint32_t w, uint32_t h) {
        if (!wsi_enabled || !swapchain_ext_enabled || !native_handle) return false;
        detach_native_surface(pane_id);
        PaneSwapchain sc;
        sc.hwnd = reinterpret_cast<HWND>(static_cast<uintptr_t>(native_handle));
        VkWin32SurfaceCreateInfoKHR wci{};
        wci.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
        wci.hinstance = GetModuleHandleW(nullptr);
        wci.hwnd = sc.hwnd;
        if (vkCreateWin32SurfaceKHR(instance, &wci, nullptr, &sc.surface) != VK_SUCCESS) return false;
        VkBool32 supported = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(phys_device, queue_family, sc.surface, &supported);
        if (!supported) {
            vkDestroySurfaceKHR(instance, sc.surface, nullptr);
            return false;
        }
        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (vkCreateSemaphore(device, &sci, nullptr, &sc.img_avail_sem) != VK_SUCCESS ||
            vkCreateSemaphore(device, &sci, nullptr, &sc.render_done_sem) != VK_SUCCESS) {
            if (sc.img_avail_sem) vkDestroySemaphore(device, sc.img_avail_sem, nullptr);
            if (sc.render_done_sem) vkDestroySemaphore(device, sc.render_done_sem, nullptr);
            vkDestroySurfaceKHR(instance, sc.surface, nullptr);
            return false;
        }
        if (!recreate_swapchain(sc, w, h)) {
            destroy_swapchain_views_and_fbs(sc);
            if (sc.swapchain) vkDestroySwapchainKHR(device, sc.swapchain, nullptr);
            if (sc.tonemap_pipe) vkDestroyPipeline(device, sc.tonemap_pipe, nullptr);
            if (sc.render_pass) vkDestroyRenderPass(device, sc.render_pass, nullptr);
            vkDestroySemaphore(device, sc.img_avail_sem, nullptr);
            vkDestroySemaphore(device, sc.render_done_sem, nullptr);
            vkDestroySurfaceKHR(instance, sc.surface, nullptr);
            return false;
        }
        pane_swapchains[pane_id] = std::move(sc);
        return true;
    }

    void detach_native_surface(int pane_id) {
        auto it = pane_swapchains.find(pane_id);
        if (it == pane_swapchains.end()) return;
        vkDeviceWaitIdle(device);
        auto& sc = it->second;
        destroy_swapchain_views_and_fbs(sc);
        if (sc.swapchain) vkDestroySwapchainKHR(device, sc.swapchain, nullptr);
        if (sc.tonemap_pipe) vkDestroyPipeline(device, sc.tonemap_pipe, nullptr);
        if (sc.render_pass) vkDestroyRenderPass(device, sc.render_pass, nullptr);
        if (sc.img_avail_sem) vkDestroySemaphore(device, sc.img_avail_sem, nullptr);
        if (sc.render_done_sem) vkDestroySemaphore(device, sc.render_done_sem, nullptr);
        if (sc.surface) vkDestroySurfaceKHR(instance, sc.surface, nullptr);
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
#else
    bool attach_native_surface(int, uint64_t, uint32_t, uint32_t) { return false; }
    void detach_native_surface(int) {}
    bool has_native_surface(int) const { return false; }
    RenderStats render_scene_to_surface(int, const Scene& scene,
                                        std::optional<InstanceId> selected_instance,
                                        const RenderGraphConfig& cfg) {
        return render_scene(scene, selected_instance, cfg);
    }
#endif

    RenderStats render_scene(const Scene& scene,
                             std::optional<InstanceId> selected_instance,
                             const RenderGraphConfig& cfg) {
        return render_scene_impl(scene, selected_instance, cfg, nullptr);
    }

    RenderStats render_scene_impl(const Scene& scene,
                                  std::optional<InstanceId> /*selected_instance*/,
                                  const RenderGraphConfig& cfg,
                                  void* target_sc_ptr) {
        auto t0 = std::chrono::steady_clock::now();

        RenderStats stats{};
        stats.shading_mode = scene.shading_mode;
        stats.full_uploads = pending_full_uploads;
        stats.partial_uploads = pending_partial_uploads;
        stats.dirty_chunks_uploaded = pending_dirty_chunks;
        stats.dirty_bytes_uploaded = pending_dirty_bytes;
        pending_full_uploads = 0;
        pending_partial_uploads = 0;
        pending_dirty_chunks = 0;
        pending_dirty_bytes = 0;

        float aspect = static_cast<float>(width) / static_cast<float>(std::max(height, 1u));
        Mat4 vp_vk = scene.camera.view_proj_vk(aspect);
        Frustum frustum = Frustum::from_view_proj(scene.camera.view_proj(aspect));

        // Key light driven by viewport lighting settings; zeroed if primary light is hidden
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
        frame.view_proj = vp_vk.to_cols_array_2d();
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
        std::memcpy(frame_ubo.mapped, &frame, sizeof(FrameUniforms));

        // Parallel frustum culling & batching by (MeshId, MaterialId)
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
                if (cfg.frustum_culling) {
                    Aabb world_box = mit->second.cpu_cache.bounds.transform(model);
                    if (!frustum.intersects_aabb(world_box)) {
                        ci.visible = false;
                        cull_out[i] = ci;
                        continue;
                    }
                }
                ci.visible = true;
                bool is_sel = (std::find(cfg.selected_instances.begin(), cfg.selected_instances.end(), inst_id) !=
                               cfg.selected_instances.end());
                ci.gi.model = model.to_cols_array_2d();
                ci.gi.meta = {
                    is_sel ? 1.0f : 0.0f,
                    cfg.show_falloff_heatmap ? 1.0f : 0.0f,
                    0.0f,
                    0.0f,
                };
                ci.key = {inst.mesh, inst.material};
                cull_out[i] = ci;
            }
        });

        std::map<BatchKey, std::vector<GpuInstance>> batches;
        for (const auto& ci : cull_out) {
            if (!ci.valid) continue;
            ++stats.total_instances;
            stats.triangles_total += ci.tri_cnt;
            if (!ci.visible) {
                ++stats.culled_instances;
                continue;
            }
            ++stats.visible_instances;
            stats.triangles += ci.tri_cnt;
            batches[ci.key].push_back(ci.gi);
        }

        struct DrawBatch {
            MeshId mesh_id;
            MaterialId mat_id;
            uint32_t first_instance;
            uint32_t instance_count;
        };
        std::vector<GpuInstance> flat_instances;
        std::vector<DrawBatch> draw_batches;
        draw_batches.reserve(batches.size());

        for (const auto& [key, list] : batches) {
            uint32_t first = static_cast<uint32_t>(flat_instances.size());
            flat_instances.insert(flat_instances.end(), list.begin(), list.end());
            draw_batches.push_back({key.first, key.second, first, static_cast<uint32_t>(list.size())});
        }

        vk_check(vkWaitForFences(device, 1, &render_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        vk_check(vkResetFences(device, 1, &render_fence), "vkResetFences");

        if (!flat_instances.empty()) {
            VkDeviceSize needed = flat_instances.size() * sizeof(GpuInstance);
            if (instance_buf.size < needed) {
                instance_buf.destroy(device);
                instance_buf = create_buffer(
                    needed * 2,
                    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    true);
            }
            std::memcpy(instance_buf.mapped, flat_instances.data(), needed);
        }

#ifdef _WIN32
        PaneSwapchain* target_sc = static_cast<PaneSwapchain*>(target_sc_ptr);
        uint32_t swap_img_idx = 0;
        if (target_sc && target_sc->swapchain) {
            if (target_sc->extent.width != width || target_sc->extent.height != height) {
                recreate_swapchain(*target_sc, width, height);
            }
            if (!target_sc->swapchain) {
                target_sc = nullptr;
            } else {
                VkResult acq = vkAcquireNextImageKHR(
                    device, target_sc->swapchain, UINT64_MAX, target_sc->img_avail_sem, VK_NULL_HANDLE, &swap_img_idx);
                if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
                    recreate_swapchain(*target_sc, width, height);
                    target_sc = nullptr;
                } else if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
                    target_sc = nullptr;
                }
            }
        } else {
            target_sc = nullptr;
        }
#else
        (void)target_sc_ptr;
#endif

        vk_check(vkResetCommandBuffer(cmd_buf, 0), "vkResetCommandBuffer");
        VkCommandBufferBeginInfo cbbi{};
        cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vk_check(vkBeginCommandBuffer(cmd_buf, &cbbi), "vkBeginCommandBuffer");

        // Flush any queued staging DMA uploads into DEVICE_LOCAL VRAM before rendering.
        record_pending_copies(cmd_buf);

        VkViewport viewport{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
        VkRect2D scissor{{0, 0}, {width, height}};

        // --- Pass 1: HDR 3D Scene ---
        VkClearValue clears[2]{};
        clears[0].color = {{cfg.bg_color[0], cfg.bg_color[1], cfg.bg_color[2], 1.0f}};
        clears[1].depthStencil = {1.0f, 0};

        VkRenderPassBeginInfo rp1{};
        rp1.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rp1.renderPass = hdr_render_pass;
        rp1.framebuffer = hdr_fb;
        rp1.renderArea = scissor;
        rp1.clearValueCount = 2;
        rp1.pClearValues = clears;
        vkCmdBeginRenderPass(cmd_buf, &rp1, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd_buf, 0, 1, &viewport);
        vkCmdSetScissor(cmd_buf, 0, 1, &scissor);
        vkCmdBindDescriptorSets(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, scene_pipe_layout,
                                0, 1, &frame_ds, 0, nullptr);

        bool draw_solid = (scene.shading_mode != ShadingMode::Wireframe);
        bool draw_wire = (scene.shading_mode == ShadingMode::ShadedWireframe ||
                          scene.shading_mode == ShadingMode::Wireframe ||
                          scene.shading_mode == ShadingMode::Solid);

        if (draw_solid && cfg.depth_prepass && !draw_batches.empty()) {
            vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, depth_prepass_pipe);
            for (const auto& b : draw_batches) {
                const auto& gm = gpu_meshes.at(b.mesh_id);
                if (gm.index_count == 0) continue;
                VkBuffer vbs[2] = {gm.vertex_buf.buffer, instance_buf.buffer};
                VkDeviceSize offs[2] = {0, 0};
                vkCmdBindVertexBuffers(cmd_buf, 0, 2, vbs, offs);
                vkCmdBindIndexBuffer(cmd_buf, gm.index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(cmd_buf, gm.index_count, b.instance_count, 0, 0, b.first_instance);
            }
        }

        if (draw_solid && !draw_batches.empty()) {
            vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, pbr_pipe);
            for (const auto& b : draw_batches) {
                const auto& gm = gpu_meshes.at(b.mesh_id);
                if (gm.index_count == 0) continue;
                PbrMaterial mat = scene.materials.contains(b.mat_id)
                                      ? scene.materials[b.mat_id]
                                      : PbrMaterial{};
                MaterialUniforms mu{};
                mu.base_color = mat.base_color;
                mu.params = {mat.metallic, mat.roughness, mat.clearcoat, 0.0f};
                mu.emissive = {mat.emissive[0], mat.emissive[1], mat.emissive[2], 0.0f};
                vkCmdPushConstants(cmd_buf, scene_pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                                   0, sizeof(MaterialUniforms), &mu);

                VkBuffer vbs[2] = {gm.vertex_buf.buffer, instance_buf.buffer};
                VkDeviceSize offs[2] = {0, 0};
                vkCmdBindVertexBuffers(cmd_buf, 0, 2, vbs, offs);
                vkCmdBindIndexBuffer(cmd_buf, gm.index_buf.buffer, 0, VK_INDEX_TYPE_UINT32);
                vkCmdDrawIndexed(cmd_buf, gm.index_count, b.instance_count, 0, 0, b.first_instance);
                ++stats.draw_calls;
            }
        }

        if (draw_wire && !draw_batches.empty()) {
            vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, wireframe_pipe);
            for (const auto& b : draw_batches) {
                const auto& gm = gpu_meshes.at(b.mesh_id);
                uint32_t wc = (scene.shading_mode == ShadingMode::Solid)
                                  ? gm.sharp_wire_vertex_count
                                  : gm.wire_vertex_count;
                if (wc == 0) continue;
                VkBuffer vbs[2] = {gm.wire_buf.buffer, instance_buf.buffer};
                VkDeviceSize offs[2] = {0, 0};
                vkCmdBindVertexBuffers(cmd_buf, 0, 2, vbs, offs);
                vkCmdDraw(cmd_buf, wc, b.instance_count, 0, b.first_instance);
                if (!draw_solid) ++stats.draw_calls;
            }
        }

        if (cfg.show_grid) {
            vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, grid_pipe);
            vkCmdDraw(cmd_buf, 6, 1, 0, 0);
        }

        if (overlay_tri_count > 0 && overlay_tri_buf.buffer != VK_NULL_HANDLE) {
            vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_tri_pipe);
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd_buf, 0, 1, &overlay_tri_buf.buffer, &off);
            vkCmdDraw(cmd_buf, overlay_tri_count, 1, 0, 0);
        }
        if (overlay_line_count > 0 && overlay_line_buf.buffer != VK_NULL_HANDLE) {
            vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_line_pipe);
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd_buf, 0, 1, &overlay_line_buf.buffer, &off);
            vkCmdDraw(cmd_buf, overlay_line_count, 1, 0, 0);
        }

        vkCmdEndRenderPass(cmd_buf);

        // --- Pass 2: HDR -> ACES Filmic Tonemap ---
        TonemapParams tp{
            cfg.hdr_tonemap ? 1.0f : 0.0f,
            cfg.display.edge_antialiasing ? 1.0f : 0.0f,
            1.0f / static_cast<float>(std::max(width, 1u)),
            1.0f / static_cast<float>(std::max(height, 1u)),
        };

#ifdef _WIN32
        if (target_sc) {
            VkViewport svp{0.0f, 0.0f, static_cast<float>(target_sc->extent.width),
                           static_cast<float>(target_sc->extent.height), 0.0f, 1.0f};
            VkRect2D ssc{{0, 0}, target_sc->extent};
            VkRenderPassBeginInfo rp2{};
            rp2.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rp2.renderPass = target_sc->render_pass;
            rp2.framebuffer = target_sc->framebuffers[swap_img_idx];
            rp2.renderArea = ssc;
            vkCmdBeginRenderPass(cmd_buf, &rp2, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdSetViewport(cmd_buf, 0, 1, &svp);
            vkCmdSetScissor(cmd_buf, 0, 1, &ssc);
            vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, target_sc->tonemap_pipe);
            vkCmdBindDescriptorSets(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemap_pipe_layout,
                                    0, 1, &tonemap_ds, 0, nullptr);
            vkCmdPushConstants(cmd_buf, tonemap_pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(TonemapParams), &tp);
            vkCmdDraw(cmd_buf, 3, 1, 0, 0);
            vkCmdEndRenderPass(cmd_buf);
            vk_check(vkEndCommandBuffer(cmd_buf), "vkEndCommandBuffer(swap)");

            auto t_prep = std::chrono::steady_clock::now();
            stats.cpu_prep_ms = std::chrono::duration<float, std::milli>(t_prep - t0).count();

            VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            VkSubmitInfo si{};
            si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            si.waitSemaphoreCount = 1;
            si.pWaitSemaphores = &target_sc->img_avail_sem;
            si.pWaitDstStageMask = &wait_stage;
            si.commandBufferCount = 1;
            si.pCommandBuffers = &cmd_buf;
            si.signalSemaphoreCount = 1;
            si.pSignalSemaphores = &target_sc->render_done_sem;
            vk_check(vkQueueSubmit(queue, 1, &si, render_fence), "vkQueueSubmit(swap)");

            VkPresentInfoKHR pi{};
            pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
            pi.waitSemaphoreCount = 1;
            pi.pWaitSemaphores = &target_sc->render_done_sem;
            pi.swapchainCount = 1;
            pi.pSwapchains = &target_sc->swapchain;
            pi.pImageIndices = &swap_img_idx;
            VkResult pr = vkQueuePresentKHR(queue, &pi);
            vk_check(vkWaitForFences(device, 1, &render_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences(swap)");
            if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) {
                recreate_swapchain(*target_sc, width, height);
            }
            auto t_end = std::chrono::steady_clock::now();
            stats.frame_time_ms = std::chrono::duration<float, std::milli>(t_end - t0).count();
            return stats;
        }
#endif

        VkRenderPassBeginInfo rp2{};
        rp2.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rp2.renderPass = tonemap_render_pass;
        rp2.framebuffer = tonemap_fb;
        rp2.renderArea = scissor;
        vkCmdBeginRenderPass(cmd_buf, &rp2, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd_buf, 0, 1, &viewport);
        vkCmdSetScissor(cmd_buf, 0, 1, &scissor);
        vkCmdBindPipeline(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemap_pipe);
        vkCmdBindDescriptorSets(cmd_buf, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemap_pipe_layout,
                                0, 1, &tonemap_ds, 0, nullptr);
        vkCmdPushConstants(cmd_buf, tonemap_pipe_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(TonemapParams), &tp);
        vkCmdDraw(cmd_buf, 3, 1, 0, 0);
        vkCmdEndRenderPass(cmd_buf);

        // Copy LDR image to persistently mapped readback buffer for Qt 6.10.3 QImage presentation.
        VkBufferImageCopy region{};
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageExtent = {width, height, 1};
        vkCmdCopyImageToBuffer(cmd_buf, ldr_color.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               readback_buf.buffer, 1, &region);

        vk_check(vkEndCommandBuffer(cmd_buf), "vkEndCommandBuffer");

        auto t_prep = std::chrono::steady_clock::now();
        stats.cpu_prep_ms = std::chrono::duration<float, std::milli>(t_prep - t0).count();

        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd_buf;
        vk_check(vkQueueSubmit(queue, 1, &si, render_fence), "vkQueueSubmit");
        vk_check(vkWaitForFences(device, 1, &render_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences(end)");

        auto t_end = std::chrono::steady_clock::now();
        stats.frame_time_ms = std::chrono::duration<float, std::milli>(t_end - t0).count();
        return stats;
    }
};

VulkanBackend::VulkanBackend(uint32_t width, uint32_t height, const std::filesystem::path& shader_dir)
    : impl_(std::make_unique<Impl>(width, height, shader_dir)) {}

VulkanBackend::~VulkanBackend() = default;

bool VulkanBackend::is_available() {
    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "MatCADProbe";
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    VkInstance inst = VK_NULL_HANDLE;
    if (vkCreateInstance(&ici, nullptr, &inst) != VK_SUCCESS) return false;
    uint32_t count = 0;
    vkEnumeratePhysicalDevices(inst, &count, nullptr);
    vkDestroyInstance(inst, nullptr);
    return count > 0;
}

BackendInfo VulkanBackend::info() const { return impl_->backend_info; }
uint32_t VulkanBackend::width() const { return impl_->width; }
uint32_t VulkanBackend::height() const { return impl_->height; }
void VulkanBackend::resize(uint32_t w, uint32_t h) { impl_->resize(w, h); }
void VulkanBackend::clear_scene_cache() { impl_->clear_scene_cache(); }
void VulkanBackend::set_selection_overlay(const std::vector<OverlayVertex>& tris,
                                          const std::vector<OverlayVertex>& lines) {
    impl_->set_selection_overlay(tris, lines);
}
void VulkanBackend::sync_scene(Scene& scene, const FalloffCallback& falloff_fn) {
    impl_->sync_scene(scene, falloff_fn);
}
RenderStats VulkanBackend::render_scene(const Scene& scene,
                                        std::optional<InstanceId> selected_instance,
                                        const RenderGraphConfig& cfg) {
    return impl_->render_scene(scene, selected_instance, cfg);
}
const uint8_t* VulkanBackend::readback_rgba() const {
    return static_cast<const uint8_t*>(impl_->readback_buf.mapped);
}
bool VulkanBackend::attach_native_surface(int pane_id, uint64_t native_handle, uint32_t w, uint32_t h) {
    return impl_->attach_native_surface(pane_id, native_handle, w, h);
}
void VulkanBackend::detach_native_surface(int pane_id) {
    impl_->detach_native_surface(pane_id);
}
bool VulkanBackend::has_native_surface(int pane_id) const {
    return impl_->has_native_surface(pane_id);
}
RenderStats VulkanBackend::render_scene_to_surface(int pane_id, const Scene& scene,
                                                   std::optional<InstanceId> selected_instance,
                                                   const RenderGraphConfig& cfg) {
    return impl_->render_scene_to_surface(pane_id, scene, selected_instance, cfg);
}

} // namespace matcad
