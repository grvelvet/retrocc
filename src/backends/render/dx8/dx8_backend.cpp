#include "render_backends.hpp"
#include "render_utils.hpp"

#if __has_include(<d3d8.h>)
#include <d3d8.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <format>
#include <mutex>

#include <imgui.h>
#include <imgui_impl_win32.h>
#include <safetyhook.hpp>

#include "hook_utils.hpp"
#include "retrocc/log.hpp"
#include "retrocc/overlay_ui.hpp"

namespace retrocc::backends::dx8 {
namespace {

constexpr std::size_t kIdxReset = 14;
constexpr std::size_t kIdxEndScene = 35;

constexpr DWORD kCustomFvf = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;

struct CustomVertex {
    float pos[3];
    D3DCOLOR col;
    float uv[2];
};

struct State {
    std::mutex mtx;
    safetyhook::InlineHook reset;
    safetyhook::InlineHook end_scene;
    render::Callbacks cb;
    IDirect3DDevice8* device{};
    HWND hwnd{};
    ImGuiContext* imgui_ctx{};
    IDirect3DTexture8* font_tex{};
    IDirect3DVertexBuffer8* vb{};
    IDirect3DIndexBuffer8* ib{};
    DWORD state_block{0};
    int vb_size{5000};
    int ib_size{10000};
    bool imgui_ready = false;
    std::atomic<bool> disabled{false};
};

State& st() {
    static State& s = *new State;
    return s;
}

void set_dx8_sampler_nearest(const ImDrawList*, const ImDrawCmd*) {
    if (auto* dev = st().device) {
        dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
        dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
    }
}

void set_dx8_sampler_linear(const ImDrawList*, const ImDrawCmd*) {
    if (auto* dev = st().device) {
        dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
        dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    }
}

void invalidate_device_objects(State& s) {
    if (s.state_block && s.device) {
        s.device->DeleteStateBlock(s.state_block);
        s.state_block = 0;
    }
    if (s.vb) {
        s.vb->Release();
        s.vb = nullptr;
    }
    if (s.ib) {
        s.ib->Release();
        s.ib = nullptr;
    }
    if (s.font_tex) {
        s.font_tex->Release();
        s.font_tex = nullptr;
    }
    if (s.imgui_ctx) {
        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->SetTexID(0);
    }
}

bool create_font_texture(State& s) {
    if (!s.device || !s.imgui_ctx) return false;
    ImGuiIO& io = ImGui::GetIO();
    unsigned char* pixels = nullptr;
    int width = 0, height = 0, bytes_per_pixel = 0;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height, &bytes_per_pixel);
    if (!pixels || width <= 0 || height <= 0) return false;

    IDirect3DTexture8* tex = nullptr;
    if (FAILED(s.device->CreateTexture(static_cast<UINT>(width), static_cast<UINT>(height), 1, 0,
                                       D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex)) ||
        !tex) {
        return false;
    }

    D3DLOCKED_RECT locked{};
    if (FAILED(tex->LockRect(0, &locked, nullptr, 0))) {
        tex->Release();
        return false;
    }
    for (int y = 0; y < height; ++y) {
        const auto* src = pixels + y * width * 4;
        auto* dst = static_cast<unsigned char*>(locked.pBits) + y * locked.Pitch;
        for (int x = 0; x < width; ++x) {
            dst[x * 4 + 0] = src[x * 4 + 2]; // B
            dst[x * 4 + 1] = src[x * 4 + 1]; // G
            dst[x * 4 + 2] = src[x * 4 + 0]; // R
            dst[x * 4 + 3] = src[x * 4 + 3]; // A
        }
    }
    tex->UnlockRect(0);

