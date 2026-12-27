#ifndef IMGUI_IMPL_VULKAN_NO_PROTOTYPES
#define IMGUI_IMPL_VULKAN_NO_PROTOTYPES
#endif
#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#ifndef VK_USE_PLATFORM_WIN32_KHR
#define VK_USE_PLATFORM_WIN32_KHR
#endif

#include "render_backends.hpp"
#include "render_utils.hpp"

#include <windows.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <format>
#include <mutex>
#include <vector>

#include <imgui.h>
#include <imgui_impl_vulkan.h>
#include <imgui_impl_win32.h>
#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"
#include "retrocc/overlay_ui.hpp"

namespace retrocc::backends::vk {
namespace {

struct FrameData {
    VkImageView view{VK_NULL_HANDLE};
    VkFramebuffer fb{VK_NULL_HANDLE};
    VkCommandBuffer cmd{VK_NULL_HANDLE};
    VkFence fence{VK_NULL_HANDLE};
    VkSemaphore sem{VK_NULL_HANDLE};
};

struct State {
    std::mutex mtx;
    std::mutex hook_mtx;
    render::Callbacks cb;

    HMODULE vk_mod{};
    PFN_vkGetInstanceProcAddr get_instance_proc{};
    PFN_vkGetDeviceProcAddr get_device_proc{};

    safetyhook::InlineHook hook_load_lib_a;
    safetyhook::InlineHook hook_load_lib_w;
    safetyhook::InlineHook hook_load_lib_ex_w;
    safetyhook::InlineHook hook_create_instance;
    safetyhook::InlineHook hook_get_inst_proc;
    safetyhook::InlineHook hook_get_dev_proc;
    safetyhook::InlineHook hook_create_surface;
    safetyhook::InlineHook hook_create_device;
    safetyhook::InlineHook hook_get_queue;
    safetyhook::InlineHook hook_create_swapchain;
    safetyhook::InlineHook hook_queue_present;
    safetyhook::InlineHook hook_dev_create_swapchain;
    safetyhook::InlineHook hook_dev_queue_present;
    void* target_inst_create_swapchain{};
    void* target_inst_queue_present{};

    VkInstance instance{VK_NULL_HANDLE};
    VkPhysicalDevice phys_dev{VK_NULL_HANDLE};
    VkDevice device{VK_NULL_HANDLE};
    VkQueue queue{VK_NULL_HANDLE};
    uint32_t queue_family{0};
    HWND hwnd{};

    VkSwapchainKHR swapchain{VK_NULL_HANDLE};
    VkFormat format{VK_FORMAT_B8G8R8A8_UNORM};
    VkExtent2D extent{};
    uint32_t min_image_count{2};

    VkRenderPass render_pass{VK_NULL_HANDLE};
    VkCommandPool cmd_pool{VK_NULL_HANDLE};
    std::vector<FrameData> frames;
    std::vector<VkPipelineStageFlags> wait_stages;

    ImGuiContext* imgui_ctx{};
    bool imgui_ready{false};
    bool logged_first_frame{false};
    std::atomic<bool> disabled{false};

