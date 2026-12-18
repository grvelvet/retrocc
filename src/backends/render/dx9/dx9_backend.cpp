#include "render_backends.hpp"
#include "render_utils.hpp"

#include <d3d9.h>
#include <windows.h>

#include <atomic>
#include <format>
#include <mutex>

#include <imgui.h>
#include <imgui_impl_dx9.h>
#include <imgui_impl_win32.h>
#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"
#include "retrocc/overlay_ui.hpp"

namespace retrocc::backends::dx9 {
namespace {

constexpr std::size_t kIdxReset = 16;
constexpr std::size_t kIdxEndScene = 42;

struct State {
    std::mutex mtx;
    safetyhook::InlineHook reset;
    safetyhook::InlineHook end_scene;
    render::Callbacks cb;
    IDirect3DDevice9* device{};
    HWND hwnd{};
    ImGuiContext* imgui_ctx{};
    bool imgui_ready = false;
    std::atomic<bool> disabled{false};
};

State& st() {
    static State& s = *new State;
    return s;
}

void set_dx9_sampler_nearest(const ImDrawList*, const ImDrawCmd*) {
    if (auto* dev = st().device) {
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
    }
}

void set_dx9_sampler_linear(const ImDrawList*, const ImDrawCmd*) {
    if (auto* dev = st().device) {
        dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
        dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);
    }
}

void init_imgui(IDirect3DDevice9* dev) {
    auto& s = st();
    s.device = dev;

    D3DDEVICE_CREATION_PARAMETERS cp{};
    if (FAILED(dev->GetCreationParameters(&cp)) || !cp.hFocusWindow) {
        log("dx9: GetCreationParameters failed");
        s.disabled = true;
        return;
    }
    s.hwnd = cp.hFocusWindow;

    RECT rc{};
    GetClientRect(s.hwnd, &rc);
    const unsigned int screen_h = (rc.bottom > rc.top) ? static_cast<unsigned int>(rc.bottom - rc.top) : 1080u;

    ImGuiIO* io_ptr{};
    s.imgui_ctx = render::create_overlay_imgui_context(&io_ptr);
    ImGuiIO& io = *io_ptr;

    if (!ImGui_ImplWin32_Init(s.hwnd)) {
        log("dx9: ImGui_ImplWin32_Init failed");
        ImGui::DestroyContext(s.imgui_ctx);
        s.imgui_ctx = nullptr;
        s.device = nullptr;
        s.disabled.store(true, std::memory_order_release);
        return;
    }
    if (!ImGui_ImplDX9_Init(dev)) {
        log("dx9: ImGui_ImplDX9_Init failed");
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(s.imgui_ctx);
        s.imgui_ctx = nullptr;
        s.device = nullptr;
        s.disabled.store(true, std::memory_order_release);
        return;
    }

    ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest = &set_dx9_sampler_nearest;
    ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear = &set_dx9_sampler_linear;
    if (s.cb.on_init_fonts) s.cb.on_init_fonts(io, screen_h);
    s.imgui_ready = true;
    log("dx9: ImGui ready, hwnd={} {}x{}", static_cast<void*>(s.hwnd), rc.right - rc.left, rc.bottom - rc.top);
}

bool is_rendering_to_backbuffer(IDirect3DDevice9* dev) {
    IDirect3DSurface9* rt = nullptr;
    IDirect3DSurface9* bb = nullptr;
    bool match = false;
    if (SUCCEEDED(dev->GetRenderTarget(0, &rt)) &&
        SUCCEEDED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        match = (rt != nullptr && rt == bb);
    }
    if (rt) rt->Release();
    if (bb) bb->Release();
    return match;
}

HRESULT WINAPI hk_EndScene(IDirect3DDevice9* dev) {
    auto& s = st();
    if (!s.disabled.load(std::memory_order_acquire) && dev != nullptr && is_rendering_to_backbuffer(dev) &&
        render::claim_or_is_active(render::Api::DX9)) {
        std::scoped_lock lock(s.mtx);
        if (s.disabled.load(std::memory_order_acquire)) return s.end_scene.stdcall<HRESULT>(dev);
        if (s.imgui_ready && dev != s.device) {
            log("dx9: device changed ({} -> {}), reinitializing ImGui", static_cast<void*>(s.device),
                static_cast<void*>(dev));
            if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
            ImGui_ImplDX9_Shutdown();
            ImGui_ImplWin32_Shutdown();
            if (s.imgui_ctx) {
                ImGui::DestroyContext(s.imgui_ctx);
                s.imgui_ctx = nullptr;
            }
            s.imgui_ready = false;
            s.device = nullptr;
        }
        if (!s.imgui_ready) init_imgui(dev);
        if (s.imgui_ready && dev == s.device) {
            render::run_imgui_frame(s.imgui_ctx, s.cb, [] { ImGui_ImplDX9_NewFrame(); });

            DWORD prev_srgb = 0;
            dev->GetRenderState(D3DRS_SRGBWRITEENABLE, &prev_srgb);
            dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            dev->SetRenderState(D3DRS_SRGBWRITEENABLE, prev_srgb);
        }
    }
    return s.end_scene.stdcall<HRESULT>(dev);
}

HRESULT WINAPI hk_Reset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    auto& s = st();
    return render::run_dx_reset(
        s, dev,
        [] { ImGui_ImplDX9_InvalidateDeviceObjects(); },
        [&] { return s.reset.stdcall<HRESULT>(dev, pp); },
        [] { ImGui_ImplDX9_CreateDeviceObjects(); });
}

} // namespace