    s.font_tex = tex;
    io.Fonts->SetTexID(reinterpret_cast<ImTextureID>(tex));
    return true;
}

void setup_render_state(IDirect3DDevice8* dev, float l, float r, float t, float b, DWORD vp_x, DWORD vp_y,
                        DWORD vp_w, DWORD vp_h) {
    D3DVIEWPORT8 vp{};
    vp.X = vp_x;
    vp.Y = vp_y;
    vp.Width = vp_w;
    vp.Height = vp_h;
    vp.MinZ = 0.0f;
    vp.MaxZ = 1.0f;
    dev->SetViewport(&vp);

    D3DMATRIX mat_identity{{{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    }}};
    D3DMATRIX mat_proj{{{
        2.0f / (r - l), 0.0f, 0.0f, 0.0f,
        0.0f, 2.0f / (t - b), 0.0f, 0.0f,
        0.0f, 0.0f, 0.5f, 0.0f,
        (l + r) / (l - r), (t + b) / (b - t), 0.5f, 1.0f,
    }}};
    dev->SetTransform(D3DTS_WORLD, &mat_identity);
    dev->SetTransform(D3DTS_VIEW, &mat_identity);
    dev->SetTransform(D3DTS_PROJECTION, &mat_proj);
}

void render_draw_data(State& s, ImDrawData* draw_data) {
    if (!draw_data || draw_data->TotalVtxCount <= 0) return;
    if (draw_data->DisplaySize.x <= 0.0f || draw_data->DisplaySize.y <= 0.0f) return;

    IDirect3DDevice8* dev = s.device;
    if (!s.vb || s.vb_size < draw_data->TotalVtxCount) {
        if (s.vb) {
            s.vb->Release();
            s.vb = nullptr;
        }
        s.vb_size = draw_data->TotalVtxCount + 5000;
        if (FAILED(dev->CreateVertexBuffer(static_cast<UINT>(s.vb_size * sizeof(CustomVertex)),
                                           D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY, kCustomFvf, D3DPOOL_DEFAULT,
                                           &s.vb))) {
            return;
        }
    }
    if (!s.ib || s.ib_size < draw_data->TotalIdxCount) {
        if (s.ib) {
            s.ib->Release();
            s.ib = nullptr;
        }
        s.ib_size = draw_data->TotalIdxCount + 10000;
        if (FAILED(dev->CreateIndexBuffer(static_cast<UINT>(s.ib_size * sizeof(ImDrawIdx)),
                                          D3DUSAGE_DYNAMIC | D3DUSAGE_WRITEONLY,
                                          sizeof(ImDrawIdx) == 2 ? D3DFMT_INDEX16 : D3DFMT_INDEX32, D3DPOOL_DEFAULT,
                                          &s.ib))) {
            return;
        }
    }

    if (!s.state_block) {
        dev->CreateStateBlock(D3DSBT_ALL, &s.state_block);
    }
    if (!s.state_block) return;
    dev->CaptureStateBlock(s.state_block);

    BYTE* vtx_dst = nullptr;
    BYTE* idx_dst = nullptr;
    if (FAILED(s.vb->Lock(0, static_cast<UINT>(draw_data->TotalVtxCount * sizeof(CustomVertex)), &vtx_dst,
                          D3DLOCK_DISCARD)) ||
        FAILED(s.ib->Lock(0, static_cast<UINT>(draw_data->TotalIdxCount * sizeof(ImDrawIdx)), &idx_dst,
                          D3DLOCK_DISCARD))) {
        if (vtx_dst) s.vb->Unlock();
        if (s.state_block) dev->ApplyStateBlock(s.state_block);
        return;
    }

    auto* vtx_out = reinterpret_cast<CustomVertex*>(vtx_dst);
    auto* idx_out = reinterpret_cast<ImDrawIdx*>(idx_dst);
    for (int n = 0; n < draw_data->CmdListsCount; ++n) {
        const ImDrawList* cmd_list = draw_data->CmdLists[n];
        const ImDrawVert* vtx_src = cmd_list->VtxBuffer.Data;
        for (int i = 0; i < cmd_list->VtxBuffer.Size; ++i) {
            vtx_out->pos[0] = vtx_src->pos.x;
            vtx_out->pos[1] = vtx_src->pos.y;
            vtx_out->pos[2] = 0.0f;
            const ImU32 c = vtx_src->col;
            vtx_out->col = (c & 0xFF00FF00u) | ((c & 0x00FF0000u) >> 16) | ((c & 0x000000FFu) << 16);
            vtx_out->uv[0] = vtx_src->uv.x;
            vtx_out->uv[1] = vtx_src->uv.y;
            ++vtx_out;
            ++vtx_src;
        }
        std::memcpy(idx_out, cmd_list->IdxBuffer.Data,
                    static_cast<std::size_t>(cmd_list->IdxBuffer.Size) * sizeof(ImDrawIdx));
        idx_out += cmd_list->IdxBuffer.Size;
    }
    s.vb->Unlock();
    s.ib->Unlock();

    dev->SetPixelShader(0);
    dev->SetVertexShader(kCustomFvf);
    dev->SetRenderState(D3DRS_FILLMODE, D3DFILL_SOLID);
    dev->SetRenderState(D3DRS_SHADEMODE, D3DSHADE_GOURAUD);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_ZENABLE, FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_ADD);
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0000000Fu);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_RANGEFOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_SPECULARENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_CLIPPING, TRUE);
    dev->SetRenderState(D3DRS_CLIPPLANEENABLE, 0);
    dev->SetRenderState(D3DRS_COLORVERTEX, TRUE);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_RESULTARG, D3DTA_CURRENT);
    dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_LINEAR);
    dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_LINEAR);
    dev->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
    dev->SetTexture(1, nullptr);

    dev->SetStreamSource(0, s.vb, sizeof(CustomVertex));

    const ImVec2 clip_off = draw_data->DisplayPos;
    const float fb_w = draw_data->DisplaySize.x;
    const float fb_h = draw_data->DisplaySize.y;
    float bb_w = fb_w;
    float bb_h = fb_h;
    if (IDirect3DSurface8* bb = nullptr; SUCCEEDED(dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        D3DSURFACE_DESC bb_desc{};
        if (SUCCEEDED(bb->GetDesc(&bb_desc)) && bb_desc.Width > 0 && bb_desc.Height > 0) {
            bb_w = std::min(fb_w, static_cast<float>(bb_desc.Width));
            bb_h = std::min(fb_h, static_cast<float>(bb_desc.Height));
        }
        bb->Release();
    }

    int global_vtx_offset = 0;
    int global_idx_offset = 0;
    for (int n = 0; n < draw_data->CmdListsCount; ++n) {
        const ImDrawList* cmd_list = draw_data->CmdLists[n];
        for (int cmd_i = 0; cmd_i < cmd_list->CmdBuffer.Size; ++cmd_i) {
            const ImDrawCmd* pcmd = &cmd_list->CmdBuffer[cmd_i];
            if (pcmd->UserCallback != nullptr) {
                if (pcmd->UserCallback == ImDrawCallback_ResetRenderState) {
                    const DWORD full_w = static_cast<DWORD>(bb_w);
                    const DWORD full_h = static_cast<DWORD>(bb_h);
                    if (full_w > 0 && full_h > 0) {
                        setup_render_state(dev, clip_off.x + 0.5f, clip_off.x + bb_w + 0.5f, clip_off.y + 0.5f,
                                           clip_off.y + bb_h + 0.5f, 0, 0, full_w, full_h);
                    }
                } else {
                    pcmd->UserCallback(cmd_list, pcmd);
                }
            } else {
                const float x1 = std::clamp(pcmd->ClipRect.x - clip_off.x, 0.0f, bb_w);
                const float y1 = std::clamp(pcmd->ClipRect.y - clip_off.y, 0.0f, bb_h);
                const float x2 = std::clamp(pcmd->ClipRect.z - clip_off.x, 0.0f, bb_w);
                const float y2 = std::clamp(pcmd->ClipRect.w - clip_off.y, 0.0f, bb_h);
                const DWORD vp_w = (x2 > x1) ? static_cast<DWORD>(x2 - x1) : 0u;
                const DWORD vp_h = (y2 > y1) ? static_cast<DWORD>(y2 - y1) : 0u;
                if (vp_w > 0 && vp_h > 0) {
                    setup_render_state(dev, clip_off.x + x1 + 0.5f, clip_off.x + x1 + static_cast<float>(vp_w) + 0.5f,
                                       clip_off.y + y1 + 0.5f, clip_off.y + y1 + static_cast<float>(vp_h) + 0.5f,
                                       static_cast<DWORD>(x1), static_cast<DWORD>(y1), vp_w, vp_h);
                    auto* tex = reinterpret_cast<IDirect3DBaseTexture8*>(pcmd->GetTexID());
                    dev->SetTexture(0, tex);
                    dev->SetIndices(s.ib, static_cast<UINT>(pcmd->VtxOffset + global_vtx_offset));
                    dev->DrawIndexedPrimitive(D3DPT_TRIANGLELIST, 0,
                                              static_cast<UINT>(cmd_list->VtxBuffer.Size),
                                              static_cast<UINT>(pcmd->IdxOffset + global_idx_offset),
                                              pcmd->ElemCount / 3);
                }
            }
        }
        global_idx_offset += cmd_list->IdxBuffer.Size;
        global_vtx_offset += cmd_list->VtxBuffer.Size;
    }

    if (s.state_block) dev->ApplyStateBlock(s.state_block);
}

