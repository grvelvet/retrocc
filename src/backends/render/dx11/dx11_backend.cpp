#include "render_backends.hpp"
#include "render_utils.hpp"

#include <d3d11.h>
#include <dxgi.h>
#include <windows.h>
#include <wrl/client.h>

#include <atomic>
#include <format>
#include <mutex>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"
#include "retrocc/overlay_ui.hpp"

namespace retrocc::backends::dx11 {
namespace {

using Microsoft::WRL::ComPtr;

constexpr std::size_t kIdxPresent = 8;
constexpr std::size_t kIdxResizeBuffers = 13;

struct State {
    std::mutex mtx;
    safetyhook::InlineHook present;
    safetyhook::InlineHook resize_buffers;
    render::Callbacks cb;

    IDXGISwapChain* swapchain{};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11RenderTargetView> rtv;

    ImGuiContext* imgui_ctx{};
    bool imgui_ready = false;
    std::atomic<bool> disabled{false};
};

// Intentionally leaked to avoid unhooking from static destructors under Loader Lock.
State& st() {
    static State& s = *new State;
    return s;
}

void create_rtv(IDXGISwapChain* sc) {
    auto& s = st();
    ComPtr<ID3D11Texture2D> backbuffer;
    if (FAILED(sc->GetBuffer(0, IID_PPV_ARGS(&backbuffer)))) {
        log("dx11: GetBuffer(0) failed");
        return;
    }
    D3D11_TEXTURE2D_DESC td{};
    backbuffer->GetDesc(&td);

    D3D11_RENDER_TARGET_VIEW_DESC rtv_desc{};
    const D3D11_RENDER_TARGET_VIEW_DESC* desc_ptr = nullptr;
    if (td.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || td.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) {
        rtv_desc.Format = (td.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) ? DXGI_FORMAT_R8G8B8A8_UNORM
                                                                         : DXGI_FORMAT_B8G8R8A8_UNORM;
        rtv_desc.ViewDimension = (td.SampleDesc.Count > 1) ? D3D11_RTV_DIMENSION_TEXTURE2DMS
                                                           : D3D11_RTV_DIMENSION_TEXTURE2D;
        desc_ptr = &rtv_desc;
    }

    if (FAILED(s.device->CreateRenderTargetView(backbuffer.Get(), desc_ptr, &s.rtv))) {
        if (desc_ptr && SUCCEEDED(s.device->CreateRenderTargetView(backbuffer.Get(), nullptr, &s.rtv))) return;
        log("dx11: CreateRenderTargetView failed");
    }
}

void init_imgui(IDXGISwapChain* sc) {
    auto& s = st();
    if (FAILED(sc->GetDevice(IID_PPV_ARGS(&s.device)))) {
        log("dx11: GetDevice failed -> overlay disabled");
        s.disabled = true;
        return;
    }
    s.device->GetImmediateContext(&s.context);

    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(sc->GetDesc(&desc)) || desc.OutputWindow == nullptr) {
        log("dx11: GetDesc / OutputWindow failed -> overlay disabled");
        s.disabled = true;
        return;
    }

    create_rtv(sc);

    ImGuiIO* io_ptr{};
    s.imgui_ctx = render::create_overlay_imgui_context(&io_ptr);
    ImGuiIO& io = *io_ptr;

    if (s.cb.on_init_fonts) s.cb.on_init_fonts(io, desc.BufferDesc.Height);
    ImGui::StyleColorsDark();

    const bool win32_ok = ImGui_ImplWin32_Init(desc.OutputWindow);
    const bool dx11_ok = win32_ok && ImGui_ImplDX11_Init(s.device.Get(), s.context.Get());
    if (!dx11_ok) {
        log("dx11: ImGui init failed -> overlay disabled");
        if (win32_ok) ImGui_ImplWin32_Shutdown();
        if (s.imgui_ctx) {
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
        }
        s.rtv.Reset();
        s.disabled = true;
        return;
    }

