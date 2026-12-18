#pragma once
#include <windows.h>

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <mutex>
#include "input_capture_backend.hpp"
#include "render_backend.hpp"
#include "retrocc/overlay_ui.hpp"

namespace retrocc::backends::render {

struct ScopedDummyWindow {
    WNDCLASSEXW wc{};
    HWND hwnd{};
    bool registered{false};

    explicit ScopedDummyWindow(const wchar_t* class_name, int size = 8) {
        wc = {
            .cbSize = sizeof(wc),
            .lpfnWndProc = DefWindowProcW,
            .hInstance = GetModuleHandleW(nullptr),
            .lpszClassName = class_name,
        };
        registered = RegisterClassExW(&wc) || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
        if (registered) {
            hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
                                   0, 0, size, size, nullptr, nullptr, wc.hInstance, nullptr);
        }
    }

    ~ScopedDummyWindow() {
        if (hwnd) DestroyWindow(hwnd);
        if (registered) UnregisterClassW(wc.lpszClassName, wc.hInstance);
    }

    ScopedDummyWindow(const ScopedDummyWindow&) = delete;
    ScopedDummyWindow& operator=(const ScopedDummyWindow&) = delete;
};

inline ImGuiContext* create_overlay_imgui_context(ImGuiIO** out_io = nullptr) {
    retrocc::backends::input::register_input_capture();
    IMGUI_CHECKVERSION();
    ImGuiContext* ctx = ImGui::CreateContext();
    ImGui::SetCurrentContext(ctx);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange | ImGuiConfigFlags_NoMouse;
    if (out_io) *out_io = &io;
    return ctx;
}

template <typename BackendNewFrameFn>
inline void run_imgui_frame(ImGuiContext* ctx, const Callbacks& cb, BackendNewFrameFn&& backend_new_frame) {
    if (ctx) ImGui::SetCurrentContext(ctx);
    backend_new_frame();
    retrocc::ScopedOverlayInputFrame overlay_input;
    ImGui_ImplWin32_NewFrame();
    overlay_input.sync_before_new_frame();
    ImGui::NewFrame();
    if (cb.on_frame) cb.on_frame();
    ImGui::Render();
}

template <typename StateT, typename DevT, typename InvalidateFn, typename ResetCallFn, typename RecreateFn>
inline HRESULT run_dx_reset(StateT& s, DevT* dev, InvalidateFn&& invalidate,
                            ResetCallFn&& reset_call, RecreateFn&& recreate) {
    {
        std::scoped_lock lock(s.mtx);
        if (s.imgui_ready && dev == s.device) {
            if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
            invalidate();
        }
    }
    const HRESULT hr = reset_call();
    if (SUCCEEDED(hr)) {
        std::scoped_lock lock(s.mtx);
        if (s.imgui_ready && dev == s.device) {
            if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
            recreate();
        }
    }
    return hr;
}

} // namespace retrocc::backends::render