void release_device_ref(State& s) {
    if (s.device) {
        s.device->Release();
        s.device = nullptr;
    }
}

void init_imgui(IDirect3DDevice8* dev) {
    auto& s = st();
    dev->AddRef();
    s.device = dev;

    D3DDEVICE_CREATION_PARAMETERS cp{};
    if (FAILED(dev->GetCreationParameters(&cp)) || !cp.hFocusWindow) {
        log("dx8: GetCreationParameters failed");
        release_device_ref(s);
        s.disabled.store(true, std::memory_order_release);
        return;
    }
    s.hwnd = cp.hFocusWindow;

    RECT rc{};
    GetClientRect(s.hwnd, &rc);
    const unsigned int screen_h = (rc.bottom > rc.top) ? static_cast<unsigned int>(rc.bottom - rc.top) : 1080u;

    ImGuiIO* io_ptr{};
    s.imgui_ctx = render::create_overlay_imgui_context(&io_ptr);
    ImGuiIO& io = *io_ptr;
    io.BackendRendererName = "imgui_impl_dx8_retrocc";

    if (!ImGui_ImplWin32_Init(s.hwnd)) {
        log("dx8: ImGui_ImplWin32_Init failed");
        ImGui::DestroyContext(s.imgui_ctx);
        s.imgui_ctx = nullptr;
        release_device_ref(s);
        s.disabled.store(true, std::memory_order_release);
        return;
    }

    ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest = &set_dx8_sampler_nearest;
    ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear = &set_dx8_sampler_linear;
    if (s.cb.on_init_fonts) s.cb.on_init_fonts(io, screen_h);
    if (!create_font_texture(s)) {
        log("dx8: create_font_texture failed");
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext(s.imgui_ctx);
        s.imgui_ctx = nullptr;
        release_device_ref(s);
        s.disabled.store(true, std::memory_order_release);
        return;
    }
    s.imgui_ready = true;
    log("dx8: ImGui ready, hwnd={} {}x{}", static_cast<void*>(s.hwnd), rc.right - rc.left, rc.bottom - rc.top);
}

