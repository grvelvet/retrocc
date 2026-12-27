#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <d3d11.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

#include "retrocc/config.hpp"
#include "retrocc/dictionary.hpp"
#include "retrocc/log.hpp"
#include "retrocc/overlay_ui.hpp"
#include "retrocc/subtitle_manager.hpp"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace {

ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_ctx = nullptr;
IDXGISwapChain* g_swap = nullptr;
ID3D11RenderTargetView* g_rtv = nullptr;
ID3D11ShaderResourceView* g_bg_srv = nullptr;
int g_bg_w = 0;
int g_bg_h = 0;
std::wstring g_pending_drop_path;
bool g_resize_pending = false;
UINT g_resize_w = 0;
UINT g_resize_h = 0;

void cleanup_rtv() {
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

void create_rtv() {
    cleanup_rtv();
    ID3D11Texture2D* bb = nullptr;
    if (SUCCEEDED(g_swap->GetBuffer(0, IID_PPV_ARGS(&bb))) && bb) {
        g_device->CreateRenderTargetView(bb, nullptr, &g_rtv);
        bb->Release();
    }
}

void release_bg_tex() {
    if (g_bg_srv) {
        g_bg_srv->Release();
        g_bg_srv = nullptr;
    }
    g_bg_w = g_bg_h = 0;
}

bool load_bg_image(const std::filesystem::path& path) {
    if (!g_device) return false;
    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) || !factory) {
        return false;
    }

    bool ok = false;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    if (SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                     WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                   nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        conv->GetSize(&w, &h);
        if (w > 0 && h > 0) {
            std::vector<BYTE> pixels(static_cast<std::size_t>(w) * h * 4);
            if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size()), pixels.data()))) {
                D3D11_TEXTURE2D_DESC desc{};
                desc.Width = w;
                desc.Height = h;
                desc.MipLevels = 1;
                desc.ArraySize = 1;
                desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                desc.SampleDesc.Count = 1;
                desc.Usage = D3D11_USAGE_DEFAULT;
                desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

                D3D11_SUBRESOURCE_DATA init{};
                init.pSysMem = pixels.data();
                init.SysMemPitch = w * 4;

                ID3D11Texture2D* tex = nullptr;
                if (SUCCEEDED(g_device->CreateTexture2D(&desc, &init, &tex)) && tex) {
                    ID3D11ShaderResourceView* srv = nullptr;
                    if (SUCCEEDED(g_device->CreateShaderResourceView(tex, nullptr, &srv)) && srv) {
                        release_bg_tex();
                        g_bg_srv = srv;
                        g_bg_w = static_cast<int>(w);
                        g_bg_h = static_cast<int>(h);
                        ok = true;
                    }
                    tex->Release();
                }
            }
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return ok;
}

bool create_device_d3d(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL fl{};
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                             D3D11_SDK_VERSION, &sd, &g_swap, &g_device, &fl, &g_ctx))) {
        return false;
    }
    create_rtv();
    return true;
}

void cleanup_d3d() {
    release_bg_tex();
    cleanup_rtv();
    if (g_swap) { g_swap->Release(); g_swap = nullptr; }
    if (g_ctx) { g_ctx->Release(); g_ctx = nullptr; }
    if (g_device) { g_device->Release(); g_device = nullptr; }
}

std::optional<std::filesystem::path> pick_image_file(HWND owner) {
    wchar_t buf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Images (*.png;*.jpg;*.jpeg;*.bmp)\0*.png;*.jpg;*.jpeg;*.bmp\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (GetOpenFileNameW(&ofn)) return std::filesystem::path(buf);
    return std::nullopt;
}

std::optional<std::filesystem::path> pick_folder(HWND owner) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Select game directory (or its retrocc/ folder)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    if (LPITEMIDLIST pidl = SHBrowseForFolderW(&bi)) {
        wchar_t buf[MAX_PATH]{};
        const BOOL ok = SHGetPathFromIDListW(pidl, buf);
        CoTaskMemFree(pidl);
        if (ok) return std::filesystem::path(buf);
    }
    return std::nullopt;
}

std::filesystem::path normalize_game_root(const std::filesystem::path& p) {
    std::error_code ec;
    if (p.filename() == L"retrocc" || p.filename() == "retrocc") {
        return p.parent_path();
    }
    if (std::filesystem::exists(p / "retrocc", ec)) {
        return p;
    }
    return p;
}

LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return 1;
    switch (msg) {
    case WM_SIZE:
        if (wp != SIZE_MINIMIZED) {
            g_resize_w = LOWORD(lp);
            g_resize_h = HIWORD(lp);
            g_resize_pending = true;
        }
        return 0;
    case WM_DROPFILES: {
        HDROP drop = reinterpret_cast<HDROP>(wp);
        wchar_t buf[MAX_PATH]{};
        if (DragQueryFileW(drop, 0, buf, MAX_PATH)) {
            g_pending_drop_path = buf;
        }
        DragFinish(drop);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void draw_background(int bg_mode, float w, float h) {
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    if (bg_mode == 3 && g_bg_srv && g_bg_w > 0 && g_bg_h > 0) {
        // Cover-fit preserving aspect ratio.
        const float src_ar = static_cast<float>(g_bg_w) / static_cast<float>(g_bg_h);
        const float dst_ar = w / std::max(1.0f, h);
        ImVec2 uv0{0.0f, 0.0f}, uv1{1.0f, 1.0f};
        if (src_ar > dst_ar) {
            const float crop = (1.0f - dst_ar / src_ar) * 0.5f;
            uv0.x = crop;
            uv1.x = 1.0f - crop;
        } else {
            const float crop = (1.0f - src_ar / dst_ar) * 0.5f;
            uv0.y = crop;
            uv1.y = 1.0f - crop;
        }
        bg->AddImage(reinterpret_cast<ImTextureID>(g_bg_srv), {0.0f, 0.0f}, {w, h}, uv0, uv1);
        return;
    }
    if (bg_mode == 1) {
        // Bright daylight sky/ground gradient to stress-test contrast.
        bg->AddRectFilledMultiColor({0.0f, 0.0f}, {w, h},
                                    IM_COL32(205, 220, 235, 255), IM_COL32(190, 210, 228, 255),
                                    IM_COL32(222, 218, 200, 255), IM_COL32(235, 228, 210, 255));
    } else if (bg_mode == 2) {
        // Checkerboard grid to inspect alpha/feathering/rounding.
        const float cell = 32.0f;
        for (float y = 0.0f; y < h; y += cell) {
            for (float x = 0.0f; x < w; x += cell) {
                const bool odd = (static_cast<int>(x / cell) + static_cast<int>(y / cell)) & 1;
                bg->AddRectFilled({x, y}, {x + cell, y + cell},
                                  odd ? IM_COL32(72, 76, 84, 255) : IM_COL32(46, 50, 56, 255));
            }
        }
    } else {
        // Dark dungeon/night gradient.
        bg->AddRectFilledMultiColor({0.0f, 0.0f}, {w, h},
                                    IM_COL32(16, 20, 28, 255), IM_COL32(22, 26, 36, 255),
                                    IM_COL32(34, 30, 26, 255), IM_COL32(14, 16, 22, 255));
    }
}

void apply_preview_preset(int idx, retrocc::Config& cfg) {
    retrocc::copy_visual_appearance(cfg, retrocc::default_config());
    cfg.theme_mode = "custom";
    cfg.custom_use_game_hooks = false;
    cfg.max_lines = 5;
    cfg.max_wrapped_lines = 0;

    switch (idx) {
    case 0: // Default (default_rcc)
        break;
    case 1: // Cinema Minimal (no banner)
        cfg.style = retrocc::SubStyle::Modern;
        cfg.bg_opacity = 0.0f;
        cfg.border_thickness = 0.0f;
        cfg.border_roughness = 0.0f;
        cfg.text_color = "#F4F1EA";
        cfg.cc_color = "#CFD4DC";
        cfg.text_opacity = 0.96f;
        cfg.text_align = "center";
        cfg.max_lines = 2;
        cfg.max_wrapped_lines = 3;
        cfg.slide_animation = true;
        break;
    case 2: // Retro Pixel (SVGA)
        cfg.style = retrocc::SubStyle::Retro;
        cfg.bg_opacity = 0.74f;
        cfg.banner_bg = "#140A0A";
        cfg.banner_border_top = "#9E2921";
        cfg.banner_border_bot = "#3D0D0D";
        cfg.border_thickness = 1.0f;
        cfg.border_roughness = 0.0f;
        cfg.banner_padding_x = 22.0f;
        cfg.banner_padding_y = 8.0f;
        cfg.banner_wing_ratio = 0.22f;
        cfg.banner_rounding = 0.0f;
        cfg.banner_scanline_opacity = 0.28f;
        cfg.text_color = "#F5EDE0";
        cfg.hud_color = "#FAD975";
        cfg.text_opacity = 1.0f;
        break;
    case 3: // Forged Dark (Stealth)
        cfg.style = retrocc::SubStyle::Modern;
        cfg.bg_opacity = 0.72f;
        cfg.banner_bg = "#11161F";
        cfg.banner_border_top = "#687078";
        cfg.banner_border_bot = "#32373C";
        cfg.banner_soft_edges = true;
        cfg.border_thickness = 2.2f;
        cfg.border_roughness = 0.65f;
        cfg.banner_padding_x = 28.0f;
        cfg.banner_padding_y = 8.0f;
        cfg.banner_wing_ratio = 0.34f;
        cfg.banner_rounding = 0.0f;
        cfg.text_color = "#F5EDE0";
        cfg.hud_color = "#FAD975";
        cfg.cc_position = "top_center";
        cfg.text_align = "left";
        cfg.slide_animation = false;
        break;
    case 4: // Tactical HUD (Sci-Fi)
        cfg.style = retrocc::SubStyle::Modern;
        cfg.bg_opacity = 0.80f;
        cfg.banner_bg = "#0A141C";
        cfg.banner_border_top = "#2EC4D6";
        cfg.banner_border_bot = "#134D59";
        cfg.border_thickness = 1.2f;
        cfg.border_roughness = 0.0f;
        cfg.banner_padding_x = 18.0f;
        cfg.banner_padding_y = 8.0f;
        cfg.banner_rounding = 2.0f;
        cfg.text_color = "#E8F6F8";
        cfg.cc_color = "#7AD6E3";
        cfg.hud_color = "#5BE0F0";
        cfg.cc_position = "top_right";
        cfg.text_align = "left";
        cfg.max_lines = 3;
        break;
    case 5: // High Contrast (Accessibility)
        cfg.style = retrocc::SubStyle::Modern;
        cfg.font_scale = 1.20f;
        cfg.bg_opacity = 0.92f;
        cfg.banner_bg = "#000000";
        cfg.banner_border_top = "#FFFFFF";
        cfg.banner_border_bot = "#FFFFFF";
        cfg.border_thickness = 1.0f;
        cfg.border_roughness = 0.0f;
        cfg.banner_padding_x = 20.0f;
        cfg.banner_padding_y = 10.0f;
        cfg.banner_rounding = 4.0f;
        cfg.text_color = "#FFFFFF";
        cfg.cc_color = "#FFE066";
        cfg.source_color = "#D0D0D0";
        cfg.hud_color = "#FFE066";
        cfg.text_opacity = 1.0f;
        cfg.text_align = "center";
        break;
    }
}

std::string format_preset_ini(const retrocc::Config& c) {
    return std::format(
        "[Appearance]\n"
        "style                = {}\n"
        "font_scale           = {:.2f}\n"
        "gameplay_y           = {:.2f}\n"
        "movie_y              = {:.2f}\n"
        "text_align           = {}\n"
        "max_lines            = {}\n"
        "max_wrapped_lines    = {}\n"
        "slide_animation      = {}\n"
        "text_color           = {}\n"
        "cc_color             = {}\n"
        "source_color         = {}\n"
        "hud_color            = {}\n"
        "text_opacity         = {:.2f}\n"
        "text_weathering      = {}\n"
        "\n[Banner]\n"
        "bg_opacity           = {:.2f}\n"
        "bg_color             = {}\n"
        "border_top           = {}\n"
        "border_bottom        = {}\n"
        "glow                 = {:.2f}\n"
        "soft_edges           = {}\n"
        "border_thickness     = {:.1f}\n"
        "border_roughness     = {:.2f}\n"
        "padding_x            = {:.0f}\n"
        "padding_y            = {:.0f}\n"
        "wing_ratio           = {:.2f}\n"
        "rounding             = {:.0f}\n"
        "scanline_opacity     = {:.2f}\n"
        "\n[Subtitles]\n"
        "cc_position          = {}\n",
        c.style == retrocc::SubStyle::Retro ? "retro" : "modern",
        c.font_scale, c.gameplay_y, c.movie_y, c.text_align,
        c.max_lines, c.max_wrapped_lines, c.slide_animation ? 1 : 0,
        c.text_color, c.cc_color, c.source_color, c.hud_color,
        c.text_opacity, c.text_weathering ? 1 : 0,
        c.bg_opacity, c.banner_bg, c.banner_border_top, c.banner_border_bot,
        c.banner_glow, c.banner_soft_edges ? 1 : 0, c.border_thickness,
        c.border_roughness, c.banner_padding_x, c.banner_padding_y,
        c.banner_wing_ratio, c.banner_rounding, c.banner_scanline_opacity,
        c.cc_position);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hinst, HINSTANCE, LPWSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argc >= 2 && argv && argv[1]) {
        retrocc::set_game_dir(normalize_game_root(argv[1]));
    }
    if (argv) LocalFree(argv);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = hinst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"RetroCCPreviewWnd";
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"RetroCC Overlay Previewer",
                                WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1280, 720,
                                nullptr, nullptr, hinst, nullptr);
    if (!hwnd || !create_device_d3d(hwnd)) {
        cleanup_d3d();
        UnregisterClassW(wc.lpszClassName, hinst);
        CoUninitialize();
        return 1;
    }
    DragAcceptFiles(hwnd, TRUE);
    ShowWindow(hwnd, SW_SHOWDEFAULT);
    UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    {
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = 6.0f;
        st.FrameRounding = 4.0f;
        st.GrabRounding = 4.0f;
        st.PopupRounding = 4.0f;
        st.FramePadding = {8.0f, 4.0f};
        st.ItemSpacing = {8.0f, 5.0f};
        st.WindowPadding = {10.0f, 10.0f};
    }
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_device, g_ctx);

    retrocc::Dictionary dict;
    retrocc::SubtitleManager subs;
    retrocc::OverlayUI ui;

    auto reload_assets = [&]() {
        retrocc::refresh_pack_version();
        retrocc::init_config(retrocc::retrocc_dir() / "config.ini");
        const auto lang_dir = retrocc::retrocc_dir() / "lang" / retrocc::config().lang;
        std::error_code ec;
        if (std::filesystem::exists(lang_dir, ec)) {
            if (auto r = dict.load(lang_dir); !r) {
                retrocc::log("preview: dict load failed: {}", r.error());
            }
        }
    };
    reload_assets();
    ui.init_fonts(io, 720);

    static const ImWchar kPanelRanges[] = {
        0x0020, 0x00FF,
        0x0400, 0x052F,
        0x2010, 0x203A,
        0,
    };
    ImFont* panel_font = nullptr;
    {
        const auto segoe = retrocc::windows_fonts_dir() / "segoeui.ttf";
        std::error_code ec;
        if (std::filesystem::exists(segoe, ec)) {
            panel_font = io.Fonts->AddFontFromFileTTF(segoe.string().c_str(), 16.0f, nullptr, kPanelRanges);
        }
        if (panel_font) io.FontDefault = panel_font;
    }

    int bg_mode = 0;
    int preset_idx = 0;
    bool movie_mode = false;
    bool show_doc = false;
    bool loop_demo = false;
    bool show_panel = true;
    int burst_idx = 0;
    auto last_demo = std::chrono::steady_clock::now();

    auto push_sample = [&](int kind) {
        const bool ru = (retrocc::config().ui_lang == "ru");
        const auto hold_ttl = loop_demo ? std::chrono::seconds(6) : std::chrono::seconds(3600);
        if (kind == 0) {
            subs.push_line("NPC",
                           ru ? "Тише… кажется, я кого-то слышал у ворот."
                              : "Quiet... I think I heard someone by the gate.",
                           8, hold_ttl);
        } else if (kind == 1) {
            subs.push_line(ru ? "Старший стражник" : "Senior Guard",
                           ru ? "Если увидишь незнакомца в этом дворе, немедленно бей в колокол и зови остальных. Приказ сверху — никого не пропускать до самого рассвета."
                              : "If you spot a stranger in this courtyard, ring the alarm bell at once and call the others. Orders from above: let no one through until dawn.",
                           8, hold_ttl);
        } else if (kind == 2) {
            const char* spk_ru[] = {"Стражник", "Маг", "Горожанин", "Диктор", "NPC"};
            const char* txt_ru[] = {
                "Эй, кто здесь? Выходи на свет!",
                "Замок держится недолго. Уходи через сад.",
                "Опять эти тени на крышах…",
                "Внимание: комендантский час начался.",
                "Ну вот, опять показалось. Старею, наверное.",
            };
            const char* spk_en[] = {"Guard", "Mage", "Citizen", "Announcer", "NPC"};
            const char* txt_en[] = {
                "Hey, who's there? Step into the light!",
                "The lock won't hold long. Take the garden path.",
                "Those shadows on the rooftops again...",
                "Attention: curfew is now in effect.",
                "Must be hearing things again. Getting old, I guess.",
            };
            const int i = burst_idx++ % 5;
            subs.push_line(ru ? spk_ru[i] : spk_en[i], ru ? txt_ru[i] : txt_en[i], 8, hold_ttl);
        } else if (kind == 3) {
            subs.push_line("CC", ru ? "[Тяжёлая дверь скрипит]" : "[Heavy door creaks]", 1, hold_ttl);
        } else if (kind == 4) {
            subs.push_hud(ru ? "Подобран: Золотой кубок" : "Picked up: Golden Goblet");
        } else if (kind == 5) {
            subs.clear_gameplay_lines();
            subs.push_line(ru ? "Старший стражник" : "Senior Guard",
                           ru ? "Если увидишь незнакомца в этом дворе, немедленно бей в колокол и зови остальных. Приказ сверху — никого не пропускать до самого рассвета."
                              : "If you spot a stranger in this courtyard, ring the alarm bell at once and call the others. Orders from above: let no one through until dawn.",
                           8, hold_ttl);
            subs.push_line(ru ? "Маг" : "Mage",
                           ru ? "«Тень не должна коснуться алтаря» (Древний свиток)"
                              : "\"Let no shadow touch the altar\" (Ancient Scroll)",
                           6, hold_ttl);
            subs.push_line("CC", ru ? "[Тяжёлая дверь скрипит]" : "[Heavy door creaks]", 1, hold_ttl);
        } else if (kind == 6) {
            subs.clear_gameplay_lines();
            subs.push_line("NPC", ru ? "Да." : "Go!", 8, hold_ttl);
        } else if (kind == 7) {
            subs.clear_gameplay_lines();
            subs.push_line(
                ru ? "Оператор" : "Operator",
                ru ? "Внимание, связь почти пропадает, но мне нужно передать весь план целиком, пока патруль не вышел на северный мост. "
                     "Спускайся к старому доку за ангаром, там у причала осталась рабочая лодка без охраны, только держись в тени прожектора — вышку на холме недавно починили и оператор прочёсывает берег каждые десять секунд. "
                     "Как только пересечёшь пролив, найди вентиляционный люк слева от главного генератора, внутри будет терминал безопасности и резервный ключ от ворот. "
                     "Дальше пойдёт длинный бетонный коридор вдоль трубопровода: камеры там отключены, но пол местами залит водой и на входе дежурит пара наёмников с тепловизорами, так что обходи их по верхним мосткам. "
                     "В архиве на втором уровне заберёшь жёсткий диск с записями лаборатории, не трогай серверные стойки — они завязаны на автоматическую блокировку дверей. "
                     "Обратный выход лежит через грузовой лифт у восточной стены, код панели прежний, и если услышишь сирену, не вступай в перестрелку, сразу уходи в дренажный канал и жди моего сигнала на резервной частоте (Радио)"
                   : "Listen closely, the signal is breaking up and I need to give you the whole plan before the patrol reaches the north bridge. "
                     "Head down to the old dock behind the hangar where a working boat is tied up unguarded, just stay out of the searchlight — they repaired the hilltop tower and the operator sweeps the shore every ten seconds. "
                     "Once you cross the channel, find the vent hatch left of the main generator; inside there is a security terminal and the backup gate key. "
                     "Beyond that is a long concrete corridor running alongside the main pipeline: the cameras are dead, but the floor is flooded and two mercenaries with thermal scopes patrol the entrance, so take the upper catwalk around them. "
                     "In the second-level archive grab the hard drive with the lab recordings and leave the server racks alone — they are wired directly into the lockdown doors. "
                     "Your exit is the freight elevator by the east wall, same keypad code as before, and if the siren goes off do not get pinned down — drop straight into the drainage tunnel and wait for my signal on the backup channel (Radio)",
                8, hold_ttl);
        } else if (kind == 8) {
            subs.clear_gameplay_lines();
            subs.push_line(
                ru ? "Начальник караула восточного крыла башни" : "Chief Watchman of the East Wing Tower",
                ru ? "Проверка переноса при очень длинном имени говорящего."
                   : "Testing wrapping with an unusually long speaker name.",
                8, hold_ttl);
            subs.push_line(
                "NPC",
                "gamedata/missiontalk/training_pickup_alpha_09_radio_unbroken_token_test.wav",
                7, hold_ttl);
            subs.push_line(
                ru ? "Архив" : "Archive",
                ru ? "Первая строка до явного переноса.\nВторая строка с указанием источника в самом конце (Журнал караула)"
                   : "First line before explicit newline.\nSecond line with a quote source at the very end (Guard Log)",
                6, hold_ttl);
        } else if (kind == 9) {
            subs.clear_gameplay_lines();
            const char* spk = ru ? "Оператор" : "Operator";
            subs.push_line(spk, ru ? "Убирайся оттуда быстро." : "Get out of there fast.", 8, hold_ttl);
            subs.push_line(spk, ru ? "Времени мало, я помогу чем смогу." : "Not much time left — I'll help where I can.", 8, hold_ttl);
            subs.push_line(spk, ru ? "Выход ведёт прямо к причалу." : "The exit leads straight to the dock.", 8, hold_ttl);
            subs.push_line("CC", ru ? "[Помехи рации]" : "[Radio static]", 1, hold_ttl);
            subs.push_line(spk, ru ? "Слышишь меня? Ответь." : "Do you copy? Respond.", 8, hold_ttl);
        }
    };

    // Start with a rich multi-speaker showcase so wrapping, baseline, source, and [CC] are visible immediately.
    push_sample(5);

    std::vector<retrocc::SubtitleLine> sub_lines;
    std::vector<retrocc::HudLine> hud_lines;

    bool running = true;
    while (running) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) running = false;
        }
        if (!running) break;

        if (!g_pending_drop_path.empty()) {
            const std::filesystem::path dropped(g_pending_drop_path);
            g_pending_drop_path.clear();
            if (load_bg_image(dropped)) bg_mode = 3;
        }

        if (g_resize_pending && g_resize_w > 0 && g_resize_h > 0) {
            g_resize_pending = false;
            cleanup_rtv();
            g_swap->ResizeBuffers(0, g_resize_w, g_resize_h, DXGI_FORMAT_UNKNOWN, 0);
            create_rtv();
        }

        if (loop_demo) {
            const auto now = std::chrono::steady_clock::now();
            if (now - last_demo >= std::chrono::milliseconds(2200)) {
                last_demo = now;
                push_sample(2);
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        draw_background(bg_mode, io.DisplaySize.x, io.DisplaySize.y);

        if (show_panel) {
            if (panel_font) ImGui::PushFont(panel_font);
            ImGui::SetNextWindowPos({16.0f, 16.0f}, ImGuiCond_FirstUseEver);
            ImGui::SetNextWindowSize({350.0f, 0.0f}, ImGuiCond_FirstUseEver);
            if (ImGui::Begin("RetroCC Preview", &show_panel)) {
                auto& cfg = retrocc::mutable_config();
                const auto gd = retrocc::game_dir().u8string();
                ImGui::TextWrapped("Folder: %s", reinterpret_cast<const char*>(gd.c_str()));
                if (ImGui::Button("Choose Folder...")) {
                    if (auto dir = pick_folder(hwnd)) {
                        retrocc::set_game_dir(normalize_game_root(*dir));
                        reload_assets();
                        subs.push_hud("Loaded folder (restart preview if custom_font changed)");
                    }
                }
                ImGui::SameLine();
                if (ImGui::Button("Reload (F10)")) reload_assets();

                ImGui::SeparatorText("Style Templates");
                constexpr std::array<const char*, 6> kPresetNames{
                    "Default (Neutral)",
                    "Cinema Minimal (No Banner)",
                    "Retro Pixel (SVGA)",
                    "Forged Dark (Stealth)",
                    "Tactical HUD (Sci-Fi)",
                    "High Contrast (A11y)",
                };
                if (ImGui::Combo("Template", &preset_idx, kPresetNames.data(), static_cast<int>(kPresetNames.size()))) {
                    apply_preview_preset(preset_idx, cfg);
                    push_sample(5);
                }
                if (ImGui::Button("Apply Template")) {
                    apply_preview_preset(preset_idx, cfg);
                    push_sample(5);
                }
                ImGui::SameLine();
                if (ImGui::Button("Copy INI")) {
                    ImGui::SetClipboardText(format_preset_ini(cfg).c_str());
                    subs.push_hud("Copied [Appearance]/[Banner] INI to clipboard");
                }

                ImGui::SeparatorText("Formatting & Layout");
                {
                    const char* align_opts[] = {"center", "left"};
                    const char* align_labels[] = {"Center", "Left"};
                    int align_idx = (cfg.text_align == "left") ? 1 : 0;
                    if (ImGui::Combo("Text Align", &align_idx, align_labels, 2)) {
                        cfg.text_align = align_opts[align_idx];
                    }
                }
                ImGui::Checkbox("Show Speaker", &cfg.show_speaker);
                ImGui::SameLine();
                ImGui::Checkbox("Slide-In", &cfg.slide_animation);
                ImGui::SliderInt("Max Replicas", &cfg.max_lines, 1, 10);
                ImGui::SliderInt("Max Rows (0=all)", &cfg.max_wrapped_lines, 0, 20);
                ImGui::SliderFloat("Max Width", &cfg.banner_max_width, 0.50f, 1.60f, "%.2f");
                {
                    const char* cc_opts[] = {"inline", "top_center", "top_left", "top_right"};
                    const char* cc_labels[] = {"Bottom (inline)", "Top Center", "Top Left", "Top Right"};
                    int cc_idx = 0;
                    for (int i = 0; i < 4; ++i) {
                        if (cfg.cc_position == cc_opts[i]) {
                            cc_idx = i;
                            break;
                        }
                    }
                    if (ImGui::Combo("[CC] Position", &cc_idx, cc_labels, 4)) {
                        cfg.cc_position = cc_opts[cc_idx];
                    }
                }

                ImGui::SeparatorText("Background");
                const char* bg_labels[] = {"Dark", "Bright", "Grid", "Screenshot"};
                ImGui::Combo("Scene", &bg_mode, bg_labels, 4);
                if (ImGui::Button("Load Screenshot...")) {
                    if (auto img = pick_image_file(hwnd)) {
                        if (load_bg_image(*img)) bg_mode = 3;
                    }
                }
                ImGui::SameLine();
                ImGui::TextDisabled("(or drop PNG/JPG)");

                ImGui::SeparatorText("Test Lines");
                if (ImGui::Button("Showcase")) push_sample(5);
                ImGui::SameLine();
                if (ImGui::Button("Short")) push_sample(0);
                ImGui::SameLine();
                if (ImGui::Button("Long Wrap")) push_sample(1);
                ImGui::SameLine();
                if (ImGui::Button("+1")) push_sample(2);

                if (ImGui::Button("[CC]")) push_sample(3);
                ImGui::SameLine();
                if (ImGui::Button("HUD Toast")) push_sample(4);
                ImGui::SameLine();
                if (ImGui::Button("Clear")) subs.clear_gameplay_lines();

                if (ImGui::Button("Tiny")) push_sample(6);
                ImGui::SameLine();
                if (ImGui::Button("Ultra Long")) push_sample(7);
                ImGui::SameLine();
                if (ImGui::Button("Edge")) push_sample(8);
                ImGui::SameLine();
                if (ImGui::Button("Monologue")) push_sample(9);

                ImGui::Checkbox("Movie Mode (movie_y)", &movie_mode);
                ImGui::SameLine();
                ImGui::Checkbox("Doc", &show_doc);
                ImGui::Checkbox("Loop Demo Lines", &loop_demo);
                ImGui::Spacing();
                ImGui::TextDisabled("F8: Full Settings  |  F10: Reload INI");
            }
            ImGui::End();
            if (panel_font) ImGui::PopFont();
        }

        subs.active_lines(sub_lines);
        subs.active_hud(hud_lines);
        retrocc::SubtitleSnapshot snap{.movie_mode = movie_mode, .lines = sub_lines};
        std::optional<retrocc::DocCard> doc;
        if (show_doc) {
            const bool ru = (retrocc::config().ui_lang == "ru");
            doc = retrocc::DocCard{
                .title = ru ? "Записка караульного" : "Watchman's Note",
                .body = ru ? "Ключ от восточного крыла спрятан под лестницей. Не оставляйте факел без присмотра."
                           : "The key to the east wing is hidden beneath the stairs. Do not leave the torch unattended.",
                .alpha = 1.0f,
            };
        }
        ui.render_frame(snap, hud_lines, doc, &subs, &dict, reload_assets);

        ImGui::Render();
        const float clear[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    cleanup_d3d();
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, hinst);
    CoUninitialize();
    return 0;
}