std::expected<void, std::string> install(render::Callbacks cb) {
    render::ScopedDummyWindow dummy(L"RetroCCDummyDX9", 100);
    if (!dummy.hwnd) return std::unexpected("CreateWindowExW failed");

    IDirect3D9* d3d = Direct3DCreate9(D3D_SDK_VERSION);
    if (!d3d) return std::unexpected("Direct3DCreate9 failed");

    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.hDeviceWindow = dummy.hwnd;

    IDirect3DDevice9* dev{};
    const HRESULT hr = d3d->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, dummy.hwnd,
                                         D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev);
    void* reset_addr{};
    void* end_scene_addr{};
    if (SUCCEEDED(hr) && dev) {
        void** vtable = *reinterpret_cast<void***>(dev);
        reset_addr = vtable[kIdxReset];
        end_scene_addr = vtable[kIdxEndScene];
        dev->Release();
    }
    d3d->Release();

    if (FAILED(hr) || !reset_addr || !end_scene_addr) {
        return std::unexpected(std::format("IDirect3DDevice9 dummy create failed: {:#x}", static_cast<unsigned>(hr)));
    }

    auto& s = st();
    s.cb = std::move(cb);
    const bool ok = install_inline_hook(s.reset, reset_addr, reinterpret_cast<void*>(&hk_Reset)) &&
                    install_inline_hook(s.end_scene, end_scene_addr, reinterpret_cast<void*>(&hk_EndScene));
    if (!ok) {
        s.end_scene = {};
        s.reset = {};
        return std::unexpected("install_inline_hook on IDirect3DDevice9 vtable failed");
    }

    log("dx9: hooked EndScene={} Reset={}", end_scene_addr, reset_addr);
    return {};
}

void shutdown() {
    auto& s = st();
    s.disabled.store(true, std::memory_order_release);
    s.reset = {};
    s.end_scene = {};
    std::scoped_lock lock(s.mtx);
    if (s.imgui_ready) {
        if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
        ImGui_ImplDX9_Shutdown();
        ImGui_ImplWin32_Shutdown();
        if (s.imgui_ctx) {
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
        }
        s.imgui_ready = false;
    }
    s.device = nullptr;
    s.hwnd = nullptr;
    s.cb = {};
}

} // namespace retrocc::backends::dx9

#ifndef RETROCC_MULTI_RENDER
namespace retrocc::backends::render {
std::expected<void, std::string> install(Callbacks cb) {
    return dx9::install(std::move(cb));
}
void shutdown() {
    dx9::shutdown();
}
} // namespace retrocc::backends::render
#endif