bool is_rendering_to_backbuffer(IDirect3DDevice8* dev) {
    IDirect3DSurface8* rt = nullptr;
    IDirect3DSurface8* bb = nullptr;
    bool match = false;
    if (SUCCEEDED(dev->GetRenderTarget(&rt)) &&
        SUCCEEDED(dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb))) {
        match = (rt != nullptr && rt == bb);
    }
    if (rt) rt->Release();
    if (bb) bb->Release();
    return match;
}

HRESULT WINAPI hk_EndScene(IDirect3DDevice8* dev) {
    auto& s = st();
    if (!s.disabled.load(std::memory_order_acquire) && dev != nullptr && is_rendering_to_backbuffer(dev) &&
        render::claim_or_is_active(render::Api::DX8)) {
        std::scoped_lock lock(s.mtx);
        if (s.disabled.load(std::memory_order_acquire)) return s.end_scene.stdcall<HRESULT>(dev);
        if (s.imgui_ready && dev != s.device) {
            log("dx8: device changed ({} -> {}), reinitializing ImGui", static_cast<void*>(s.device),
                static_cast<void*>(dev));
            if (s.imgui_ctx) ImGui::SetCurrentContext(s.imgui_ctx);
            invalidate_device_objects(s);
            ImGui_ImplWin32_Shutdown();
            if (s.imgui_ctx) {
                ImGui::DestroyContext(s.imgui_ctx);
                s.imgui_ctx = nullptr;
            }
            s.imgui_ready = false;
            release_device_ref(s);
        }
        if (!s.imgui_ready) init_imgui(dev);
        if (s.imgui_ready && dev == s.device) {
            if (!s.font_tex) create_font_texture(s);
            render::run_imgui_frame(s.imgui_ctx, s.cb, [] {});
            render_draw_data(s, ImGui::GetDrawData());
        }
    }
    return s.end_scene.stdcall<HRESULT>(dev);
}

