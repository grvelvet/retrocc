#include "render_backends.hpp"
#include "render_utils.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <format>
#include <mutex>

#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_win32.h>
#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"
#include "retrocc/overlay_ui.hpp"

namespace retrocc::backends::gl {
namespace {

using PFN_glGetString = const unsigned char*(APIENTRY*)(unsigned int name);
using PFN_glTexParameteri = void(APIENTRY*)(unsigned int target, unsigned int pname, int param);
using PFN_glBindTexture = void(APIENTRY*)(unsigned int target, unsigned int texture);
using PFN_glGetIntegerv = void(APIENTRY*)(unsigned int pname, int* params);
using PFN_glIsEnabled = unsigned char(APIENTRY*)(unsigned int cap);
using PFN_glEnable = void(APIENTRY*)(unsigned int cap);
using PFN_glDisable = void(APIENTRY*)(unsigned int cap);
constexpr unsigned int kGlVersion = 0x1F02;
constexpr unsigned int kGlTexture2D = 0x0DE1;
constexpr unsigned int kGlTextureBinding2D = 0x8069;
constexpr unsigned int kGlTextureMagFilter = 0x2800;
constexpr unsigned int kGlTextureMinFilter = 0x2801;
constexpr unsigned int kGlFramebufferSrgb = 0x8DB9;
constexpr int kGlNearest = 0x2600;
constexpr int kGlLinear = 0x2601;

PFN_glTexParameteri g_glTexParameteri{};
PFN_glBindTexture g_glBindTexture{};
PFN_glGetIntegerv g_glGetIntegerv{};
PFN_glIsEnabled g_glIsEnabled{};
PFN_glEnable g_glEnable{};
PFN_glDisable g_glDisable{};

void set_gl_font_sampler(int filter) {
    if (!g_glTexParameteri || !g_glBindTexture || !g_glGetIntegerv) return;
    const auto font_tex = static_cast<unsigned int>(
        static_cast<std::uintptr_t>(ImGui::GetIO().Fonts->TexRef.GetTexID()));
    if (font_tex == 0) return;
    int prev_tex = 0;
    g_glGetIntegerv(kGlTextureBinding2D, &prev_tex);
    g_glBindTexture(kGlTexture2D, font_tex);
    g_glTexParameteri(kGlTexture2D, kGlTextureMinFilter, filter);
    g_glTexParameteri(kGlTexture2D, kGlTextureMagFilter, filter);
    g_glBindTexture(kGlTexture2D, static_cast<unsigned int>(prev_tex));
}

void set_gl_sampler_nearest(const ImDrawList*, const ImDrawCmd*) {
    set_gl_font_sampler(kGlNearest);
}

void set_gl_sampler_linear(const ImDrawList*, const ImDrawCmd*) {
    set_gl_font_sampler(kGlLinear);
}

struct State {
    std::mutex mtx;
    safetyhook::InlineHook wgl_swap_buffers;
    safetyhook::InlineHook gdi_swap_buffers;
    render::Callbacks cb;
    HWND hwnd{};
    HGLRC hglrc{};
    ImGuiContext* imgui_ctx{};
    bool imgui_ready = false;
    std::atomic<bool> disabled{false};
};

// Intentionally leaked to avoid unhooking under Loader Lock.
State& st() {
    static State& s = *new State;
    return s;
}

const char* detect_glsl_version(HMODULE gl_mod) {
    auto get_str = reinterpret_cast<PFN_glGetString>(GetProcAddress(gl_mod, "glGetString"));
    if (!get_str) return nullptr;
    const char* ver = reinterpret_cast<const char*>(get_str(kGlVersion));
    if (!ver) return nullptr;
    int maj = 0, min = 0;
    if (std::sscanf(ver, "%d.%d", &maj, &min) == 2 && (maj > 3 || (maj == 3 && min >= 2))) {
        return "#version 150";
    }
    return nullptr;
}

void init_imgui(HDC hdc) {
    auto& s = st();
    s.hglrc = wglGetCurrentContext();
    s.hwnd = WindowFromDC(hdc);
    if (!s.hwnd) {
        log("gl: WindowFromDC returned null");
        s.disabled = true;
        return;
    }

    RECT rc{};
    GetClientRect(s.hwnd, &rc);
    const unsigned int screen_h = (rc.bottom > rc.top) ? static_cast<unsigned int>(rc.bottom - rc.top) : 1080u;

    ImGuiIO* io_ptr{};
    s.imgui_ctx = render::create_overlay_imgui_context(&io_ptr);
    ImGuiIO& io = *io_ptr;

    HMODULE gl_mod = GetModuleHandleA("opengl32.dll");
    if (gl_mod) {
        g_glTexParameteri = reinterpret_cast<PFN_glTexParameteri>(GetProcAddress(gl_mod, "glTexParameteri"));
        g_glBindTexture = reinterpret_cast<PFN_glBindTexture>(GetProcAddress(gl_mod, "glBindTexture"));
        g_glGetIntegerv = reinterpret_cast<PFN_glGetIntegerv>(GetProcAddress(gl_mod, "glGetIntegerv"));
        g_glIsEnabled = reinterpret_cast<PFN_glIsEnabled>(GetProcAddress(gl_mod, "glIsEnabled"));
        g_glEnable = reinterpret_cast<PFN_glEnable>(GetProcAddress(gl_mod, "glEnable"));
        g_glDisable = reinterpret_cast<PFN_glDisable>(GetProcAddress(gl_mod, "glDisable"));
        ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest = &set_gl_sampler_nearest;
        ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear = &set_gl_sampler_linear;
    }
    const char* glsl = gl_mod ? detect_glsl_version(gl_mod) : nullptr;
    if (!ImGui_ImplWin32_InitForOpenGL(s.hwnd)) {
        log("gl: ImGui_ImplWin32_InitForOpenGL failed");
        ImGui::DestroyContext(s.imgui_ctx);
        s.imgui_ctx = nullptr;
        s.disabled.store(true, std::memory_order_release);
        return;
    }
    if (!ImGui_ImplOpenGL3_Init(glsl)) {
        log("gl: ImGui_ImplOpenGL3_Init failed (glsl={})", glsl ? glsl : "default");
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(s.imgui_ctx);
        s.imgui_ctx = nullptr;
        s.disabled.store(true, std::memory_order_release);
        return;
    }

    if (s.cb.on_init_fonts) s.cb.on_init_fonts(io, screen_h);
    s.imgui_ready = true;
    log("gl: ImGui ready (glsl={}), hwnd={} {}x{}",
        glsl ? glsl : "default", static_cast<void*>(s.hwnd), rc.right - rc.left, rc.bottom - rc.top);
}

void render_overlay(HDC hdc) {
    auto& s = st();
    const HGLRC cur_ctx = wglGetCurrentContext();
    if (s.disabled.load(std::memory_order_acquire) || hdc == nullptr || cur_ctx == nullptr) return;
    if (!render::claim_or_is_active(render::Api::GL)) return;
    std::scoped_lock lock(s.mtx);
    if (s.disabled.load(std::memory_order_acquire)) return;
    if (s.imgui_ready && cur_ctx != s.hglrc) {
        log("gl: HGLRC changed ({} -> {}), reinitializing ImGui",
            static_cast<void*>(s.hglrc), static_cast<void*>(cur_ctx));
        if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
        // Do NOT call ImGui_ImplOpenGL3_Shutdown() here: cur_ctx is the NEW context, so deleting
        // old GL integer IDs would corrupt objects owned by the game in cur_ctx.
        ImGui_ImplWin32_Shutdown();
        if (s.imgui_ctx) {
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
        }
        s.imgui_ready = false;
        s.hglrc = nullptr;
        s.hwnd = nullptr;
    }
    if (!s.imgui_ready) init_imgui(hdc);
    if (!s.imgui_ready) return;
    if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);