    // Device functions resolved via vkGetDeviceProcAddr
    PFN_vkDeviceWaitIdle pfn_DeviceWaitIdle{};
    PFN_vkGetSwapchainImagesKHR pfn_GetSwapchainImagesKHR{};
    PFN_vkCreateImageView pfn_CreateImageView{};
    PFN_vkDestroyImageView pfn_DestroyImageView{};
    PFN_vkCreateRenderPass pfn_CreateRenderPass{};
    PFN_vkDestroyRenderPass pfn_DestroyRenderPass{};
    PFN_vkCreateFramebuffer pfn_CreateFramebuffer{};
    PFN_vkDestroyFramebuffer pfn_DestroyFramebuffer{};
    PFN_vkCreateCommandPool pfn_CreateCommandPool{};
    PFN_vkDestroyCommandPool pfn_DestroyCommandPool{};
    PFN_vkAllocateCommandBuffers pfn_AllocateCommandBuffers{};
    PFN_vkBeginCommandBuffer pfn_BeginCommandBuffer{};
    PFN_vkEndCommandBuffer pfn_EndCommandBuffer{};
    PFN_vkResetCommandBuffer pfn_ResetCommandBuffer{};
    PFN_vkCmdBeginRenderPass pfn_CmdBeginRenderPass{};
    PFN_vkCmdEndRenderPass pfn_CmdEndRenderPass{};
    PFN_vkCreateFence pfn_CreateFence{};
    PFN_vkDestroyFence pfn_DestroyFence{};
    PFN_vkWaitForFences pfn_WaitForFences{};
    PFN_vkResetFences pfn_ResetFences{};
    PFN_vkCreateSemaphore pfn_CreateSemaphore{};
    PFN_vkDestroySemaphore pfn_DestroySemaphore{};
    PFN_vkQueueSubmit pfn_QueueSubmit{};
};

State& st() {
    static State& s = *new State;
    return s;
}

PFN_vkVoidFunction load_vk_func(const char* name, void*) {
    auto& s = st();
    if (s.device) {
        if (s.hook_get_dev_proc) {
            if (auto p = s.hook_get_dev_proc.stdcall<PFN_vkVoidFunction>(s.device, name)) return p;
        } else if (s.get_device_proc) {
            if (auto p = s.get_device_proc(s.device, name)) return p;
        }
    }
    if (s.instance) {
        if (s.hook_get_inst_proc) {
            if (auto p = s.hook_get_inst_proc.stdcall<PFN_vkVoidFunction>(s.instance, name)) return p;
        } else if (s.get_instance_proc) {
            if (auto p = s.get_instance_proc(s.instance, name)) return p;
        }
    }
    return s.vk_mod ? reinterpret_cast<PFN_vkVoidFunction>(GetProcAddress(s.vk_mod, name)) : nullptr;
}

bool resolve_device_funcs() {
    auto& s = st();
    auto g = [&](auto& fn, const char* name) {
        PFN_vkVoidFunction p = s.hook_get_dev_proc
            ? s.hook_get_dev_proc.stdcall<PFN_vkVoidFunction>(s.device, name)
            : (s.get_device_proc ? s.get_device_proc(s.device, name) : nullptr);
        fn = reinterpret_cast<std::decay_t<decltype(fn)>>(p);
    };
    g(s.pfn_DeviceWaitIdle, "vkDeviceWaitIdle");
    g(s.pfn_GetSwapchainImagesKHR, "vkGetSwapchainImagesKHR");
    g(s.pfn_CreateImageView, "vkCreateImageView");
    g(s.pfn_DestroyImageView, "vkDestroyImageView");
    g(s.pfn_CreateRenderPass, "vkCreateRenderPass");
    g(s.pfn_DestroyRenderPass, "vkDestroyRenderPass");
    g(s.pfn_CreateFramebuffer, "vkCreateFramebuffer");
    g(s.pfn_DestroyFramebuffer, "vkDestroyFramebuffer");
    g(s.pfn_CreateCommandPool, "vkCreateCommandPool");
    g(s.pfn_DestroyCommandPool, "vkDestroyCommandPool");
    g(s.pfn_AllocateCommandBuffers, "vkAllocateCommandBuffers");
    g(s.pfn_BeginCommandBuffer, "vkBeginCommandBuffer");
    g(s.pfn_EndCommandBuffer, "vkEndCommandBuffer");
    g(s.pfn_ResetCommandBuffer, "vkResetCommandBuffer");
    g(s.pfn_CmdBeginRenderPass, "vkCmdBeginRenderPass");
    g(s.pfn_CmdEndRenderPass, "vkCmdEndRenderPass");
    g(s.pfn_CreateFence, "vkCreateFence");
    g(s.pfn_DestroyFence, "vkDestroyFence");
    g(s.pfn_WaitForFences, "vkWaitForFences");
    g(s.pfn_ResetFences, "vkResetFences");
    g(s.pfn_CreateSemaphore, "vkCreateSemaphore");
    g(s.pfn_DestroySemaphore, "vkDestroySemaphore");
    g(s.pfn_QueueSubmit, "vkQueueSubmit");
    return s.pfn_DeviceWaitIdle && s.pfn_GetSwapchainImagesKHR && s.pfn_CreateImageView &&
           s.pfn_DestroyImageView && s.pfn_CreateRenderPass && s.pfn_DestroyRenderPass &&
           s.pfn_CreateFramebuffer && s.pfn_DestroyFramebuffer && s.pfn_CreateCommandPool &&
           s.pfn_DestroyCommandPool && s.pfn_AllocateCommandBuffers && s.pfn_BeginCommandBuffer &&
           s.pfn_EndCommandBuffer && s.pfn_ResetCommandBuffer && s.pfn_CmdBeginRenderPass &&
           s.pfn_CmdEndRenderPass && s.pfn_CreateFence && s.pfn_DestroyFence &&
           s.pfn_WaitForFences && s.pfn_ResetFences && s.pfn_CreateSemaphore &&
           s.pfn_DestroySemaphore && s.pfn_QueueSubmit;
}

void destroy_swapchain_resources() {
    auto& s = st();
    if (!s.device || !s.pfn_DeviceWaitIdle) return;
    s.pfn_DeviceWaitIdle(s.device);
    for (auto& f : s.frames) {
        if (f.fb && s.pfn_DestroyFramebuffer) s.pfn_DestroyFramebuffer(s.device, f.fb, nullptr);
        if (f.view && s.pfn_DestroyImageView) s.pfn_DestroyImageView(s.device, f.view, nullptr);
        if (f.fence && s.pfn_DestroyFence) s.pfn_DestroyFence(s.device, f.fence, nullptr);
        if (f.sem && s.pfn_DestroySemaphore) s.pfn_DestroySemaphore(s.device, f.sem, nullptr);
    }
    s.frames.clear();
    if (s.cmd_pool && s.pfn_DestroyCommandPool) {
        s.pfn_DestroyCommandPool(s.device, s.cmd_pool, nullptr);
        s.cmd_pool = VK_NULL_HANDLE;
    }
    if (s.render_pass && s.pfn_DestroyRenderPass) {
        s.pfn_DestroyRenderPass(s.device, s.render_pass, nullptr);
        s.render_pass = VK_NULL_HANDLE;
    }
}

void setup_swapchain_resources(VkSwapchainKHR sc, const VkSwapchainCreateInfoKHR* info) {
    auto& s = st();
    if (!s.device || !s.queue) return;
    if (!s.pfn_QueueSubmit && !resolve_device_funcs()) {
        log("vk: failed to resolve required Vulkan device functions");
        s.disabled.store(true, std::memory_order_release);
        return;
    }

    destroy_swapchain_resources();
    if (info->imageExtent.width == 0 || info->imageExtent.height == 0) {
        s.swapchain = sc;
        s.extent = info->imageExtent;
        return;
    }
    s.swapchain = sc;
    s.format = info->imageFormat;
    s.extent = info->imageExtent;
    s.min_image_count = std::max(2u, info->minImageCount);

    uint32_t img_count = 0;
    s.pfn_GetSwapchainImagesKHR(s.device, sc, &img_count, nullptr);
    if (img_count == 0) return;
    std::vector<VkImage> images(img_count);
    s.pfn_GetSwapchainImagesKHR(s.device, sc, &img_count, images.data());

    VkAttachmentDescription att{};
    att.format = s.format;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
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
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo rpci{};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 1;
    rpci.pAttachments = &att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &dep;
    if (s.pfn_CreateRenderPass(s.device, &rpci, nullptr, &s.render_pass) != VK_SUCCESS) {
        log("vk: CreateRenderPass failed");
        s.disabled.store(true, std::memory_order_release);
        return;
    }

    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = s.queue_family;
    if (s.pfn_CreateCommandPool(s.device, &cpci, nullptr, &s.cmd_pool) != VK_SUCCESS) {
        log("vk: CreateCommandPool failed");
        destroy_swapchain_resources();
        s.disabled.store(true, std::memory_order_release);
        return;
    }

    s.frames.resize(img_count);
    std::vector<VkCommandBuffer> cmds(img_count);
    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = s.cmd_pool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = img_count;
    if (s.pfn_AllocateCommandBuffers(s.device, &cbai, cmds.data()) != VK_SUCCESS) {
        log("vk: AllocateCommandBuffers failed");
        destroy_swapchain_resources();
        s.disabled.store(true, std::memory_order_release);
        return;
    }

    for (uint32_t i = 0; i < img_count; ++i) {
        auto& f = s.frames[i];
        f.cmd = cmds[i];

        VkImageViewCreateInfo ivci{};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = images[i];
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = s.format;
        ivci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        if (s.pfn_CreateImageView(s.device, &ivci, nullptr, &f.view) != VK_SUCCESS) {
            log("vk: CreateImageView failed");
            destroy_swapchain_resources();
            s.disabled.store(true, std::memory_order_release);
            return;
        }

        VkFramebufferCreateInfo fbci{};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = s.render_pass;
        fbci.attachmentCount = 1;
        fbci.pAttachments = &f.view;
        fbci.width = s.extent.width;
        fbci.height = s.extent.height;
        fbci.layers = 1;
        if (s.pfn_CreateFramebuffer(s.device, &fbci, nullptr, &f.fb) != VK_SUCCESS) {
            log("vk: CreateFramebuffer failed");
            destroy_swapchain_resources();
            s.disabled.store(true, std::memory_order_release);
            return;
        }

        VkFenceCreateInfo fci{};
        fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        if (s.pfn_CreateFence(s.device, &fci, nullptr, &f.fence) != VK_SUCCESS) {
            log("vk: CreateFence failed");
            destroy_swapchain_resources();
            s.disabled.store(true, std::memory_order_release);
            return;
        }

        VkSemaphoreCreateInfo sci{};
        sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        if (s.pfn_CreateSemaphore(s.device, &sci, nullptr, &f.sem) != VK_SUCCESS) {
            log("vk: CreateSemaphore failed");
            destroy_swapchain_resources();
            s.disabled.store(true, std::memory_order_release);
            return;
        }
    }

    if (!s.imgui_ready) {
        if (!s.hwnd) s.hwnd = GetActiveWindow();
        if (!s.hwnd) {
            log("vk: hwnd unknown, cannot init ImGui");
            destroy_swapchain_resources();
            s.disabled.store(true, std::memory_order_release);
            return;
        }
        ImGuiIO* io_ptr{};
        s.imgui_ctx = render::create_overlay_imgui_context(&io_ptr);
        ImGuiIO& io = *io_ptr;

        if (!ImGui_ImplWin32_Init(s.hwnd)) {
            log("vk: ImGui_ImplWin32_Init failed");
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
            destroy_swapchain_resources();
            s.disabled.store(true, std::memory_order_release);
            return;
        }
        ImGui_ImplVulkan_LoadFunctions(VK_API_VERSION_1_0, &load_vk_func, nullptr);

        ImGui_ImplVulkan_InitInfo init{};
        init.ApiVersion = VK_API_VERSION_1_0;
        init.Instance = s.instance;
        init.PhysicalDevice = s.phys_dev;
        init.Device = s.device;
        init.QueueFamily = s.queue_family;
        init.Queue = s.queue;
        init.DescriptorPoolSize = 16;
        init.MinImageCount = s.min_image_count;
        init.ImageCount = img_count;
        init.PipelineInfoMain.RenderPass = s.render_pass;
        init.PipelineInfoMain.Subpass = 0;
        init.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;

        if (!ImGui_ImplVulkan_Init(&init)) {
            log("vk: ImGui_ImplVulkan_Init failed");
            ImGui_ImplWin32_Shutdown();
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
            destroy_swapchain_resources();
            s.disabled.store(true, std::memory_order_release);
            return;
        }
        if (s.cb.on_init_fonts) s.cb.on_init_fonts(io, s.extent.height ? s.extent.height : 1080u);
        s.imgui_ready = true;
        render::force_claim(render::Api::Vulkan);
        log("vk: ImGui ready, {}x{} images={}", s.extent.width, s.extent.height, img_count);
    } else {
        if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
        ImGui_ImplVulkan_SetMinImageCount(s.min_image_count);
        ImGui_ImplVulkan_PipelineInfo pinfo{};
        pinfo.RenderPass = s.render_pass;
        pinfo.Subpass = 0;
        pinfo.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
        ImGui_ImplVulkan_CreateMainPipeline(&pinfo);
        render::force_claim(render::Api::Vulkan);
        log("vk: rebuilt swapchain pipeline {}x{} images={}", s.extent.width, s.extent.height, img_count);
    }
}

template <bool IsDeviceProc>
VKAPI_ATTR VkResult VKAPI_CALL hk_QueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* info) {
    auto& s = st();
    auto& present_hook = IsDeviceProc ? s.hook_dev_queue_present : s.hook_queue_present;
    bool use_patched = false;
    VkPresentInfoKHR patched{};
    VkSemaphore wait_sem = VK_NULL_HANDLE;

    if (!s.disabled.load(std::memory_order_acquire) && info && info->swapchainCount > 0 &&
        render::claim_or_is_active(render::Api::Vulkan)) {
        std::scoped_lock lock(s.mtx);
        const uint32_t idx = info->pImageIndices ? info->pImageIndices[0] : 0;
        if (!s.disabled.load(std::memory_order_acquire) && s.imgui_ready && idx < s.frames.size() &&
            s.pfn_QueueSubmit && info->pSwapchains[0] == s.swapchain) {
            auto& f = s.frames[idx];
            s.pfn_WaitForFences(s.device, 1, &f.fence, VK_TRUE, UINT64_MAX);
            s.pfn_ResetFences(s.device, 1, &f.fence);
            s.pfn_ResetCommandBuffer(f.cmd, 0);

            VkCommandBufferBeginInfo cbbi{};
            cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            s.pfn_BeginCommandBuffer(f.cmd, &cbbi);

            VkRenderPassBeginInfo rpbi{};
            rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rpbi.renderPass = s.render_pass;
            rpbi.framebuffer = f.fb;
            rpbi.renderArea = {{0, 0}, s.extent};
            s.pfn_CmdBeginRenderPass(f.cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

            render::run_imgui_frame(s.imgui_ctx, s.cb, [] { ImGui_ImplVulkan_NewFrame(); });
            ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), f.cmd);

            s.pfn_CmdEndRenderPass(f.cmd);
            s.pfn_EndCommandBuffer(f.cmd);

            s.wait_stages.assign(info->waitSemaphoreCount, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);
            VkSubmitInfo si{};
            si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            si.waitSemaphoreCount = info->waitSemaphoreCount;
            si.pWaitSemaphores = info->pWaitSemaphores;
            si.pWaitDstStageMask = s.wait_stages.empty() ? nullptr : s.wait_stages.data();
            si.commandBufferCount = 1;
            si.pCommandBuffers = &f.cmd;
            si.signalSemaphoreCount = 1;
            si.pSignalSemaphores = &f.sem;
            s.pfn_QueueSubmit(s.queue ? s.queue : queue, 1, &si, f.fence);
            if (!s.logged_first_frame) {
                s.logged_first_frame = true;
                log("vk: first overlay frame submitted");
            }

            wait_sem = f.sem;
            patched = *info;
            patched.waitSemaphoreCount = 1;
            patched.pWaitSemaphores = &wait_sem;
            use_patched = true;
        }
    }
    return present_hook.stdcall<VkResult>(queue, use_patched ? &patched : info);
}

