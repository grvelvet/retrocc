# RetroCC — Code Map

Compact architectural reference for porting **RetroCC** (`v1.3.1`, C++23) to new games or extending engine backends.

---

## 1. Layer Boundaries & Directory Map

```
RetroCC/
├── CMakeLists.txt                   # Root build: global static MSVC CRT, imgui_core, retrocc_core, src/backends, RETROCC_GAME, CTest
├── CMakePresets.json / build.bat    # Build/test presets (x64, x86, x64-msvc, x86-msvc) and one-command Windows wrapper
├── .github/workflows/ci.yml         # Windows CI matrix (x64-msvc/x86-msvc build, ctest, check_isolation, test_tools)
├── CONTRIBUTING.md                  # Contributor guidelines and verification checks
├── README.md / README.ru.md         # Project overview and documentation index (EN / RU)
├── VERSION / CHANGELOG.md           # Engine version (1.3.1) and release history
├── docs/
│   ├── en/ & ru/                    # User/modder guides (`GAMES.md`, `QUICKSTART.md`, `PORTING.md`, `TOOLS.md`, `THEMING.md`, `REFERENCE.md`)
│   └── agents/                      # Agent context docs (`ARCHITECTURE_RULES.md`, `CODE_MAP.md`)
├── src/                             # Engine source tree (core + platform/render/audio backends)
│   ├── core/                        # Game-agnostic engine core (no SafetyHook, GAPI, or audio API headers)
│   │   ├── retrocc/                 # Public headers (types, event_bus, config, dictionary, fingerprint, overlay_ui, input_capture, profile_host, etc.)
│   │   ├── runtime/                 # config.cpp, log.cpp, profile_host.cpp
│   │   ├── subs/                    # dictionary.cpp, fingerprint.cpp, subtitle_manager.cpp, srt_player.cpp, doc_manager.cpp
│   │   └── ui/                      # overlay_ui.cpp, banner_renderer.cpp, settings_menu.cpp, overlay_internal.hpp
│   └── backends/
│       ├── CMakeLists.txt           # Backend registry (`retrocc_input`, `retrocc_render`) + `retrocc_add_game_dll(...)`
│       ├── input/                   # Win32 + DirectInput8 F8 input capture (`input_capture.cpp`, `input_capture_backend.hpp`)
│       ├── proxy/                   # System32 forwarding proxies (`version_dll`, `dinput8_dll`, `winmm_dll`) + `generic_profile.cpp` (Zero-C++)
│       ├── render/                  # Unified render build (`CMakeLists.txt`, `render_utils.hpp`, `auto`, `dx11`, `dx9`, `dx8` [`__has_include(<d3d8.h>)`], `gl`, `vulkan`)
│       └── hooks/                   # `audio_common.hpp`, `hook_utils.hpp` (`install_inline_hook`), `rtti_utils.hpp` + `openal`, `dsound`, `miles`, `xaudio2`, `waveout`, `media`
├── games/
│   ├── _template/                   # Minimal Zero-C++ skeleton (`CMakeLists.txt` without `SOURCES` + `assets/retrocc/profile.ini` `[Profile]`)
│   ├── blood_fs/                    # Reference profile (anuket_x64.exe, OpenAL, KEX font hook, movie .ogv hook)
│   ├── manhunt/                     # x86 profile (manhunt.exe, version.dll, DX8, MilesSensor, BinkOpen/DoFrame/Close native video subs + RetroCC gameplay)
│   ├── thief_gold/                  # x86 profile (THIEF.EXE, winmm.dll, DX9, OpenAL/DSound, movie .avi hook, cSfxSlot::Start resource_name hook)
│   └── thief_remastered/            # x64 hybrid profile (Thief1Remastered.exe, winmm.dll, Vulkan, KexSndSensor / SDL3, movie .webm hook)
├── scripts/
│   ├── thief_gold/                  # Game-specific offline extraction/transcription scripts (kept out of C++ profiles)
│   └── thief_remastered/            # Reference EN/RU dictionary build & merge scripts for Thief Remastered
├── tests/
│   ├── core_tests.cpp               # CTest suite: Dictionary, SubtitleManager, SrtPlayer, DocManager, EventBus, ProfileHost shutdown, FallbackResolver, profile.ini/preset.ini, input_capture_logic
│   └── test_tools.py                # Python stdlib unittest suite for dict_tool.py, tools/lib/*, and check_isolation.py
└── tools/
    ├── dict_tool.py                 # Unified modder CLI/TUI: probe, init, build (audio/archive + Whisper/ASR + merge), align, fingerprint, check (--fix), package, tui
    ├── check_isolation.py           # Standalone CI guard: verifies zero game-specific leakage in core/ and cross-game isolation in games/
    ├── previewer/main.cpp           # Standalone Win32+DX11 overlay previewer (`-DRETROCC_BUILD_PREVIEW=ON`, links retrocc_core directly)
    ├── lib/                         # Modular helpers for dict_tool.py (`pe_probe.py` [`.asi` under `mss/` only, skips DLLs > 20 MB], `audio_fp.py`, `tsv_validate.py`, `srt_align.py`, `packager.py`, `tui.py`)
    └── requirements.txt             # Optional Python dependencies (av, numpy, faster-whisper)
```

