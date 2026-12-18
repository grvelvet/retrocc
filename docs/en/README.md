# RetroCC (v1.3.0)

*Language / Язык: [Русский](README.md) | **English***

A modular C++23 subtitle overlay (Closed Captions + voice line localization, cutscene `.srt`, and HUD pickup toasts) for games without modifying original game assets.

## Architecture

```
RetroCC/
├── src/
│   ├── core/                  # Game-agnostic core (queue, cooldowns, dictionaries, ImGui overlay, ProfileHost, config)
│   └── backends/
│       ├── input/             # DirectInput8 + Win32 input capture for the F8 menu
│       ├── proxy/             # Auto-loading proxy DLL templates (version_dll/, dinput8_dll/, winmm_dll/)
│       ├── render/            # Render backends: auto/ (DX11+DX9+DX8+GL+Vulkan), dx11/, dx9/, dx8/, gl/, vulkan/
│       └── hooks/             # Audio & media sensors: openal/, dsound/, miles/, xaudio2/, waveout/, media/
├── games/
│   ├── _template/             # Minimal skeleton for new game profiles
│   └── <game_profile>/        # Game-specific profile
├── tests/                     # Core unit tests (CTest)
└── tools/
    ├── dict_tool.py           # All-in-one modder CLI/TUI: init, build (archives + ASR), check --fix, probe
    ├── align_srt.py           # .srt timing normalization and VAD snapping
    ├── validate_tsv.py        # subtitles.tsv validator (8–9 columns)
    ├── fingerprint_audio.py   # 64-bit audio fingerprint generator (WAV/OGG/MP3/CRF)
    ├── check_isolation.py     # Layer isolation verifier for src/core/ and games/
    └── package_release.py     # Release .zip packager
```

---

## Quick Start for Subtitle Modders

All runtime files live next to the game executable in `<game_dir>/retrocc/`:

```
<game_dir>/retrocc/
├── PACK_VERSION           # Optional subtitle pack version (shown in F8, retrocc.log, and release zip)
├── profile.ini            # Optional game profile (layered before config.ini)
├── config.ini             # User configuration (auto-created on first launch)
└── lang/<lang>/           # e.g. en, ru, de (switchable in-game via F8)
    ├── subtitles.tsv      # Voice lines & [CC] matched by CRC32 / sfx_id / resource_name (+ opt. fingerprint)
    ├── fingerprints.tsv   # Optional 64-bit audio fingerprints (fallback for CRC32)
    ├── speakers.tsv       # Speaker display names & hex colors (optional: speaker_id, display_label, #RRGGBB)
    ├── ui.tsv             # Localized HUD messages (optional)
    ├── docs.tsv           # Document/note overlay cards (optional)
    └── movies/*.srt       # Cutscene subtitles
```

### In-Game Hotkeys
- **`F8`** — 3-tab settings overlay (`Subtitles` / `Appearance` with `Game` / `Default` / `Custom` themes, `Retro Pixelation`, color pickers, and `Border Width` / `Debug`, `UI: EN/RU` toggle, keyboard input & navigation, live preview banner, game input capture, save `config.ini`) + live **`Audio Log`** table (120 entries, `HIT`/`MISS` filter, match source `CRC`/`ID`/`RES`/`FP`, search)
- **`F10`** — Hot-reload `config.ini` and all dictionaries without restarting the game

### `subtitles.tsv` Format

**UTF-8**, 8 tab-separated columns (first row is always skipped as a header):

| Column | Description | Example |
|---|---|---|
| `crc32_u8` | CRC32 of raw PCM buffer bytes (or `-`/`0` when matching by ID/name) | `1234abcd` |
| `sfx_id` | Numeric sound ID | `1001` |
| `sfx_define` | Symbolic sound ID or `resource_name` | `SFX_HERO_01` |
| `speaker` | Speaker ID (defined in `speakers.tsv`, or `CC` for sound captions) | `Hero` |
| `duration_sec` | Audio duration in seconds | `3.200` |
| `priority` | Eviction priority (`10` hero, `8` boss, `5` NPC, `2` enemies, `1` `CC`) | `10` |
| `text_en` | Source text (empty for `CC`) | `Watch your step.` |
| `text_ru` | Displayed text or `[Caption]`. Trailing ` (Source)` is rendered dimmed | `Watch your step.` |