template <bool IsDeviceProc>
VKAPI_ATTR VkResult VKAPI_CALL hk_CreateSwapchainKHR(VkDevice dev, const VkSwapchainCreateInfoKHR* info,
                                                     const VkAllocationCallbacks* alloc, VkSwapchainKHR* out) {
    auto& s = st();
    auto& sc_hook = IsDeviceProc ? s.hook_dev_create_swapchain : s.hook_create_swapchain;
    const VkResult res = sc_hook.stdcall<VkResult>(dev, info, alloc, out);
    if (res == VK_SUCCESS && out && *out && info) {
        std::scoped_lock lock(s.mtx);
        if (!s.device) s.device = dev;
        if (dev == s.device) {
            setup_swapchain_resources(*out, info);
        }
    }
    return res;
}

VKAPI_ATTR void VKAPI_CALL hk_GetDeviceQueue(VkDevice dev, uint32_t family, uint32_t idx, VkQueue* out) {
    auto& s = st();
    s.hook_get_queue.stdcall<void>(dev, family, idx, out);
    if (out && *out) {
        std::scoped_lock lock(s.mtx);
        if (dev == s.device && family == s.queue_family && !s.queue) {
            s.queue = *out;
        }
    }
}

VKAPI_ATTR VkResult VKAPI_CALL hk_CreateWin32SurfaceKHR(VkInstance inst, const VkWin32SurfaceCreateInfoKHR* info,
                                                        const VkAllocationCallbacks* alloc, VkSurfaceKHR* out) {
    auto& s = st();
    if (info && info->hwnd) {
        std::scoped_lock lock(s.mtx);
        s.hwnd = info->hwnd;
    }
    return s.hook_create_surface.stdcall<VkResult>(inst, info, alloc, out);
}