HRESULT WINAPI hk_Reset(IDirect3DDevice8* dev, D3DPRESENT_PARAMETERS* pp) {
    auto& s = st();
    return render::run_dx_reset(
        s, dev,
        [&] { invalidate_device_objects(s); },
        [&] { return s.reset.stdcall<HRESULT>(dev, pp); },
        [&] { create_font_texture(s); });
}

} // namespace

std::expected<void, std::string> install(render::Callbacks cb) {
    HMODULE d3d8_mod = GetModuleHandleA("d3d8.dll");
    if (!d3d8_mod) d3d8_mod = LoadLibraryA("d3d8.dll");
    if (!d3d8_mod) return std::unexpected("d3d8.dll not available");

    using Direct3DCreate8Fn = IDirect3D8*(WINAPI*)(UINT);
    auto create8 = reinterpret_cast<Direct3DCreate8Fn>(GetProcAddress(d3d8_mod, "Direct3DCreate8"));
    if (!create8) return std::unexpected("Direct3DCreate8 not found in d3d8.dll");

    render::ScopedDummyWindow dummy(L"RetroCCDummyDX8", 100);
    if (!dummy.hwnd) return std::unexpected("CreateWindowExW failed");

    IDirect3D8* d3d = create8(D3D_SDK_VERSION);
    if (!d3d) return std::unexpected("Direct3DCreate8 failed");

    D3DDISPLAYMODE mode{};
    if (FAILED(d3d->GetAdapterDisplayMode(D3DADAPTER_DEFAULT, &mode))) {
        mode.Format = D3DFMT_X8R8G8B8;
    }

    D3DPRESENT_PARAMETERS pp{};
    pp.Windowed = TRUE;
    pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    pp.BackBufferFormat = mode.Format;
    pp.hDeviceWindow = dummy.hwnd;

    IDirect3DDevice8* dev{};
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
        return std::unexpected(std::format("IDirect3DDevice8 dummy create failed: {:#x}", static_cast<unsigned>(hr)));
    }

    auto& s = st();
    s.cb = std::move(cb);
    const bool ok = install_inline_hook(s.reset, reset_addr, reinterpret_cast<void*>(&hk_Reset)) &&
                    install_inline_hook(s.end_scene, end_scene_addr, reinterpret_cast<void*>(&hk_EndScene));
    if (!ok) {
        s.end_scene = {};
        s.reset = {};
        return std::unexpected("install_inline_hook on IDirect3DDevice8 vtable failed");
    }

    log("dx8: hooked EndScene={} Reset={}", end_scene_addr, reset_addr);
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
        invalidate_device_objects(s);
        ImGui_ImplWin32_Shutdown();
        if (s.imgui_ctx) {
            ImGui::DestroyContext(s.imgui_ctx);
            s.imgui_ctx = nullptr;
        }
        s.imgui_ready = false;
    }
    release_device_ref(s);
    s.hwnd = nullptr;
    s.cb = {};
}

} // namespace retrocc::backends::dx8

#else // !__has_include(<d3d8.h>)

namespace retrocc::backends::dx8 {

std::expected<void, std::string> install(render::Callbacks) {
    return std::unexpected("DX8 backend skipped: d3d8.h not found (use LLVM-MinGW or d3d8to9)");
}

void shutdown() {}

} // namespace retrocc::backends::dx8

#endif // __has_include(<d3d8.h>)

#ifndef RETROCC_MULTI_RENDER
namespace retrocc::backends::render {
std::expected<void, std::string> install(Callbacks cb) {
    return dx8::install(std::move(cb));
}
void shutdown() {
    dx8::shutdown();
}
} // namespace retrocc::backends::render
#endif