    s.swapchain = sc;
    s.imgui_ready = true;
    log("dx11: ImGui ready, hwnd={} {}x{}", static_cast<void*>(desc.OutputWindow), desc.BufferDesc.Width,
        desc.BufferDesc.Height);
}

HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain* sc, UINT sync_interval, UINT flags) {
    auto& s = st();
    if ((flags & DXGI_PRESENT_TEST) == 0) {
        std::scoped_lock lock(s.mtx);
        if (!s.disabled.load(std::memory_order_acquire) && render::claim_or_is_active(render::Api::DX11)) {
            if (s.imgui_ready && sc != s.swapchain) {
                log("dx11: swapchain changed ({} -> {}), reinitializing ImGui",
                    static_cast<void*>(s.swapchain), static_cast<void*>(sc));
                if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
                ImGui_ImplDX11_Shutdown();
                ImGui_ImplWin32_Shutdown();
                if (s.imgui_ctx) {
                    ImGui::DestroyContext(s.imgui_ctx);
                    s.imgui_ctx = nullptr;
                }
                s.rtv.Reset();
                s.context.Reset();
                s.device.Reset();
                s.swapchain = nullptr;
                s.imgui_ready = false;
            }
            if (!s.imgui_ready) init_imgui(sc);
            if (s.imgui_ready && sc == s.swapchain && !s.rtv && s.device) create_rtv(sc);
            if (s.imgui_ready && sc == s.swapchain && s.rtv) {
                render::run_imgui_frame(s.imgui_ctx, s.cb, [] { ImGui_ImplDX11_NewFrame(); });

                ID3D11RenderTargetView* prev_rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
                ID3D11DepthStencilView* prev_dsv = nullptr;
                s.context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, prev_rtvs, &prev_dsv);

                ID3D11RenderTargetView* rtv = s.rtv.Get();
                s.context->OMSetRenderTargets(1, &rtv, nullptr);
                ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

                s.context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, prev_rtvs, prev_dsv);
                for (auto* r : prev_rtvs) {
                    if (r) r->Release();
                }
                if (prev_dsv) prev_dsv->Release();
            }
        }
    }
    return s.present.stdcall<HRESULT>(sc, sync_interval, flags);
}

HRESULT STDMETHODCALLTYPE hk_ResizeBuffers(IDXGISwapChain* sc, UINT buffer_count, UINT width, UINT height,
                                           DXGI_FORMAT new_format, UINT swapchain_flags) {
    auto& s = st();
    {
        std::scoped_lock lock(s.mtx);
        if (s.swapchain != nullptr && sc == s.swapchain) {
            if (s.context) s.context->OMSetRenderTargets(0, nullptr, nullptr);
            s.rtv.Reset();
        }
    }
    const HRESULT hr = s.resize_buffers.stdcall<HRESULT>(sc, buffer_count, width, height, new_format, swapchain_flags);
    if (SUCCEEDED(hr)) {
        std::scoped_lock lock(s.mtx);
        if (s.imgui_ready && s.device && s.swapchain != nullptr && sc == s.swapchain) {
            create_rtv(sc);
        }
    }
    return hr;
}

} // namespace

std::expected<void, std::string> install(render::Callbacks cb) {
    render::ScopedDummyWindow dummy(L"RetroCC_DummyDX11", 8);
    if (!dummy.hwnd) return std::unexpected("CreateWindowExW failed");

    const DXGI_SWAP_CHAIN_DESC desc{
        .BufferDesc = {.Width = 8, .Height = 8, .Format = DXGI_FORMAT_R8G8B8A8_UNORM},
        .SampleDesc = {.Count = 1, .Quality = 0},
        .BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT,
        .BufferCount = 1,
        .OutputWindow = dummy.hwnd,
        .Windowed = TRUE,
        .SwapEffect = DXGI_SWAP_EFFECT_DISCARD,
    };

    ComPtr<IDXGISwapChain> sc;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    D3D_FEATURE_LEVEL fl{};
    const HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                                     D3D11_SDK_VERSION, &desc, &sc, &dev, &fl, &ctx);

    void** vtable = SUCCEEDED(hr) && sc ? *reinterpret_cast<void***>(sc.Get()) : nullptr;
    void* present_addr = vtable ? vtable[kIdxPresent] : nullptr;
    void* resize_addr = vtable ? vtable[kIdxResizeBuffers] : nullptr;

    sc.Reset();
    ctx.Reset();
    dev.Reset();

    if (FAILED(hr) || !present_addr || !resize_addr)
        return std::unexpected(std::format("D3D11CreateDeviceAndSwapChain failed: {:#x}", static_cast<unsigned>(hr)));

    auto& s = st();
    s.cb = std::move(cb);
    const bool ok = install_inline_hook(s.present, present_addr, reinterpret_cast<void*>(&hk_Present)) &&
                    install_inline_hook(s.resize_buffers, resize_addr, reinterpret_cast<void*>(&hk_ResizeBuffers));
    if (!ok) {
        s.resize_buffers = {};
        s.present = {};
        return std::unexpected("install_inline_hook on IDXGISwapChain vtable failed");
    }

    log("dx11: hooked Present={} ResizeBuffers={}", present_addr, resize_addr);
    return {};
}

void shutdown() {
    auto& s = st();
    s.disabled.store(true, std::memory_order_release);
    s.resize_buffers = {};
    s.present = {};
    std::scoped_lock lock(s.mtx);
    if (s.imgui_ready) {
        if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        if (s.imgui_ctx) {
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
        }
        s.imgui_ready = false;
    }
    s.rtv.Reset();
    s.context.Reset();
    s.device.Reset();
    s.swapchain = nullptr;
    s.cb = {};
}

} // namespace retrocc::backends::dx11

#ifndef RETROCC_MULTI_RENDER
namespace retrocc::backends::render {

std::expected<void, std::string> install(Callbacks cb) {
    return dx11::install(std::move(cb));
}

void shutdown() {
    dx11::shutdown();
}

} // namespace retrocc::backends::render
#endif
