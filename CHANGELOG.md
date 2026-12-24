# RetroCC Changelog

## v1.3.1 — 2026-12-24
- **Simplified build workflow (`CMakePresets.json` & `build.bat`):**
  - Added `CMakePresets.json` (`x64`, `x86`, `x64-msvc`, `x86-msvc` configure/build/test presets) and one-command Windows `build.bat <preset> [profile] [render]`, plus a single-line `winget` toolchain setup command in docs.
- **Unified modding CLI/TUI (`tools/dict_tool.py` + `tools/lib/`):**
  - Consolidated `align_srt.py`, `fingerprint_audio.py`, `validate_tsv.py`, and `package_release.py` into modular `tools/lib/{srt_align,audio_fp,tsv_validate,packager}.py` exposed as `dict_tool.py` subcommands (`align`, `fingerprint`, `check`, `package`) and TUI menu items, keeping `tools/check_isolation.py` as a standalone CI guard.
- **Documentation overhaul (Diátaxis layout):**
  - Split `README.md` (EN) and `README.ru.md` (RU), moved built-in games list and player install/troubleshooting into `docs/{en,ru}/GAMES.md`, and moved full CMake build instructions into `docs/{en,ru}/PORTING.md`.
  - Added `docs/{en,ru}/QUICKSTART.md` (10-minute Zero-C++ tutorial) and `docs/{en,ru}/TOOLS.md` (complete CLI/TUI, ASR, `.srt`, fingerprinting, and `scripts/` reference).
  - Extracted compact `docs/{en,ru}/REFERENCE.md` (runtime layout, TSV/`.srt` schemas, TTL math, priorities, cooldowns, glyph ranges, `[Profile]` keys), added `CONTRIBUTING.md` and `.github/workflows/ci.yml`, and added a Linux/Proton `WINEDLLOVERRIDES` note in `GAMES.md`.
  - Reorganized agent context docs under `docs/agents/` (`ARCHITECTURE_RULES.md`, `CODE_MAP.md`), added self-documenting comments to `games/_template/`, and updated `tools/requirements.txt`.
- **Tooling, UI & CI hardening:**
  - Fixed `pe_probe.py` to scan DLLs in common subdirectories (`bin`, `system`, `win32`, `x64`, `x86`, `engine`) and output `PROXY <stem>` without `_dll` in `Hint:`.
  - Fixed `packager.py` to remove obsolete `build_<arch>_<game>` paths and fail loudly if both `build_x64` and `build_x86` (or multiple DLLs) exist without `--dll`.
  - Expanded EN/RU hallucination substring filtering in `dict_tool.py`, added `prompt`/`device`/`batch_size`/`min_speech_sec` prompts in TUI `build`, and switched `check_isolation.py` to dynamic `games/*/` discovery.
  - Added `tests/test_tools.py` (stdlib `unittest`), upfront `git`/`clang++` checks in `build.bat`, `U+25BA`/`U+25C4` arrows in `kGlyphRanges` (`overlay_ui.cpp`), and fixed `log_unmatched_crc` comment in `config.cpp`.
  - Fixed MSVC builds (`#include <string>` in `overlay_internal.hpp`, `#if __has_include(<d3d8.h>)` guard in `dx8_backend.cpp`, global static `CMAKE_MSVC_RUNTIME_LIBRARY` in `CMakeLists.txt`).
  - Narrowed `.asi` archive detection in `pe_probe.py` to `mss/` subfolders, and switched `packager.py` to generate a clean plain-text `retrocc/README.txt` stub instead of copying repo docs.
  - Armed fast `vk::install()` / `gl::install()` hooks before DX11/DX9/DX8 dummy device creation in `auto_backend.cpp` to avoid Vulkan init races, and indexed bare stems alongside full paths in `Dictionary::load()` (`sounds_by_name_`).
  - Skipped emitting `MediaEvent::Open` in `MovieSubsSensor` when no matching `.srt` exists (prevents background menu loops from clearing active cutscene subtitles), and added reusable `src/backends/hooks/rtti_utils.hpp`.