uint32_t pick_graphics_queue_family(State& s, VkPhysicalDevice pd, const VkDeviceCreateInfo* info) {
    uint32_t chosen = info->pQueueCreateInfos[0].queueFamilyIndex;
    if (!s.instance || !s.get_instance_proc) return chosen;
    auto get_props = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(
        s.get_instance_proc(s.instance, "vkGetPhysicalDeviceQueueFamilyProperties"));
    if (!get_props) return chosen;

    uint32_t prop_count = 0;
    get_props(pd, &prop_count, nullptr);
    if (prop_count == 0) return chosen;
    std::vector<VkQueueFamilyProperties> props(prop_count);
    get_props(pd, &prop_count, props.data());
    for (uint32_t i = 0; i < info->queueCreateInfoCount; ++i) {
        const uint32_t fam = info->pQueueCreateInfos[i].queueFamilyIndex;
        if (fam < prop_count && (props[fam].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
            return fam;
        }
    }
    return chosen;
}

VKAPI_ATTR VkResult VKAPI_CALL hk_CreateDevice(VkPhysicalDevice pd, const VkDeviceCreateInfo* info,
                                               const VkAllocationCallbacks* alloc, VkDevice* out) {
    auto& s = st();
    const VkResult res = s.hook_create_device.stdcall<VkResult>(pd, info, alloc, out);
    if (res == VK_SUCCESS && out && *out) {
        std::scoped_lock lock(s.mtx);
        if (s.device != VK_NULL_HANDLE && s.device != *out) {
            // Game recreated VkDevice; abandon old handles without calling Vulkan destroy on a dead device.
            if (s.imgui_ready) {
                if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
                ImGui_ImplWin32_Shutdown();
                if (s.imgui_ctx) {
                    ImGui::DestroyContext(s.imgui_ctx);
                    s.imgui_ctx = nullptr;
                }
                s.imgui_ready = false;
            }
            s.frames.clear();
            s.cmd_pool = VK_NULL_HANDLE;
            s.render_pass = VK_NULL_HANDLE;
            s.swapchain = VK_NULL_HANDLE;
            s.pfn_GetSwapchainImagesKHR = nullptr;
            s.pfn_QueueSubmit = nullptr;
        }
        s.phys_dev = pd;
        s.device = *out;
        s.queue = VK_NULL_HANDLE;
        s.disabled.store(false, std::memory_order_release);
        if (info && info->queueCreateInfoCount > 0) {
            s.queue_family = pick_graphics_queue_family(s, pd, info);
        }
    }
    return res;
}

VKAPI_ATTR VkResult VKAPI_CALL hk_CreateInstance(const VkInstanceCreateInfo* info,
                                                 const VkAllocationCallbacks* alloc, VkInstance* out) {
    auto& s = st();
    const VkResult res = s.hook_create_instance.stdcall<VkResult>(info, alloc, out);
    if (res == VK_SUCCESS && out && *out) {
        std::scoped_lock lock(s.mtx);
        s.instance = *out;
    }
    return res;
}

template <typename Hook>
void hook_once(Hook& h, PFN_vkVoidFunction fn, void* detour) {
    if (!h && fn) install_inline_hook(h, reinterpret_cast<void*>(fn), detour);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL hk_GetInstanceProcAddr(VkInstance inst, const char* name) {
    auto& s = st();
    PFN_vkVoidFunction fn = s.hook_get_inst_proc.stdcall<PFN_vkVoidFunction>(inst, name);
    if (!fn || !name) return fn;
    if (std::strcmp(name, "vkCreateWin32SurfaceKHR") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        hook_once(s.hook_create_surface, fn, reinterpret_cast<void*>(&hk_CreateWin32SurfaceKHR));
    } else if (std::strcmp(name, "vkCreateDevice") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        hook_once(s.hook_create_device, fn, reinterpret_cast<void*>(&hk_CreateDevice));
    } else if (std::strcmp(name, "vkGetDeviceQueue") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        hook_once(s.hook_get_queue, fn, reinterpret_cast<void*>(&hk_GetDeviceQueue));
    } else if (std::strcmp(name, "vkCreateSwapchainKHR") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        if (!s.hook_create_swapchain) {
            hook_once(s.hook_create_swapchain, fn, reinterpret_cast<void*>(&hk_CreateSwapchainKHR<false>));
            if (s.hook_create_swapchain) s.target_inst_create_swapchain = reinterpret_cast<void*>(fn);
        }
    } else if (std::strcmp(name, "vkQueuePresentKHR") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        if (!s.hook_queue_present) {
            hook_once(s.hook_queue_present, fn, reinterpret_cast<void*>(&hk_QueuePresentKHR<false>));
            if (s.hook_queue_present) s.target_inst_queue_present = reinterpret_cast<void*>(fn);
        }
    }
    return fn;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL hk_GetDeviceProcAddr(VkDevice dev, const char* name) {
    auto& s = st();
    PFN_vkVoidFunction fn = s.hook_get_dev_proc.stdcall<PFN_vkVoidFunction>(dev, name);
    if (!fn || !name) return fn;
    if (std::strcmp(name, "vkGetDeviceQueue") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        hook_once(s.hook_get_queue, fn, reinterpret_cast<void*>(&hk_GetDeviceQueue));
    } else if (std::strcmp(name, "vkCreateSwapchainKHR") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        if (reinterpret_cast<void*>(fn) != s.target_inst_create_swapchain) {
            hook_once(s.hook_dev_create_swapchain, fn, reinterpret_cast<void*>(&hk_CreateSwapchainKHR<true>));
        }
    } else if (std::strcmp(name, "vkQueuePresentKHR") == 0) {
        std::scoped_lock lock(s.hook_mtx);
        if (reinterpret_cast<void*>(fn) != s.target_inst_queue_present) {
            hook_once(s.hook_dev_queue_present, fn, reinterpret_cast<void*>(&hk_QueuePresentKHR<true>));
        }
    }
    return fn;
}

bool attach_vulkan_module(HMODULE mod) {
    auto& s = st();
    std::scoped_lock lock(s.hook_mtx);
    if (!mod || s.vk_mod) return s.vk_mod != nullptr;
    auto get_inst = reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(mod, "vkGetInstanceProcAddr"));
    auto get_dev = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(mod, "vkGetDeviceProcAddr"));
    if (!get_inst) return false;

    s.vk_mod = mod;
    s.get_instance_proc = get_inst;
    s.get_device_proc = get_dev;
    install_inline_hook(s.hook_get_inst_proc, reinterpret_cast<void*>(s.get_instance_proc),
                        reinterpret_cast<void*>(&hk_GetInstanceProcAddr));
    if (s.get_device_proc) {
        install_inline_hook(s.hook_get_dev_proc, reinterpret_cast<void*>(s.get_device_proc),
                            reinterpret_cast<void*>(&hk_GetDeviceProcAddr));
    }
    if (void* ci = reinterpret_cast<void*>(GetProcAddress(mod, "vkCreateInstance"))) {
        install_inline_hook(s.hook_create_instance, ci, reinterpret_cast<void*>(&hk_CreateInstance));
    }
    log("vk: hooked vulkan-1.dll exports");
    return true;
}

bool is_vulkan_dll_path_a(LPCSTR name) {
    if (!name) return false;
    const char* slash = std::strrchr(name, '\\');
    const char* fslash = std::strrchr(name, '/');
    const char* base = name;
    if (slash && fslash) base = (slash > fslash ? slash : fslash) + 1;
    else if (slash) base = slash + 1;
    else if (fslash) base = fslash + 1;
    return _stricmp(base, "vulkan-1.dll") == 0;
}

HMODULE WINAPI hk_LoadLibraryA(LPCSTR name) {
    HMODULE mod = st().hook_load_lib_a.stdcall<HMODULE>(name);
    if (mod && is_vulkan_dll_path_a(name)) attach_vulkan_module(mod);
    return mod;
}

bool is_vulkan_dll_path(LPCWSTR name) {
    if (!name) return false;
    const wchar_t* slash = std::wcsrchr(name, L'\\');
    const wchar_t* fslash = std::wcsrchr(name, L'/');
    const wchar_t* base = name;
    if (slash && fslash) base = (slash > fslash ? slash : fslash) + 1;
    else if (slash) base = slash + 1;
    else if (fslash) base = fslash + 1;
    return _wcsicmp(base, L"vulkan-1.dll") == 0;
}

HMODULE WINAPI hk_LoadLibraryW(LPCWSTR name) {
    HMODULE mod = st().hook_load_lib_w.stdcall<HMODULE>(name);
    if (mod && is_vulkan_dll_path(name)) attach_vulkan_module(mod);
    return mod;
}

HMODULE WINAPI hk_LoadLibraryExW(LPCWSTR name, HANDLE file, DWORD flags) {
    HMODULE mod = st().hook_load_lib_ex_w.stdcall<HMODULE>(name, file, flags);
    if (mod && is_vulkan_dll_path(name)) attach_vulkan_module(mod);
    return mod;
}

} // namespace