    if (HWND cur_hwnd = WindowFromDC(hdc); cur_hwnd != nullptr && cur_hwnd != s.hwnd) {
        ImGui_ImplWin32_Shutdown();
        if (ImGui_ImplWin32_InitForOpenGL(cur_hwnd)) {
            s.hwnd = cur_hwnd;
            log("gl: reattached ImGui Win32 to hwnd={}", static_cast<void*>(cur_hwnd));
        } else {
            log("gl: ImGui_ImplWin32_InitForOpenGL failed on hwnd reattach, disabling");
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
            s.imgui_ready = false;
            s.disabled.store(true, std::memory_order_release);
            return;
        }
    }

    render::run_imgui_frame(s.imgui_ctx, s.cb, [] { ImGui_ImplOpenGL3_NewFrame(); });

    const bool srgb_was_on = (g_glIsEnabled && g_glDisable && g_glEnable && g_glIsEnabled(kGlFramebufferSrgb) != 0);
    if (srgb_was_on) g_glDisable(kGlFramebufferSrgb);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
    if (srgb_was_on) g_glEnable(kGlFramebufferSrgb);
}

thread_local bool g_in_swap = false;

BOOL WINAPI hk_wglSwapBuffers(HDC hdc) {
    auto& s = st();
    if (!g_in_swap) {
        g_in_swap = true;
        render_overlay(hdc);
        const BOOL res = s.wgl_swap_buffers.stdcall<BOOL>(hdc);
        g_in_swap = false;
        return res;
    }
    return s.wgl_swap_buffers.stdcall<BOOL>(hdc);
}

BOOL WINAPI hk_GdiSwapBuffers(HDC hdc) {
    auto& s = st();
    if (!g_in_swap) {
        g_in_swap = true;
        render_overlay(hdc);
        const BOOL res = s.gdi_swap_buffers.stdcall<BOOL>(hdc);
        g_in_swap = false;
        return res;
    }
    return s.gdi_swap_buffers.stdcall<BOOL>(hdc);
}

} // namespace