- **UI polish, input isolation & standalone previewer:**
  - Added `max_lines` (`1..10`, separate 4-line top `[CC]` bucket), `max_wrapped_lines` (`0..20`, strict truncation with `…`), `text_align` (`center` | `left`), inline wrap under speaker label with balanced line breaks (`wrap_text_balanced`), `ImFontBaked::Ascent` baseline alignment, smooth banner height scaling, and shared ease-out animation helper (`compute_subtitle_anim` in `util.hpp`).
  - Kept `source_color` on wrapped `(Source)` citations, disabled 2×2 oversampling on large Modern fonts (`>= 24 px`) with `PixelSnapH = true`, raised font caps (`128 px` subtitles / `96 px` HUD & doc), and rounded Modern text coordinates to integer pixels to eliminate high-resolution blur.
  - Extended `input_capture.cpp` with `GetRawInputBuffer` (explicit `sizeof(std::uintptr_t)` alignment), `GetCursorInfo`, `GetPhysicalCursorPos`, and `GetKeyboardState` hooks, key blocking while `F8` is open, and live `overlay_cursor` reload.
  - Added standalone Win32+DX11 appearance previewer `tools/previewer/main.cpp` (`-DRETROCC_BUILD_PREVIEW=ON`, `retrocc_preview.exe`) with `Showcase` sample, drag-and-drop background screenshots, 6 built-in style templates, quick layout controls, and `Copy INI`.
- **Audio & media refinements:**
  - Faded only matching `source_id` on new lines when distinct non-zero `source_id` handles are supplied (falling back to same speaker otherwise), preserved story dialogue (`priority >= 7`) from `max_distance` culling, and added `[Audio] distance_fade` (`1.0` → `0.35` between `0.5 * max_distance` and `max_distance` for `priority < 7`).
  - Added `ignore_prefixes` in `MovieSubsSensor` and `[Profile] movie_ignore` in `generic_profile.cpp`, plus a 20 MB DLL import-scan size guard in `tools/lib/pe_probe.py`.

## v1.3.0 — 2026-12-14
- **Zero-C++ game profiles & `profile.ini`:**
  - Added `src/backends/proxy/generic_profile.cpp` and converted `games/_template/` to a Zero-C++ skeleton (`CMakeLists.txt` without `SOURCES` + `[Profile]` manifest in `assets/retrocc/profile.ini`).
  - Consolidated `preset.ini` → `profile.ini` across core config, game assets, tests, and docs (keeping legacy `preset.ini` as automatic fallback) and renamed `F8` custom reset buttons to `Reset to Game Profile` / `Reset to Default`.
  - Added `WaveOutSensor` (`winmm.dll`) and implemented `ISensor::shutdown()` / `render::shutdown()` across all sensors and render backends.
- **UI, diagnostics & `Manhunt` video subtitles:**
  - Streamlined `F8` settings labels (HL2 style), freed `F9`, and added match-source (`CRC`/`ID`/`RES`/`FP`) reporting in the `Audio Log` tab.
  - Added `tools/align_srt.py` for `.srt` timing normalization/VAD snapping and hybrid `binkw32` (`_BinkOpen`/`_BinkDoFrame@4`/`_BinkClose`) native video + `RetroCC` gameplay subtitle switching in `Manhunt`.
- **Engine hardening (4 audit packages):**
  - **Core & UI (`a413708`):** fixed heap UAF in `banner_renderer.cpp` weathered text, saved `config.ini` before `F8` language reload, switched float/double parsing to locale-independent `std::from_chars` (with `std::locale::classic()` on write), added `std::error_code` to `std::filesystem::exists()`, made `save_config()` return `bool` with HUD error feedback, fixed `Dictionary::sound_count()`, cleared `DocManager` on missing file, returned `pack_version()` by value, and handled whitespace-only `.srt` separators.
  - **Hooks & Loader Lock (`a021b78`):** added `src/backends/hooks/hook_utils.hpp` (`install_inline_hook`: `StartDisabled` → assign → `.enable()`) across all sensors, renderers, and `input_capture`; moved static `InlineHook`s in `input_capture`, `waveout`, and `manhunt` to `*new` allocations; removed `join()` and `profile.ini` file I/O from `DllMain`; switched sensor `EventBus*` to `std::atomic`; guarded `MovieSubsSensor` against non-ANSI path exceptions; verified `PAGE_READWRITE` in `Manhunt`'s `NativeSubsSensor`.
  - **Render backends (`d63144e`):** set `ImGui::SetCurrentContext` inside `run_dx_reset()` and on device change; added `AddRef()`/`Release()` and backbuffer/sub-pixel viewport clamping in `DX8`; preserved all 8 MRT slots, filtered `DXGI_PRESENT_TEST`, and lazily recovered RTV in `DX11`; avoided `ImGui_ImplOpenGL3_Shutdown()` on wrong/null `HGLRC` in `GL`; fixed Vulkan graphics queue selection, device recreation, direct ICD hooks, `LOAD_OP_LOAD` subpass barrier, and unlocked `vkQueuePresentKHR`.
  - **DirectSound & Input (`4b74716`):** fixed `IDirectSound3DListener` COM UAF in `hk_DsRelease`, merged wrap-around ring buffers for fingerprinting, made `g_orig_wndproc` atomic, fixed `HRAWINPUT` handle-reuse deduplication, and improved `DI8` mouse device classification/cache.