### Discovering Sound Hashes Without Recompiling

1. Press **`F8`** → enable **`Log Unmatched Audio`** (or set `log_unmatched_crc = 1` in `config.ini`).
2. Inspect captured hashes/fingerprints live in the **`Audio Log`** tab of **`F8`** or in `<game_dir>/retrocc.log`.
3. Add entries to `subtitles.tsv` and press **`F10`** to reload immediately.

### Dictionary Validation

```powershell
python tools/validate_tsv.py "<game_dir>\retrocc\lang\en\subtitles.tsv" --speakers "<game_dir>\retrocc\lang\en\speakers.tsv"
```

### `config.ini` Reference

Generated automatically on first launch; diagnostic logs are written to `<game_dir>/retrocc.log`.

- `lang = en` — language folder under `retrocc/lang/<lang>/`
- `theme_mode = default` — theme preset (`game` | `default` | `custom`)
- `style = modern` — `retro` (pixel SVGA) or `modern` (smooth HD)
- `font_scale = 1.0` — font scale (`0.5 .. 2.5`)
- `bg_opacity = 0.68` — banner background opacity (`0.0 .. 1.0`)
- `text_opacity = 0.96` — subtitle text opacity (`0.10 .. 1.00`)
- `gameplay_y = 0.84` / `movie_y = 0.91` — vertical anchor (`0.40 .. 0.98`)
- `show_speaker = 1` / `show_quote_sources = 1` — show speaker labels and `(Source)` suffixes
- `enable_enemies = 1`, `enable_announcer = 1`, `enable_cc = 1`, `enable_directional_cc = 1`, `enable_hud_pickups = 1`
- `clear_on_audio_stop = 1` — fade out interrupted subtitle when its audio source stops (Quick Load / death / menu)
- `enable_f8_menu = 1`, `enable_f10_reload = 1`
- `max_distance = 0.0` — 3D OpenAL distance cutoff (`0` = unlimited)
- `log_unmatched_crc = 0` — write unmatched audio CRC32s to `retrocc.log`
- `custom_font =` — path to a custom `.ttf` font (relative to game directory or absolute)

---

## Building from Source (x86 / x64) & Running Tests

Requires CMake >= 3.25, Ninja, and a C++23 compiler (LLVM-MinGW `clang++` or MSVC).

```powershell
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
cmake --build build_x64
ctest --test-dir build_x64 --output-on-failure
```

All builds are placed in `build_x64` (for 64-bit games) or `build_x86` (for 32-bit games). When switching profiles, reconfigure the corresponding directory with `-DRETROCC_GAME=<profile>`.

`RETROCC_RENDER` options: `auto` (DX11 + DX9 + DX8 + OpenGL + Vulkan in one proxy DLL, default), `dx11`, `dx9`, `dx8`, `gl`, `vulkan`.

Package a release `.zip`:
```powershell
python tools/package_release.py --game-dir "<game_dir>" --game-name <profile>
```

---

## Adding a New Game Profile

1. Copy `games/_template` to `games/<my_game>`.
2. Declare `PROXY` (`version` | `winmm` | `dinput8`) and `HOOKS` (`openal` | `dsound` | `miles` | `xaudio2` | `waveout` | `media`) via `retrocc_add_game_dll(...)` in `games/<my_game>/CMakeLists.txt` (without `SOURCES`, `generic_profile.cpp` is linked automatically).
3. Configure `[Profile]` (`name`, `target_exe`, `hooks`, movie options) and visual defaults in `games/<my_game>/assets/retrocc/profile.ini`; add `game_profile.cpp` to `SOURCES` only when custom memory hooks are needed.
4. Build with `cmake -S . -B build_x64 -DRETROCC_GAME=<my_game> && cmake --build build_x64 --config Release` (use `build_x86` for 32-bit games).

See [docs/en/PORTING.md](PORTING.md) ([Русский](../PORTING.md)) for the full guide on finding hardcoded strings, audio (`CRC32` / `sfx_id` / `resource_name`), textures, cutscenes, and render backends.
For theme customization (`config.ini` + `OverlayHooks`), see [docs/en/THEMING.md](THEMING.md) ([Русский](../THEMING.md)).