---

## 2. Runtime Data Flow

```
[Audio / UI / Media Hooks] (any thread)
        │  bus.push(AudioEvent | MediaEvent | DocumentEvent | UiTextEvent)
        ▼
    EventBus (mutex-protected queue)
        │  bus.drain() on render thread inside ProfileHost::process_frame()
        ▼
 ┌──────┴────────────────────────────────────────┐
 │ AudioEvent    -> SubtitleManager::on_audio()  │ (skipped while SrtPlayer::is_active())
 │ MediaEvent    -> SrtPlayer::on_media()        │ (Open clears gameplay lines)
 │ DocumentEvent -> DocManager::on_document()    │
 │ UiTextEvent   -> SubtitleManager::on_ui_text()│
 └──────┬────────────────────────────────────────┘
        ▼
 OverlayUI::render_frame(snap, hud, doc, &subs, &dict, reload_cb)
        │  ImGui::GetForegroundDrawList() + F8/F10 hotkeys
        ▼
 Active RenderBackend (DX11 / DX9 / DX8 / OpenGL / Vulkan) -> Present / SwapBuffers / EndScene
```

---

## 3. Core Contracts & Constants

### `AudioEvent` (`src/core/retrocc/types.hpp`)
- `kind`: `Play` | `Stop`
- `crc32`: raw PCM buffer IEEE CRC-32 (optional if `sfx_id` or `resource_name` is set)
- `sfx_id`: engine numeric sound ID (optional)
- `resource_name`: filename or symbolic ID (optional; matched case-insensitively and by stem)
- `source_id`: opaque channel/source handle used by `AudioEvent::Kind::Stop`
- `distance`, `is_relative`, `pan` (`-1.0` left .. `+1.0` right; `enable_directional_cc` arrow prefix/suffix `◄`/`►` kept in core with `U+25BA`/`U+25C4` in `kGlyphRanges`, hidden from `F8` UI while 3D pan across games is unreliable; note: `MilesSensor` computes `hypot(x,y,z)` directly from origin assuming listener-relative coords)

### `Dictionary::find_sound(const AudioEvent&)` (`src/core/subs/dictionary.cpp`)
Lookup priority: `ev.crc32` (`!= 0`) -> `ev.sfx_id` (`!= 0`) -> `ev.resource_name` (exact lowercase, then filename stem; `sounds_by_name_` indexes both full lowercase `sfx_define` and its bare stem via `try_emplace`) -> `ev.audio_fp` (64-bit Goertzel fingerprint, Hamming `<= 8` bits).
- `TTL = clamp(max(duration_sec * 1000 + tail_ms, utf8_chars * 50), 1500, 30000)` ms (`tail_ms = 1200` in `[Subtitles]`); when both entries carry non-zero `source_id`, only matching `source_id` fades previous line (falls back to same non-`CC` speaker otherwise).