- **Documentation:** added `docs/BEST_PRACTICES.md`, simplified `README.md` / `docs/PORTING.md`, and synced `docs/RETROSPECTIVE.md` and `agents/CODE_MAP.md`.

## v1.2.1 — 2026-12-11
- **Vulkan fix:** broke self-deadlock between `hk_CreateSwapchainKHR` and `hk_GetDeviceProcAddr`.
- **`preset.ini` layering & profile boilerplate reduction:**
  - Added `<game_dir>/retrocc/preset.ini` base-preset loading in `config.cpp` before `config.ini` (with `F10` reload support) and covered it in `core_tests`.
  - Embedded `RETROCC_VERSION` into `retrocc_core` (`engine_version()`) and displayed `RetroCC v<engine> | Pack v<pack>` in the `F8` settings window title.
  - Added `SubtitleManager::set_fallback_resolver(...)`, `backends::render::install_host(...)`, and `OpenALSensor::Options::prefer_game_local_or_wrap`, streamlining all `games/*/game_profile.cpp`.
- **Architecture docs (`GEMINI.md`):** enforced `build_x64/` & `build_x86/` build directories and updated the repository contract.

## v1.2.0 — 2026-12-11
- **Engine restructuring (`src/` layout & layer decoupling):**
  - Consolidated the engine under `src/` (`src/core/` with `retrocc/`, `runtime/`, `subs/`, `ui/` and `src/backends/` with `input/`, `proxy/`, `render/`, `hooks/`), moved legacy game-specific scripts out to `scripts/thief_gold/`, and made `EventBus` header-only (`std::deque`).
  - Decoupled `src/core/` from `SafetyHook` and `Zydis` via a platform-free `input_capture::Backend` bridge registered by `src/backends/input/` (`retrocc_input`), so `retrocc_core` and `retrocc_core_tests` link without hooking dependencies.
  - Unified `src/backends/render/CMakeLists.txt` (skipping unused `Vulkan-Module` C++20 compilation) and introduced `retrocc_add_game_dll(...)` in `src/backends/CMakeLists.txt`, reducing each game's `CMakeLists.txt` to a compact declaration.
- **New DX8 backend, `MilesSensor`, and `Manhunt` profile:**
  - Added custom `IDirect3DDevice8` overlay backend (`src/backends/render/dx8/`) with cached `StateBlock` per device and `std::atomic<bool> disabled` across backends, plus shared `render::run_imgui_frame(...)` in `render_utils.hpp`.
  - Added `MilesSensor` (`mss32.dll`, `src/backends/hooks/miles/`) and shared `src/backends/hooks/audio_common.hpp` (`PcmDigest`, `compute_spatial_pan`).
  - Added `games/manhunt/` (`manhunt.exe`, `version.dll`, `DX8`, `MilesSensor`, `.bik` cutscenes, native box mute, weathered text).
- **Core optimizations & runtime data:**
  - Rewrote `config.cpp` with a declarative `kFields` descriptor table and fixed `text_weathering` INI persistence/round-trip.
  - Deduplicated `SoundEntry` storage in `Dictionary` (single `entries_` vector indexed by `std::size_t`), simplified `banner_renderer.cpp` hex color caching (`CachedColor`), and added `ProfileHost::run_dll_main(...)`.
- **Modder tooling (`tools/dict_tool.py` & `tools/lib/`):**
  - Added all-in-one CLI/TUI `tools/dict_tool.py` (`init`, `build`, `check --fix`, `probe`, interactive RU/EN TUI, Whisper/external ASR/HTTP ASR support) with modular `tools/lib/{pe_probe,tui}.py`, and updated `docs/PORTING.en.md` and `CODE_MAP.md`.