std::expected<void, std::string> install(render::Callbacks cb) {
    HMODULE gl = GetModuleHandleA("opengl32.dll");
    if (!gl) gl = LoadLibraryA("opengl32.dll");
    if (!gl) return std::unexpected("opengl32.dll not available");

    void* wgl_target = reinterpret_cast<void*>(GetProcAddress(gl, "wglSwapBuffers"));
    HMODULE gdi = GetModuleHandleA("gdi32.dll");
    void* gdi_target = gdi ? reinterpret_cast<void*>(GetProcAddress(gdi, "SwapBuffers")) : nullptr;
    if (!wgl_target && !gdi_target) return std::unexpected("SwapBuffers exports not found");

    auto& s = st();
    s.cb = std::move(cb);
    if (wgl_target) install_inline_hook(s.wgl_swap_buffers, wgl_target, reinterpret_cast<void*>(&hk_wglSwapBuffers));
    if (gdi_target) install_inline_hook(s.gdi_swap_buffers, gdi_target, reinterpret_cast<void*>(&hk_GdiSwapBuffers));
    if (!s.wgl_swap_buffers && !s.gdi_swap_buffers) return std::unexpected("install_inline_hook(SwapBuffers) failed");

    log("gl: hooked wglSwapBuffers={} SwapBuffers={}", wgl_target, gdi_target);
    return {};
}

void shutdown() {
    auto& s = st();
    s.disabled.store(true, std::memory_order_release);
    s.wgl_swap_buffers = {};
    s.gdi_swap_buffers = {};
    std::scoped_lock lock(s.mtx);
    if (s.imgui_ready) {
        if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
        if (s.hglrc != nullptr && wglGetCurrentContext() == s.hglrc) {
            ImGui_ImplOpenGL3_Shutdown();
        }
        ImGui_ImplWin32_Shutdown();
        if (s.imgui_ctx) {
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
        }
        s.imgui_ready = false;
    }
    s.hglrc = nullptr;
    s.hwnd = nullptr;
    s.cb = {};
}

} // namespace retrocc::backends::gl

#ifndef RETROCC_MULTI_RENDER
namespace retrocc::backends::render {
std::expected<void, std::string> install(Callbacks cb) {
    return gl::install(std::move(cb));
}
void shutdown() {
    gl::shutdown();
}
} // namespace retrocc::backends::render
#endif
