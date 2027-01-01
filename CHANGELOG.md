# RetroCC Changelog

## v1.5.0 — 2027-01-01
- **Core & Timing:** added `SubtitleLayer` (`dialogue`/`radio`/`bark_tactical`/`bark_taunt`/`effort`/`ambient`/`sfx`) with optional `layer`/`cooldown_group` TSV columns, `PlaybackClock` (`AudioEvent`/`MediaEvent` `Pause`/`Resume`/`Position` + `playback_ms`), stricter dialogue focus across `entries_` & `cue_tracks_`, bark cap (`2`), dynamic auto-paging fallback, and `cues/` startup diagnostics (orphan/non-canonical warnings).
- **UI & Rendering:** added speaker memory/continuity, faux bold/italic text styles, and `offscreen` flag in `SubtitleLine` / `banner_renderer` / `overlay_ui`.
- **Audio Backends:** added pause/resume/position cursor tracking and listener-relative 3D fixes across `CrySound`, `DirectSound`, `Miles`, `OpenAL`, and `WaveOut` sensors.
- **Tooling & Tests:** strengthened `dict_tool.py check` (`--audio-src`, canonical `0x<8 hex>.srt`, orphan/overlap/non-monotonic/slow/long cue checks, substring splices, multi-speaker heuristic, translation ratio, speaker conflict), `cues --max-cue-sec 8.0`, `--min-dur 9.0`, and expanded C++/Python tests (`20/20`).

## v1.4.0 — 2026-12-27
- **UI & Input:** redesigned `F8` settings menu with display scaling and content-sized controls, added Source-style `[Banner] max_width`, consecutive same-speaker label deduplication, `Tiny`/`Ultra Long`/`Edge`/`Monologue` previewer tests, async key fallback when `WM_CHAR` is missing, and fixed inline `[CC]` eviction under `max_wrapped_lines`.
- **Audio & Subtitles:** added FMOD 3 / `CrySoundSensor` (3D distance/pan, atomic callbacks), multi-cue sidecar `.srt` support with `0x<crc32>.srt`-first lookup, `utf8_path()` for Cyrillic sidecar paths, dialogue focus & cooldown for sidecar tracks, `tail_ms`-free focus end (`speech_end`), and opt-in `cue:` / `sub: dropped (focus)` diagnostics under `log_unmatched_crc`.
- **Tooling & CI:** added font TTF/OTF `cmap` probing (`pe_probe`), `dict_tool.py cues --timestamps`, `--sync-cues`, `--fix-priorities`, `--glossary`, scream/loop clamping, `Long clips` summary, and `GIT_DEFAULT_HASH=sha256` for GitHub Actions.
- **Hardening:** added Vulkan 24-ptr check & null guards, DX8 `CreateStateBlock` guard, `WaveOut`/`XAudio2` `4 MB` CRC cap, `winmm` missing-export `MMSYSERR_ERROR`, `MovieSubs` focus/Alt-Tab guard, and `input_capture` key seeding / RU-only `VK_OEM_2`.

## v1.3.1 — 2026-12-24
- **Build & CI:** added `CMakePresets.json`, `build.bat`, `.github/workflows/ci.yml`, `tests/test_tools.py`, and fixed MSVC builds (`<d3d8.h>` guard, static CRT).
- **Tooling:** merged modding helpers into `tools/dict_tool.py` (`tools/lib/`), narrowed `.asi` probe to `mss/` (20 MB DLL guard), generated plain-text `retrocc/README.txt` on package, and added dynamic isolation checks.
- **Docs:** reorganized into EN/RU Diátaxis layout (`GAMES`, `QUICKSTART`, `PORTING`, `TOOLS`, `THEMING`, `REFERENCE`), `CONTRIBUTING.md`, and `docs/agents/`.
- **UI & Previewer:** added `max_lines`, `max_wrapped_lines` (`…` truncation), `text_align`, balanced inline wrapping, ease-out animations, high-res font sharpness fix (no 2×2 oversampling ≥ 24 px, pixel-snapped coords, 128/96 px caps), and standalone `retrocc_preview.exe` (`-DRETROCC_BUILD_PREVIEW=ON`).
- **Input, Audio & Media:** expanded `F8` input isolation hooks, live `overlay_cursor`, `source_id`-aware fade, `distance_fade`, `max_distance` P7 exemption, `movie_ignore`, missing-`.srt` skip, `vk`/`gl`-first hook order, stem indexing, and `rtti_utils.hpp`.