## v1.1.6 — 2026-12-06
- **Core hardening (audit fixes):**
  - `SubtitleManager`: added monotonic `play_seq` per entry and updated `source_id` when replaying `priority >= 8` / `Announcer` lines to prevent stale `Stop` events from cutting new lines; moved same-speaker/dialogue-focus fade-out before `kMaxLines` eviction.
  - `fingerprint.cpp`: scaled Goertzel window (`frame_len = max(16, out_len / 4)`) for short clips (`64 <= out_len < 256` samples) so bits `0..59` remain discriminative.
  - `config.cpp`, `dictionary.cpp`, `doc_manager.cpp`, `profile_host.cpp`: rejected `NaN`/`Inf` in `parse_float`/`parse_double`, opened `.tsv` files in binary mode with UTF-8 BOM stripping, preserved loaded dictionaries/docs on failed `F10` reload, limited legacy preset capture to first `init_config()`, and auto-activated `"game"` theme on `mark_game_banner_hook(true)` when `theme_mode` was not explicitly set.
  - `EventBus` & `OverlayUI`: capped `EventBus::queue_` at `4096` events while preserving capacity across `drain()`, passed `WM_SYSKEYDOWN`/`WM_SYSKEYUP`/`WM_SYSCHAR` through `hk_WndProc` so `Alt+Tab`/`Alt+F4` work while `F8` is open, and rounded top `[CC]` box dimensions (`box_w`/`box_h`).
  - `InputCapture` (`core/src/input_capture.{hpp,cpp}`, `input_capture_logic.hpp`): consolidated F8 mouse isolation into a dedicated module with atomic capture state, `ShowCursor`/`GetAsyncKeyState`/`GetKeyState` hooks, Raw Input wheel forwarding, one-shot post-release DirectInput8 flush, `auto`/`system`/`software` cursor modes, `[Input]` config keys (`overlay_cursor`, `restore_cursor_pos`, `block_game_mouse_buttons`) + `mouse_debug_log`, optional `OverlayHooks::on_input_capture`, and `core_tests` unit coverage.
  - `SrtPlayer`, `Dictionary`, `ProfileHost`: validated non-negative digits and `mm < 60 && ss < 60` in `.srt` timestamps, raised speaker prefix limit to 80 bytes for Cyrillic names, guarded `uint64_t` duration multiplication in `find_sound_by_fingerprint`, and cleared gameplay lines on `MediaEvent::Open` only when `srt.is_active()`.
- **Backend hardening (audit fixes):**
  - `DirectSoundSensor`: retained `IDirectSound3DListener` reference safely across `hk_Play` / `hk_DsRelease` to eliminate UAF.
  - Proxy DLLs (`proxy_common.hpp`, `winmm_dll`, `version_dll`): guarded `GetSystemDirectoryW` truncation/failure (`n == 0 || n >= sys.size()`) and null export pointers before forwarding.
  - Render backends (`render_backend.hpp`, `vulkan`, `dx11`, `dx9`, `gl`): packed `Api` + timestamp into a single atomic `uint64_t` lease, skipped `0x0` Vulkan swapchain setup on minimize and locked `hook_once` with `s.mtx` plus case-insensitive `vulkan-1.dll` matching, reinitialized `dx11` on `IDXGISwapChain` change (and cleaned up partial init failures), made `dx9` `disabled` atomic, and reinitialized `gl` on `HGLRC` context change.
  - Audio/Media hooks (`xaudio2`, `openal`, `media`): hooked `DestroyVoice`/`Stop`/`FlushSourceBuffers` in `XAudio2Sensor` and skipped fingerprinting on streaming chunks, checked `alIsBuffer` after `alDeleteBuffers` in `OpenALSensor`, and reset `movie_opened` when `open_handles` empties in `MovieSubsSensor`.

## v1.1.5 — 2026-12-05
- **Three-theme architecture (`Game` / `Default` / `Custom`) & `F9` removal:** added `theme_mode`, `custom_use_game_hooks`, immutable `default_config()` vs. `ProfileHost::mutable_game_preset()` / `game_preset_config()`, `Copy from Game` / `Copy from Default`, and automatic transition to `custom` on manual visual edits in `F8` without overwriting functional settings (`lang`, `max_audio_distance`, `log_unmatched_crc`); moved `Retro Pixelation` (`style = retro/modern`) exclusively into `F8` and freed `F9`.
- **Clean `default_rcc` closed rounded banner:** updated `default_rcc` defaults to a borderless closed rounded `modern` box (`#101214` at `0.68` opacity, `6.0` px rounding, `16x9` px padding, `border_thickness = 0.0f`, warm-white `#F2EDE4` text, `#B8BCC4` `[CC]` at `0.96` opacity), added `Border Width` (`0.0..4.0`) in `F8`, and added `tools/check_isolation.py` to enforce zero cross-game leakage.