### `SubtitleManager` Rules (`src/core/subs/subtitle_manager.cpp`)
- `kMaxLines` configurable via `max_lines` (`1..10`, default `5`; separate top `[CC]` bucket capped at `4`), `max_wrapped_lines` (`0` = unlimited, `1..20`, balanced wrapping + `…` truncation on newest row), `kSubtitleFadeInMs = 130`, `kSubtitleFadeOutMs = 320` (shared ease-out helper `compute_subtitle_anim` in `util.hpp`).
- Distance culling & fade: `max_distance` and `distance_fade` (linear `1.0 → 0.35` over `0.5 * max_distance .. max_distance`) apply only to non-relative audio with `priority < 7` (story dialogue `>= 7` is preserved).
- Fallback resolver: `set_fallback_resolver(fn)` is invoked on audio lookup miss (when `resource_name` is empty) to resolve an engine-level sound name and retry lookup cleanly without duplicate `recent_audio()` entries.
- Eviction: when full, replaces minimum-`priority` entry if `victim->priority <= incoming.priority`.
- Dialogue focus: while any active (not fading out) entry has `priority >= 7`, incoming `priority <= 5` non-`CC` lines are skipped; when a new `priority >= 7` line is added, existing `priority <= 5` non-`CC` lines softly fade (`kFadeOutMs`). `priority == 6` (alert/combat) and `CC` are never blocked or faded.
- Cooldowns:
  - `priority >= 8`: `2000 ms` per `crc32`/`sfx_id` (`kVoiceCrcCooldown`); distinct lines never blocked; repeats refresh `expires`.
  - `priority <= 2` or `CC`: `3500 ms` per identical `text_ru` (`kCombatTextCooldown`) + `2500 ms` per-speaker rate limit at `priority == 2`.
  - `priority == 3` / `Announcer`: `10000 ms`; `priority == 4` (looping/ambient NPC speech): `30000 ms`; `5 <= priority <= 7`: `6000 ms`.
- `AudioEvent::Kind::Stop` (when `clear_on_audio_stop = 1`): clamps matching `source_id` entry's `expires` to `now + kFadeOutMs`.

### Runtime Files (`<game_dir>/retrocc/`)
- `PACK_VERSION` — optional plain-text version of the game's subtitle pack (e.g. `1.0.0`), independent of the engine `VERSION`; logged at startup, shown in the `F8` title bar (`engine_version()` / `pack_version()` in `src/core/retrocc/log.hpp`), and picked up by `tools/dict_tool.py package` (`<game>-v<pack>_RetroCC-v<engine>.zip`, supports `--dll` for x86/non-`version.dll` proxies).
- `profile.ini` — optional data-driven game profile loaded before `config.ini` (and reloaded on `F10`), activating `theme_mode = game` without C++ edits (legacy `preset.ini` is supported as a fallback; initial `lang` set here applies only before `config.ini` is created); Zero-C++ profiles (`generic_profile.cpp`) also read `[Profile]` (`name`, `target_exe`, `hooks`, `movie_ext`, `movie_dir`, `movie_ignore`, `movie_before_open`, `movie_track_close`) from `profile.ini` / `preset.ini`.
- `config.ini` — auto-created on first run; logs go to `<game_dir>/retrocc.log`.
- `lang/<lang>/subtitles.tsv` — UTF-8, **header on line 1 (always skipped)**, 8–9 tab columns:
  `crc32_u8  sfx_id  sfx_define  speaker  duration_sec  priority  text_en  text_ru  [fingerprint]` (`crc32_u8` may be `-` or `0` if matched by `sfx_id`/`sfx_define`; 9th column `fingerprint` is optional and can also live in sidecar `fingerprints.tsv`).
- `lang/<lang>/speakers.tsv` — optional, skips `#` and `speaker_id\t`, 3 tab columns: `speaker_id  display_label  #RRGGBB`.
- `lang/<lang>/ui.tsv` — optional, **header on line 1 (skipped)**, 2 tab columns: `key  localized_text`.
- `lang/<lang>/docs.tsv` — optional, **header on line 1 (skipped)**, 4 tab columns: `doc_id  kind  title  text`.
- `lang/<lang>/movies/<name>.srt` — optional cutscene cues; `Speaker:` prefixes resolve via `speakers.tsv` (unrecognized/missing prefix -> empty speaker `""`).

---

## 4. Porting Checklist for a New Game

