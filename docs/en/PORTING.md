# RetroCC Porting Guide

*Language / Язык: **English** | [Русский](../ru/PORTING.md)*

← [README](../../README.md) · [Games](GAMES.md) · [Quickstart](QUICKSTART.md) · **Porting** · [Tools](TOOLS.md) · [Theming](THEMING.md)

> Looking for a 10-minute step-by-step tutorial? Start with [QUICKSTART.md](QUICKSTART.md).

## Contents
- [Building from Source (`x64` / `x86`)](#building-from-source-x64--x86)
- [1. Audio Discovery, Matching & Pitfalls](#1-audio-discovery-matching--pitfalls)
  - [1.1. Reading Time (TTL), Priorities, Cooldowns & `[CC]`](#11-reading-time-ttl-priorities-cooldowns--cc)
  - [1.2. Styling, Fonts & Translating to Other Languages](#12-styling-fonts--translating-to-other-languages)
- [2. Hardcoded Text, Cutscenes, Dictionary Formats & Copy-Paste Minimum](#2-hardcoded-text-cutscenes-dictionary-formats--copy-paste-minimum)
- [3. Render Backends (`src/backends/render/`)](#3-render-backends-srcbackendsrender)
- [4. Proxy DLLs, Mod Compatibility & Hotkeys](#4-proxy-dlls-mod-compatibility--hotkeys)
- [5. Game Module & Runtime Directory Layout](#5-game-module--runtime-directory-layout)
- [6. Debugging Checklist](#6-debugging-checklist)
- [7. Subtitle and SFX Pack Quality Checklist (Pre-Release)](#7-subtitle-and-sfx-pack-quality-checklist-pre-release)
- [8. Modding & Build Tools (`tools/`)](#8-modding--build-tools-tools)
- [9. Working with AI Agents (Recommended)](#9-working-with-ai-agents-recommended)

RetroCC is a modular overlay engine: the core (`src/core/`) is game-agnostic and communicates via events (`AudioEvent`, `MediaEvent`, `DocumentEvent`, `UiTextEvent`). Porting a new game requires configuring **three layers**: proxy loading, sensors (audio/text/video), and the render backend.

### Two Ways to Add a Game
- **Zero-C++ (for standard OpenAL / DirectSound / Miles / XAudio2 / WaveOut + video games):** copy `games/_template/` to `games/<game>/`, declare only `PROXY` and `HOOKS` in `CMakeLists.txt` without `SOURCES` (automatically links `generic_profile.cpp`), and set `[Profile]`, `[Appearance]`, and `[Banner]` in `assets/retrocc/profile.ini`. *Note:* Zero-C++ means you do not need to write C++ code, though compiling the proxy DLL with CMake is still required unless using a prebuilt binary.
- **Hybrid profile (C++ + `profile.ini`):** when custom memory hooks, `FallbackResolver`, `NativeSubsSensor`, or custom `OverlayHooks` geometry are needed, add `game_profile.cpp` / custom sensors via `SOURCES` while keeping styling in `profile.ini`.

---

## Building from Source (`x64` / `x86`)

Requires **CMake >= 3.25**, **Ninja** + **LLVM-MinGW** (or Visual Studio MSVC), and **Git**. Quick one-line toolchain install on Windows:
```powershell
winget install Kitware.CMake Ninja-build.Ninja MartinStorsjo.LLVM-MinGW.UCRT Git.Git Python.Python.3.13
```
First configure downloads `safetyhook` (`v0.7.0`), `zydis`, `imgui` (`c84ec1e`), and `vulkan_headers` (`v1.3.296`) via `FetchContent` (no external DirectX or Vulkan SDK required).

**Option 1 — One-command build & test (`build.bat`):**
```powershell
.\build.bat x64 _template        # 64-bit LLVM-MinGW + Ninja -> build_x64/
.\build.bat x86 my_game          # 32-bit LLVM-MinGW + Ninja -> build_x86/
.\build.bat x86-msvc my_game dx9 # 32-bit MSVC + explicit render backend
```

**Option 2 — Direct `CMakePresets.json` (`x64`, `x86`, `x64-msvc`, `x86-msvc`):**
```powershell
cmake --preset x64 -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
cmake --build --preset x64 --parallel
ctest --preset x64
```

- **Output DLL:** `build_<arch>/<proxy>.dll` (`x64` / `x86`) or `build_<arch>/Release/<proxy>.dll` (`x64-msvc` / `x86-msvc`).
- **Switching Ninja ↔ MSVC:** delete `build_<arch>/CMakeCache.txt` before switching generators for the same architecture.
- **Layer isolation check:** `python -B tools/check_isolation.py`.

---

## 1. Audio Discovery, Matching & Pitfalls

### Option A: Runtime Capture (No Archive Unpacking)
1. Enable **`Log Unmatched Audio`** in **`F8`** (or `log_unmatched_crc = 1` in `retrocc/config.ini`).
2. Play the target scene and inspect the **`Audio Log`** tab in **`F8`** or `<game_dir>/retrocc.log`:
   ```text
   audio: unmatched crc=0x1234abcd fp=0x0123456789abcdef fmt=22050Hz/1ch/16bit dur=1420ms rel=false dist=0
   ```
3. Add entries to `retrocc/lang/<lang>/subtitles.tsv` and press **`F10`** to reload live.

### Option B: Static Asset Indexing (`.pak`, `.wad`, `.grp`, `.zip`, `.bsa`, `.rff`, `.crf`)
- **Know your archive format:** `python tools/dict_tool.py probe "<game_dir>"` prints heuristic unpacker hints by extension (and checks `.pak` for ZIP magic bytes). Because formats like `.pak` vary widely across engines and `.fsb`/`.bnk` belong to audio middleware, verify the game's actual engine and container format before extracting.
- **Decoded PCM matters:** `CRC32` in `subtitles.tsv` is hashed from the **decoded PCM bytes** reaching the audio API (`alBufferData`, `IDirectSoundBuffer::Unlock`, `IXAudio2SourceVoice::SubmitSourceBuffer`, `waveOutWrite`), not compressed `.ogg`/`.mp3` files on disk.
- **Multi-tier lookup (`Dictionary::find_sound`):** `crc32` -> `sfx_id` -> `resource_name` (exact lowercase, then stem) -> 64-bit perceptual `fingerprint` (Hamming `<= 8` bits). Prefer `sfx_id`/`resource_name` (`FallbackResolver`) or `fingerprint` when decoders/resampling vary across game versions.
- **Distance units:** Tune `max_distance` in `profile.ini` or `config.ini` to match the engine's world units (`0` disables distance culling).
- **Audio APIs:** `OpenALSensor` auto-detects/preloads local `OpenAL32.dll` / `soft_oal.dll` or `wrap_oal.dll` (mono = gameplay SFX, stereo = `MediaEvent::SyncAudio` by default); `DirectSoundSensor` handles `DuplicateSoundBuffer`, 3D listener/buffer, and `SetVolume`/`SetPan`; `MilesSensor` hooks `mss32.dll`; `XAudio2Sensor` supports **XAudio2 `2.8` / `2.9`**; `WaveOutSensor` hooks `winmm.dll`.

---

### 1.1. Reading Time (TTL), Priorities, Cooldowns & `[CC]`

- **TTL formula (`dictionary.cpp`):**
  $$\text{TTL} = \text{clamp}(\max(\text{duration\_sec} \times 1000 + \text{tail\_ms},\; \text{utf8\_chars} \times 50),\; 1500,\; 30000)\text{ ms}$$
  Default `tail_ms = 1200` (`[Subtitles]`), fade-in = `130 ms`, fade-out = `320 ms`, HUD pickup toasts = `2600 ms` (up to `3` lines, `350 ms` frame-repeat guard).
- **Queue & eviction (`SubtitleManager`):** up to `kMaxLines = 5` lines; when full, replaces the lowest-priority line if `victim->priority <= incoming.priority`.
- **Dialogue focus:** while any non-fading line has `priority >= 7`, incoming non-`CC` lines with `priority <= 5` are skipped; adding a `priority >= 7` line softly fades existing `priority <= 5` non-`CC` lines (`320 ms`). `priority == 6` (alert/combat) and `CC` are never blocked or faded.
- **Cooldowns:** `priority >= 8` (`2000 ms` per CRC/ID), `priority == 3` / `Announcer` (`10000 ms`), `priority == 4` (`30000 ms`), `5..7` (`6000 ms`), `priority <= 2` / `CC` (`3500 ms` per identical text + `2500 ms` per-speaker limit at `priority == 2`).
- **`[CC]` cues:** use `speaker = CC`, `priority = 1`, empty `text_en`, and a short bracketed cue `[Door creaks]` in column 8 (`text_ru`). Note: `enable_directional` (`◄` / `►`) is kept in `config.ini` / `profile.ini`, but is hidden from `F8` and currently experimental (3D panning varies across old engines, and `U+25C4`/`U+25BA` are not yet included in `kGlyphRanges`).

---

### 1.2. Styling, Fonts & Translating to Other Languages

Visual customization (`retro`/`modern`, colors, `custom_font`, `OverlayHooks`) is documented in [THEMING.md](THEMING.md).

- **Supported glyph ranges (`kGlyphRanges` in `overlay_ui.cpp`):**
  - Basic Latin & Latin-1 Supplement (`0x0020–0x00FF`)
  - Latin Extended-A (`0x0100–0x017F` — Polish, Czech, Hungarian, Baltic, etc.)
  - Cyrillic & Cyrillic Supplement (`0x0400–0x052F`)
  - Typographic punctuation (`0x2010–0x203A`) and `№` (`0x2116`)
  *(East Asian CJK/Hangul and RTL scripts require extending `kGlyphRanges` and supplying an appropriate `.ttf` font via `custom_font`.)*
- **Translating into a third language (e.g. `pl`, `de`, `es`):**
  Create `<game_dir>/retrocc/lang/<code>/` and set `lang = <code>` in `config.ini` (or switch it in `F8`). In `subtitles.tsv`, column 7 (`text_en`) is the **source/fallback** text, while column 8 (`text_ru`) is always the **target localized text** for whatever language folder is loaded — despite its legacy header name `text_ru`, it is used for any target language (`pl`, `de`, `fr`, etc.).

---

## 2. Hardcoded Text, Cutscenes, Dictionary Formats & Copy-Paste Minimum

### Hardcoded UI & Baked Textures
- **Strings in `.exe`/`.dll`:** find XREFs in Ghidra/IDA/x64dbg, hook the draw function in `games/<game>/`, push `UiTextEvent`, and translate via `ui.tsv`.
- **Baked text textures:** hook the pickup event (`UiTextEvent`) or texture load (`DocumentEvent` + `docs.tsv`).

### Cutscene Subtitles (`.srt`)
- `MovieSubsSensor` watches file open/close and emits `MediaEvent::Open`.
- **Nested `.srt` resolution:** by default `SrtPlayer` looks for `lang/<lang>/movies/<stem>.srt`. If the movie's parent directory name differs from `movie_dir` (`folder_token`), e.g. `movies/asylum/asylum.srt` (as used in `manhunt`), `MovieSubsSensor` automatically checks `lang/<lang>/movies/<parent>/<stem>.srt` first.
- `Speaker:` prefixes at the start of `.srt` cues map `CC:` → `CC`, `Voice:`/`Голос:` → `NPC`, `Announcer:`/`Диктор:` → `Announcer`, and any label/ID defined in `speakers.tsv`; lines without a recognized prefix have an empty speaker (`""`, rendered without a speaker tag).

### Dictionary Formats (`lang/<lang>/`)
> **Line-1 Header Rule:** `subtitles.tsv`, `fingerprints.tsv`, `ui.tsv`, and `docs.tsv` **always skip line 1** as a header. `speakers.tsv` skips empty lines, `#` comments, and `speaker_id\t`. All TSV parsers read **single lines** — literal `\n` sequences are not unescaped; long lines wrap automatically to the banner width.

- **`subtitles.tsv` (8–9 tab columns):**
  `crc32_u8 \t sfx_id \t sfx_define \t speaker \t duration_sec \t priority \t text_en \t text_ru [\t fingerprint]`
- **`fingerprints.tsv` (optional, 2 tab columns):** `key_crc_or_define \t hex64_fp`
- **`speakers.tsv` (optional, 3 tab columns):** `speaker_id \t display_label \t #RRGGBB`
- **`ui.tsv` (optional, 2 tab columns):** `key \t localized_text`
- **`docs.tsv` (optional, 4 tab columns):** `doc_id \t kind \t title \t text` (`kind` is a free-form category label such as `note`, `book`, or `letter` stored alongside `title` and `text`).

### Copy-Paste Minimum for a Zero-C++ Profile (`games/<my_game>/`)

**`games/<my_game>/CMakeLists.txt`:**
```cmake
retrocc_add_game_dll(retrocc_my_game
    PROXY   version
    HOOKS   openal media
)
```

**`games/<my_game>/assets/retrocc/profile.ini`** (all 7 `[Profile]` keys read by `generic_profile.cpp`):
```ini
[Profile]
name = my_game
target_exe = game.exe          ; or * to attach to any process
hooks = openal, media          ; subset of CMake HOOKS (empty = all)
movie_ext = .ogv
movie_dir = movie
movie_before_open = 1
movie_track_close = 0

[General]
profile = my_game

[Appearance]
style = modern
```

**`games/<my_game>/assets/retrocc/lang/en/subtitles.tsv`:**
```tsv
crc32_u8	sfx_id	sfx_define	speaker	duration_sec	priority	text_en	text_ru	fingerprint
1234abcd	1001	VO_INTRO_01	Hero	3.200	10	Watch your step.	Watch your step.	0f1e2d3c4b5a6978
0	-	SFX_DOOR_CREAK	CC	1.800	1		[Door creaks]	-
```

---

## 3. Render Backends (`src/backends/render/`)

- `auto/` (`-DRETROCC_RENDER=auto`, default) bundles **DX11 + DX9 + DX8 + OpenGL + Vulkan** and atomically claims the active API on the first rendered frame.
- Standalone builds: `-DRETROCC_RENDER=dx11|dx9|dx8|gl|vulkan`.
- Adding a new API (e.g. DX12): implement `render::Callbacks` in `src/backends/render/<api>/`:
  ```cpp
  struct Callbacks {
      std::function<void(ImGuiIO&, unsigned int screen_height)> on_init_fonts;
      std::function<void()> on_frame;
  };
  ```

---

## 4. Proxy DLLs, Mod Compatibility & Hotkeys

- **Architecture (`x86` vs `x64`):** match the target `.exe` architecture (`x86` for most 1998–2008 titles, `x64` for modern remasters).
- **Proxy templates (`src/backends/proxy/`):** `version_dll/`, `winmm_dll/`, `dinput8_dll/`. Inspect imports via `python tools/dict_tool.py probe <game.exe>` or `dumpbin /imports`.
- **Third-party mods & wrappers (Widescreen Fix, SilentPatch, `d3d8to9`, `dgVoodoo2`, `ReShade`):**
  - ASI loaders often use `version.dll` / `dinput8.dll` / `winmm.dll`. Pick a proxy DLL that does not collide with another mod's DLL in `<game_dir>/`.
  - Graphics wrappers (`dgVoodoo2`, `d3d8to9`, `DDrawCompat`, `ReShade`) translate or hook vtables: `auto` hooks whichever final API renders (`DX11` for `dgVoodoo2`, `DX9` for `d3d8to9`). If another overlay hooks the same vtable slots in an incompatible order, test a standalone `-DRETROCC_RENDER=...` build or disable conflicting third-party overlays.
- **Hotkeys (`F8` / `F10`):** `enable_f8_menu` and `enable_f10_reload` can be toggled in `config.ini` `[Controls]`, but the `F8` and `F10` keybindings themselves are fixed in `overlay_ui.cpp` and cannot be rebound via INI.
- **`config.ini` vs `profile.ini` precedence:** `config.ini` is layered *after* `profile.ini`. When tweaking `profile.ini` and pressing `F10`, existing keys in `config.ini` (or `theme_mode = custom`) override `profile.ini`.

---

## 5. Game Module & Runtime Directory Layout

### Repository Source Map
```text
src/
├── core/              # Game-agnostic core (EventBus, Dictionary, SubtitleManager, OverlayUI)
└── backends/
    ├── proxy/         # version_dll, winmm_dll, dinput8_dll + generic_profile.cpp (Zero-C++)
    ├── hooks/         # openal, dsound, miles, xaudio2, waveout, media
    ├── render/        # auto, dx11, dx9, dx8, gl, vulkan
    └── input/         # Win32 + DirectInput8 input capture for F8 overlay
games/_template/       # Starter Zero-C++ game profile template
tools/                 # dict_tool.py (CLI/TUI) + check_isolation.py
```
*(Full file-by-file tree and runtime data-flow diagram: [CODE_MAP.md](../agents/CODE_MAP.md).)*

### Runtime Directory Tree (`<game_dir>/retrocc/`)
```text
<game_dir>/retrocc/
├── PACK_VERSION           # Optional subtitle pack version (shown in F8, retrocc.log, release zip)
├── profile.ini            # Optional game profile (layered before config.ini; preset.ini fallback)
├── config.ini             # User configuration (auto-created on first launch)
└── lang/<lang>/           # e.g. en, ru, pl (switchable in-game via F8)
    ├── subtitles.tsv      # Voice lines & [CC] (8–9 columns)
    ├── fingerprints.tsv   # Optional 64-bit audio fingerprints
    ├── speakers.tsv       # Speaker display names & hex colors
    ├── ui.tsv             # Localized HUD messages (optional)
    ├── docs.tsv           # Document/note overlay cards (optional)
    └── movies/*.srt       # Cutscene subtitles (supports movies/<subdir>/<name>.srt)
```

### Hybrid C++ Pipeline (`games/<game>/game_profile.cpp`, optional)
1. Pass `kTargetExe` to `ProfileHost::run_dll_main(module, reason, kTargetExe, &init, &shutdown, reserved)` to skip launchers.
2. Call `init_config(retrocc_dir() / "config.ini")` and `host.load_assets()`.
3. Register sensors in `host.sensors` (plus optional `host.subs.set_fallback_resolver(...)`) and call `host.init_sensors()`.
4. Install rendering with `backends::render::install_host(host)`.

---

## 6. Debugging Checklist

Inspect `<game_dir>/retrocc.log`:
1. **No log created:** `.exe` does not import the chosen proxy DLL, wrong bitness (`x86` vs `x64`), or `target_exe` mismatch.
2. **Dictionary error:** verify `retrocc/lang/<lang>/subtitles.tsv` exists, is UTF-8, has a header row, and 8–9 tab columns.
3. **Sensor init failed:** game uses another audio API or custom DLL name.
4. **Audio plays, no subtitle:** enable **`Log Unmatched Audio`** in **`F8`** and inspect **`Audio Log`**; check `max_distance` (`0` = unlimited).
5. **Overlay not visible:** check which render backend hooked in `retrocc.log` (DX12 and native DX7 without a wrapper are not supported).

---

## 7. Subtitle and SFX Pack Quality Checklist (Pre-Release)

1. **Validation:** `python tools/dict_tool.py check "<lang>/subtitles.tsv" --speakers "<lang>/speakers.tsv"` passes with `0 error(s)`.
2. **Clean queue:** non-verbal grunts/coughs, player footsteps, weapon swings, and `*lp` ambient loops are excluded or moved to low-priority `CC`.
3. **Clarity:** `[CC]` cues use concise 2–3 word actions (`[Door creaks]`), off-screen speakers map to `speakers.tsv`, and lines fit cleanly without overlapping HUD elements.
4. **Timings & priorities:** story/bosses `8–10`, NPCs `5–7`, announcer/ambient `3–4`, enemy barks `2`, `[CC]` `1` (long SFX capped around `2.5–3.0 s`), `max_distance` tuned, `.srt` synced, and `Alt+Tab` / resolution changes verified.

---

## 8. Modding & Build Tools (`tools/`)

All modder commands live in a single CLI/TUI entry point (`tools/dict_tool.py`) with full flags and examples in **[TOOLS.md](TOOLS.md)**:

- **[`dict_tool.py probe` / `init` / `build`](TOOLS.md#2-toolsdict_toolpy--unified-cli--tui)** — `.exe` recon, starter TSVs, audio/archive indexing + [Whisper / external CLI / HTTP ASR](TOOLS.md#3-asr-backends-dict_toolpy-build--post-processing), and interactive TUI.
- **[`dict_tool.py align`](TOOLS.md#4-cutscene-srt-alignment-dict_toolpy-align)** — `.srt` timing shift, CPS/TSV duration normalization, and VAD speech-onset snapping.
- **[`dict_tool.py fingerprint`](TOOLS.md#5-64-bit-audio-fingerprints-dict_toolpy-fingerprint)** — 64-bit perceptual audio fingerprint generator (`WAV`/`OGG`/`MP3`/`FLAC`/`.crf`/`.zip`).
- **[`dict_tool.py check`](TOOLS.md#6-dictionary-validation-dict_toolpy-check)** — pre-release `subtitles.tsv` + `speakers.tsv` validator and `--fix` cleaner.
- **[`dict_tool.py package`](TOOLS.md#7-release-zip-packaging-dict_toolpy-package)** — packages release `.zip` archives into `dist/`.
- **[`tools/check_isolation.py`](TOOLS.md#8-toolscheck_isolationpy--layer-isolation-audit)** — standalone developer/CI check for zero cross-game leakage between `src/core/` and `games/`.

---

## 9. Working with AI Agents (Recommended)

Using an AI coding agent is the **recommended way** to run initial game & **resource reconnaissance** (identifying engine markers, archive formats, unpackers, audio/video middleware, and proxy DLL candidates from folder listings, `probe` output, and logs), as well as to port new games, debug `retrocc.log` / render / input issues, and process large subtitle packs. The repository ships dedicated, neutral English context files under `docs/agents/` so agents immediately understand the architecture and rules:

- **[`docs/agents/ARCHITECTURE_RULES.md`](../agents/ARCHITECTURE_RULES.md)** — layer isolation contract (`src/core/` vs `src/backends/` vs `games/<game>/`), build directory rules (`build_x64/` and `build_x86/`), and mandatory verification.
- **[`docs/agents/CODE_MAP.md`](../agents/CODE_MAP.md)** — file-by-file map, runtime data flow (`EventBus` → `ProfileHost` → `OverlayUI`), and core contracts (`Dictionary`, `SubtitleManager`, TSV schemas).

### Cloud vs. Local Agents

| Aspect | Cloud Agent *(e.g. Antigravity, Claude Code, Cursor, Codex)* | Local Agent / LLM *(e.g. Ollama, LM Studio, llama.cpp + Cline / Aider / Continue)* |
| --- | --- | --- |
| **Best suited for** | **Resource reconnaissance** (engine/archive/middleware identification, unpacker selection) and the full porting workflow: analyzing `probe` output & `retrocc.log`, creating Zero-C++ or hybrid C++ profiles, COM/vtable & render/input debugging, refactoring. | Private/offline batch work: translating & proofreading `subtitles.tsv` / `.srt` in chunks, cleaning Whisper hallucinations, tuning `profile.ini`, tagging `CC` / priorities. |
| **Context to provide** | `docs/agents/ARCHITECTURE_RULES.md` + `docs/agents/CODE_MAP.md`, plus `probe` output, `retrocc.log`, and relevant TSV snippets. | Keep context focused: `docs/agents/CODE_MAP.md` (or only the target `.tsv`/`.ini` file) and work in small batches (50–150 lines per request). |
| **Practical notes** | Share logs, `probe` reports, and TSV excerpts rather than copyrighted game archives or binaries. | First CMake configure needs internet for `FetchContent` (`safetyhook`, `zydis`, `imgui`, `vulkan_headers`) — pre-cache dependencies for offline builds. Pairs naturally with a local OpenAI-compatible HTTP ASR server via `dict_tool.py build --asr http://...`. |

### Starter Prompts (Copy-Paste)

**1. Porting a new game (Zero-C++ or hybrid):**
```text
Read docs/agents/ARCHITECTURE_RULES.md and docs/agents/CODE_MAP.md first.
Task: port RetroCC to <Game Name>.
Inputs: `dict_tool.py probe` output and/or `retrocc.log` attached below.
Rules:
- Copy games/_template/ -> games/<game>/ and prefer a Zero-C++ profile unless custom memory hooks are needed.
- Pass only the stem (version / winmm / dinput8, without _dll) to PROXY in CMakeLists.txt.
- Keep all game-specific changes inside games/<game>/ — do not modify src/core/ for one game.
- Do not assume reference profiles (blood_fs, manhunt, thief_gold) exist on disk.
- Verify with `.\build.bat <x64|x86> <game>` (runs configure, build, ctest, and check_isolation.py).
```

**2. Translating & cleaning up a subtitle pack (`subtitles.tsv` / `.srt`):**
```text
Task: translate and clean up this batch of RetroCC subtitles.tsv rows (8–9 tab-separated columns).
Rules:
- Preserve UTF-8, real Tab delimiters, line-1 header, and columns 1–7 and 9 unchanged.
- Write the translated target text into column 8 (text_ru) regardless of the target language code.
- Drop or mark as CC (priority 1, concise [Action]) non-verbal grunts, footsteps, and looping ambient cues.
- Do not hallucinate missing dialogue; flag uncertain lines for manual review.
- After editing, run `python tools/dict_tool.py check "<lang_dir>" --fix`.
```

### Verification Checklist After Agent Changes
- **Prefer local ASR for transcription:** run speech recognition locally (`faster-whisper` or a local HTTP ASR server via `dict_tool.py build`) instead of uploading thousands of game clips to cloud APIs — it's faster on GPU, private, and free of rate limits.
- **Expect audio-model hallucinations & proofread:** ASR models frequently invent words on short grunts, screams, static, music stingers, or looping ambience. Always proofread the output before releasing (an LLM can help flag suspicious lines, not replace human review).
- **In-game playtesting is still required:** no agent or validator replaces actually playing the game — test live to verify timings, `max_distance`, speaker colors, HUD overlap, cutscenes, and missing triggers.
- **Technical checks:** confirm `src/core/` was not modified for a single game (`git diff --stat`), run `.\build.bat <x64|x86> <game>` (or `ctest --preset <preset>` + `python -B tools/check_isolation.py`), and run `python tools/dict_tool.py check "<lang_dir>" --fix` (`0 error(s)`).