## v1.1.4 — 2026-12-05
- **Complete core/template isolation:** removed the remaining `config().profile == "manhunt"` branch from `core/src/banner_renderer.cpp` and initialized `cfg.profile` explicitly in `games/_template/game_profile.cpp` so new game profiles start purely from `default_rcc` without cross-game dependencies.

## v1.1.3 — 2026-12-05
- **Decoupled `core/` overlay theming & geometry:** extracted `text_color`, `cc_color`, `source_color`, `hud_color`, `text_opacity` (`0.10..1.00`), `banner_padding_x`, `banner_padding_y`, `banner_wing_ratio`, `banner_rounding`, and `banner_scanline_opacity` into `Config` (`default_rcc` neutral defaults) with `config.ini` persistence, `F8` color pickers / sliders, and live preview banner updates; removed game-specific constants from `core/` and moved signature palettes into `games/blood_fs/` and `games/thief_gold/`.
- **Extended `config.ini` round-trip tests:** added serialization/parsing assertions for all new color, opacity, and banner geometry fields in `retrocc_core_tests`.

## v1.1.2 — 2026-12-05
- **Perceptual audio fingerprinting:** added a 64-bit Goertzel-band audio fingerprint (`fingerprint.hpp/.cpp`), two-level `Dictionary::find_sound()` fallback (`CRC32` → `sfx_id` → `resource_name` → Hamming `audio_fp`), optional 9th `fingerprint` column / `fingerprints.tsv` sidecar, `tools/fingerprint_audio.py`, and integration across `OpenALSensor`, `DirectSoundSensor`, and `XAudio2Sensor`.
- **`DirectSoundSensor` upgrades:** added `IDirectSound::DuplicateSoundBuffer` tracking, 3D `IDirectSound3DBuffer`/`Listener` positioning, `GetVolume`/`GetPan` 2D fallback for software 3D mixers, and skipping streaming loops in `hk_Unlock`.
- **`OverlayHooks` & theming guides:** added `on_draw_banner` / `on_draw_doc` hooks in `OverlayUI` for custom per-game visuals and added `docs/THEMING.md` / `docs/THEMING.en.md`.
- **`F8` settings overlay polish:** intercepted mouse/keyboard/Raw Input in `hk_WndProc` so game input is unaffected while `F8` is open, enabled keyboard navigation, added a live test subtitle preview banner, replaced wide sliders with compact slider + keyboard input pairs, and removed game-specific strings.
- **Documentation & quality checklist:** synced `PORTING.md` / `PORTING.en.md` / `CODE_MAP.md` and added the pre-release subtitle & SFX pack quality checklist.

## v1.1.1 — 2026-12-03
- **Forged border caching & `overlay_ui` split:** cached rough border segments in `banner_renderer.cpp`, split `overlay_ui.cpp` into `banner_renderer.cpp` / `settings_menu.cpp` / `overlay_ui.cpp`, added automatic `hk_WndProc` reattachment on `HWND` change, and baked Modern fonts with `1.35x` scale headroom.
- **DirectSound buffer cleanup:** hooked `IDirectSoundBuffer::Release` in `DirectSoundSensor` to evict freed buffers from `buffer_crc` and prevent stale `Stop` events.
- **Expanded unit tests:** added `util.hpp`, `DocManager`, `text_en` fallback, and `config.ini` round-trip coverage to `retrocc_core_tests`.