1. **Inspect target binary:** architecture (`x64` vs `x86`), imported DLLs (`version.dll` / `dinput8.dll` / `winmm.dll`), render API (DX11/DX9/DX8/GL/Vulkan), audio API (OpenAL/DirectSound/Miles/XAudio2/WaveOut/custom).
2. **Copy `games/_template/` -> `games/<game>/` (Zero-C++ by default):**
   - For standard games (no custom memory hooks), keep `CMakeLists.txt` without `SOURCES` (`retrocc_add_game_dll(retrocc_<game> PROXY ... HOOKS ...)` automatically links `generic_profile.cpp`) and configure `[Profile]` + visuals in `assets/retrocc/profile.ini` (legacy `preset.ini` fallback is also supported).
   - Only add `game_profile.cpp` + `SOURCES` if the game requires custom hooks (`KexFontSensor`, `NativeSubsSensor`, `thief_sound_hook.hpp`): pass `reserved` and `&shutdown` to `ProfileHost::run_dll_main(...)`; all core audio/media sensors and `render::install_host(...)` (`render::shutdown()`) tear down hooks on `FreeLibrary`.
   - Register the matching audio sensor (`OpenALSensor` auto-detects/preloads local `OpenAL32.dll` / `soft_oal.dll` or `wrap_oal.dll`, `DirectSoundSensor`, `MilesSensor`, `XAudio2Sensor`, `WaveOutSensor`, or a custom `ISensor`) and call `backends::render::install_host(h)` (with optional `h.subs.set_fallback_resolver(...)` if needed).
   - Add game-specific sensors if needed (movie open/close -> `MediaEvent`, HUD text -> `UiTextEvent`, notes -> `DocumentEvent`).
3. **Build & Test (`build_x64` for 64-bit, `build_x86` for 32-bit):**
   ```powershell
   .\build.bat x64 <game>
   # Or directly via CMakePresets.json:
   cmake --preset x64 -DRETROCC_GAME=<game> -DRETROCC_RENDER=auto
   cmake --build --preset x64 --parallel
   ctest --preset x64
   ```
4. **Discover & Validate Subtitles:**
   - Use `F8` (`Audio Log` / `Log Unmatched Audio` — shows `Key` and match kind `CRC` / `ID` / `RES` / `FP` / `MISS`) + `F10` hot-reload.
   - Run `python tools/dict_tool.py check "<game_dir>/retrocc/lang/<lang>/subtitles.tsv" --speakers "<game_dir>/retrocc/lang/<lang>/speakers.tsv"`.

---

## 5. Engine Defaults & Game Isolation

The engine core (`src/core/`), render/audio/proxy/input backends (`src/backends/`), root `CMakeLists.txt`, and `tools/` are game-agnostic (no game-specific profiles or speaker hardcoding outside `games/<game>/`):
- **Build defaults (`CMakeLists.txt`):** supports both x86 and x64 toolchains; `RETROCC_GAME` defaults to `_template` and `RETROCC_RENDER` defaults to `auto`. Pass `-DRETROCC_GAME=<game>` when building a concrete profile (and `--game-name <game>` to `tools/dict_tool.py package`).
- **Config defaults (`src/core/retrocc/config.hpp`):** `lang = "en"`, `max_audio_distance = 0.0f` (unlimited until configured per game), `enable_enemies = true` (filters `priority == 2` combat barks), and neutral `default_rcc` closed rounded banner (`style = Modern`, `banner_bg = "#101214"`, `bg_opacity = 0.68f`, `border_thickness` / `banner_border_width = 0.0f`, `banner_rounding = 6.0f`, `banner_wing_ratio = 0.0f`, `text_color = "#F2EDE4"`, `cc_color = "#B8BCC4"`, `source_color = "#9E9E9E"`, `hud_color = "#E6C25A"`, `text_opacity = 0.96f`). Game profiles with specific coordinate scales or styling should ship `retrocc/profile.ini` and/or `retrocc/config.ini`.
- **Speaker labels & colors (`src/core/ui/overlay_ui.cpp`):** resolved from `lang/<lang>/speakers.tsv` (fallback: `NPC` cyan or `cfg.text_color` when `show_speaker == false`).
- **Cooldowns (`src/core/subs/subtitle_manager.cpp`):** driven purely by numeric `priority` tiers (`>= 8`, `4..7`, `3`/`Announcer`, `2`, `<= 1`/`CC`) with no hardcoded character names.
- **Decoupled HUD/Overlay (`OverlayHooks` & 3-theme model):** `games/<game>/` profiles configure their signature visuals via `retrocc/profile.ini`, `host.mutable_game_preset()`, and/or `host.ui.set_hooks({on_draw_banner, on_draw_doc})` while `src/core/` maintains an isolated neutral `default_config()` (`default_rcc`) and `custom` mode. `Retro Style` (`style = retro/modern`) lives in `F8` (`F9` is freed); `F8` and `F10` remain intact across all modes. Run `python -B tools/check_isolation.py` to verify zero cross-game leakage (see `docs/en/THEMING.md`).