## v1.3.0 — 2026-12-14
- **Zero-C++ profiles:** added `generic_profile.cpp`, Zero-C++ `games/_template/`, `preset.ini` → `profile.ini` (with fallback), `WaveOutSensor`, and full `shutdown()` teardown.
- **Diagnostics & media:** streamlined `F8` labels (freed `F9`), added `CRC`/`ID`/`RES`/`FP` match tags, `align_srt.py`, and `Manhunt` native/RetroCC video subtitle switching.
- **Hardening:** 4 audit passes fixing `banner_renderer` UAF, locale-safe config I/O, Loader Lock safety (`hook_utils.hpp`), DX8/DX11/GL/Vulkan stability, `DirectSound` COM UAF, and `Raw Input` / `DI8` handling.

## v1.2.1 — 2026-12-11
- Fixed Vulkan swapchain/`GetDeviceProcAddr` self-deadlock.
- Added `preset.ini` layering, embedded `RETROCC_VERSION` (`F8` title), `set_fallback_resolver(...)`, and `render::install_host(...)`.

## v1.2.0 — 2026-12-11
- Restructured engine into `src/core/` and `src/backends/` (decoupled core from `SafetyHook`/`Zydis`, unified render CMake, `retrocc_add_game_dll`).
- Added DX8 backend, `MilesSensor` (`mss32.dll`), `games/manhunt/`, declarative `config.cpp`, `ProfileHost::run_dll_main(...)`, and initial `tools/dict_tool.py` CLI/TUI.

## v1.1.6 — 2026-12-06
- **Core:** added `play_seq` stop guards, short-clip Goertzel windowing, BOM/NaN validation, `EventBus` cap, `Alt+Tab` passthrough, and dedicated `InputCapture` module (`overlay_cursor`, `restore_cursor_pos`, `block_game_mouse_buttons`).
- **Backends:** fixed `DirectSound` listener UAF, proxy `GetSystemDirectoryW` guards, atomic render lease, Vulkan minimize/case-insensitive matching, DX11/GL context reinit, and `XAudio2`/`OpenAL`/`MovieSubs` cleanup.

## v1.1.5 — 2026-12-05
- Added 3-theme model (`Game` / `Default` / `Custom`), clean rounded `default_rcc` banner, `Border Width`, `tools/check_isolation.py`, and moved `retro`/`modern` switch to `F8`.

## v1.1.4 — 2026-12-05
- Removed remaining game-specific branch from `banner_renderer.cpp` for full core/template isolation.

## v1.1.3 — 2026-12-05
- Moved colors, opacity, and banner geometry into neutral `Config` defaults with `F8` controls and round-trip tests.

## v1.1.2 — 2026-12-05
- Added 64-bit Goertzel audio fingerprinting (`fingerprints.tsv`), `DirectSound` 3D/duplicate buffer tracking, `OverlayHooks`, theming guides, and `F8` preview/input interception.

## v1.1.1 — 2026-12-03
- Split `overlay_ui.cpp` into `banner_renderer` / `settings_menu` / `overlay_ui`, cached forged borders, added `DirectSound` buffer `Release` cleanup, and expanded `core_tests`.

## v1.1.0 — 2026-12-03
- Introduced `default_rcc`, forged border styling, `cc_position`, tabbed `F8` menu with searchable CRC32 log, shared `ProfileHost`, and hot-path lookup optimizations.

## v1.0.3 — 2026-12-02
- Added runtime GAPI switching lease, isolated `ImGuiContext` per backend, `P4` ambient cooldown (`30 s`), and `PACK_VERSION` support.

## v1.0.2 — 2026-11-30
- Standardized neutral engine defaults, added x86/x64 CMake support (`_template` default), and introduced `CODE_MAP.md`.

## v1.0.1 — 2026-11-29
- Fixed DX11/OpenGL sRGB and third-party overlay state preservation, OpenGL/Vulkan stability, OpenAL stop fade-out, and `F8` language list caching.

## v1.0.0 — 2026-11-29
- Initial public release: auto-detect DX11/DX9/OpenGL/Vulkan overlay, OpenAL/DirectSound/XAudio2 + `.srt` sensors, `CRC32` → `sfx_id` → `resource_name` matching, `[CC]` arrows, `F8`/`F10`, proxy DLLs, `_template`, TSV/packaging tools, and EN/RU docs.