## v1.1.0 — 2026-12-03
- **Neutral `default_rcc` preset & forged border styling:** standardized neutral engine banner defaults (`default_rcc`), added `border_thickness` and `border_roughness` (value-noise uneven border without glow), and added `cc_position` (`inline` | `top_center` | `top_left` | `top_right`).
- **Redesigned `F8` settings menu:** split into 3 tabs (`Subtitles` / `Appearance` / `Debug & CRC32`) with a pinned footer, `ui_lang` EN/RU switcher, 16px UI font, and an expanded 120-entry CRC32 log (`HIT`/`MISS` filter, zero-alloc search, `ImGuiListClipper`, `Clear`, tooltip).
- **Shared `ProfileHost` & engine cleanup:** extracted common game-profile loop, sensor polling, event dispatch, and reusable frame buffers into `ProfileHost` (`core/`); added `text_en` fallback in `Dictionary::load()`, `alDeleteBuffers` cleanup in `OpenALSensor`, 64-bit `source_id` in `DirectSoundSensor`, `GetWindowsDirectoryW` font lookup, and `dx9` `hk_Reset` mutex protection.
- **Hot-path optimizations:** fast `.ogv`/`.avi` suffix pre-check in `CreateFileW/A` hooks, zero-allocation `Dictionary` `string_view` lookups, cached `BannerPalette` hex parsing, and integer-hash noise for banner borders.

## v1.0.3 — 2026-12-02
- **Runtime GAPI switching & Vulkan fix:** replaced the permanent one-shot render API lock with a 400 ms idle lease and explicit Vulkan swapchain claim, isolated `ImGuiContext` per render backend (`DX11` / `DX9` / `OpenGL` / `Vulkan`), and ensured Vulkan submits overlay command buffers to the graphics queue.
- **Ambient looping speech cooldown (`P4`):** added a 30-second cooldown tier for `priority == 4` (looping NPCs, barkers, radios, PA announcements) and fixed cooldown cache retention for intervals over 20 s.
- **Separate subtitle pack versioning:** added `retrocc/PACK_VERSION` support and `--dll` / `--pack-version` flags to `tools/package_release.py` so game translation packs version independently from the RetroCC engine.

## v1.0.2 — 2026-11-30
- **Neutral engine defaults:** standardized default `config.ini` values (`lang = en`, `max_audio_distance = 0.0`, `enable_enemies = 1`), resolved speaker names and colors purely from `speakers.tsv`, made enemy/CC cooldowns strictly priority-driven, and added English `Voice` / `Announcer` fallback prefixes in `SrtPlayer`.
- **x86 & x64 build support:** lifted the 64-bit-only CMake guard, changed the default `RETROCC_GAME` target to `_template`, and made `--game-name` required in `tools/package_release.py`.
- **Porting reference:** added `CODE_MAP.md` for AI-assisted and developer porting to new games, and synced English/Russian `README` and porting docs.

## v1.0.1 — 2026-11-29
- **sRGB & third-party overlay isolation:** prevented double-gamma in DX11 and OpenGL, and preserved DX11 render target / depth state for compatibility with Steam, Discord, and RTSS overlays.
- **OpenGL & Vulkan stability:** ensured crisp pixel-font sampling and `Alt+Enter` window reattachment in OpenGL; fixed Vulkan swapchain resize handling and removed per-frame allocation overhead.
- **State-change auto-clear:** OpenAL playback interruptions (Quick Load, death, menu return) now smoothly fade out active subtitles (`clear_on_audio_stop = 1`).
- **`F8` menu performance:** eliminated per-frame disk scans when listing available languages.

## v1.0.0 — 2026-11-29
Initial public release of the **RetroCC** modular C++23 subtitle and closed-caption overlay engine.

- **Auto-detect multi-render (`RETROCC_RENDER=auto`):** single proxy DLL supporting **DirectX 11**, **DirectX 9**, **OpenGL 3.2+**, and **Vulkan**, with runtime switching between `retro` (crisp pixel SVGA) and `modern` (smooth HD) styles via `F9`.
- **Audio & media sensors:** built-in **OpenAL** (`OpenAL32` / `soft_oal` / `wrap_oal`), **DirectSound** (with wrap-around ring-buffer hashing), and **XAudio2** (`2.7`–`2.9`) sensors, plus `.srt` cutscene playback with audio sync and optional HUD/document overlays.
- **Flexible sound matching & Closed Captions:** lookup chain `CRC32` → `sfx_id` → `resource_name`, priority-based queue with anti-spam cooldowns, 3D distance cutoff, and directional `[CC]` indicators (`◄` / `►`).
- **Modder & porting toolkit:** data-driven `subtitles.tsv` and `speakers.tsv`, in-game `F8` settings, language switcher, and live `CRC32 Log`, `F10` hot-reload, proxy DLL templates (`version.dll`, `dinput8.dll`, `winmm.dll`), `_template` game profile, `tools/validate_tsv.py`, `tools/package_release.py`, CTest unit tests, and English/Russian documentation.