std::expected<void, std::string> install(render::Callbacks cb) {
    auto& s = st();
    s.cb = std::move(cb);

    if (HMODULE mod = GetModuleHandleA("vulkan-1.dll")) {
        if (!attach_vulkan_module(mod)) return std::unexpected("failed to hook vulkan-1.dll");
        return {};
    }

    HMODULE k32 = GetModuleHandleA("kernel32.dll");
    if (k32) {
        if (void* p = reinterpret_cast<void*>(GetProcAddress(k32, "LoadLibraryA")))
            install_inline_hook(s.hook_load_lib_a, p, reinterpret_cast<void*>(&hk_LoadLibraryA));
        if (void* p = reinterpret_cast<void*>(GetProcAddress(k32, "LoadLibraryW")))
            install_inline_hook(s.hook_load_lib_w, p, reinterpret_cast<void*>(&hk_LoadLibraryW));
        if (void* p = reinterpret_cast<void*>(GetProcAddress(k32, "LoadLibraryExW")))
            install_inline_hook(s.hook_load_lib_ex_w, p, reinterpret_cast<void*>(&hk_LoadLibraryExW));
    }
    log("vk: waiting for vulkan-1.dll load");
    return {};
}

void shutdown() {
    auto& s = st();
    s.disabled.store(true, std::memory_order_release);
    {
        std::scoped_lock hlock(s.hook_mtx);
        s.hook_dev_queue_present = {};
        s.hook_dev_create_swapchain = {};
        s.hook_queue_present = {};
        s.hook_create_swapchain = {};
        s.hook_get_queue = {};
        s.hook_create_device = {};
        s.hook_create_surface = {};
        s.hook_get_dev_proc = {};
        s.hook_get_inst_proc = {};
        s.hook_create_instance = {};
        s.hook_load_lib_ex_w = {};
        s.hook_load_lib_w = {};
        s.hook_load_lib_a = {};
    }
    std::scoped_lock lock(s.mtx);
    if (s.imgui_ready) {
        if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplWin32_Shutdown();
        if (s.imgui_ctx) {
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
        }
        s.imgui_ready = false;
    }
    destroy_swapchain_resources();
    s.swapchain = VK_NULL_HANDLE;
    s.queue = VK_NULL_HANDLE;
    s.device = VK_NULL_HANDLE;
    s.phys_dev = VK_NULL_HANDLE;
    s.instance = VK_NULL_HANDLE;
    s.hwnd = nullptr;
    s.cb = {};
}

} // namespace retrocc::backends::vk

#ifndef RETROCC_MULTI_RENDER
namespace retrocc::backends::render {
std::expected<void, std::string> install(Callbacks cb) {
    return vk::install(std::move(cb));
}
void shutdown() {
    vk::shutdown();
}
} // namespace retrocc::backends::render
#endif
