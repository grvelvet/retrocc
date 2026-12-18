# RetroCC Porting & Modding Guide

*Language / Язык: [Русский](PORTING.md) | **English***

RetroCC is designed as a modular overlay: `src/core/` is game-agnostic and communicates via events (`AudioEvent`, `MediaEvent`, `DocumentEvent`, `UiTextEvent`). Porting to a new game involves three layers: proxy loading, sensors (audio/text/video), and the render backend.

### Two Ways to Add a Game
- **Zero-C++ (standard OpenAL / DirectSound / Miles / XAudio2 / WaveOut + video):** copy `games/_template/` to `games/<game>/`, declare `PROXY` and `HOOKS` in `CMakeLists.txt` without `SOURCES` (automatically links `generic_profile.cpp`), and configure `[Profile]` + visual theme in `assets/retrocc/profile.ini`.
- **Hybrid profile (C++ + `profile.ini`):** when custom memory hooks or `OverlayHooks` geometry are required, add `game_profile.cpp` / custom sensors via `SOURCES` while keeping styling in `profile.ini`.

---

## 1. Finding Audio & Matching Subtitles (CRC32, `sfx_id`, `resource_name`)

### Runtime Discovery (No Archive Extraction Needed)
1. Enable **`Log Unmatched CRC32`** in the **`F8`** menu (or `log_unmatched_crc = 1` in `config.ini`).
2. Trigger sounds in-game and read the **`CRC32 Log`** tab in **`F8`** or `retrocc.log`:
   ```
   audio: unmatched crc=0x1234abcd rel=false dist=0
   ```
3. Add entries to `lang/<lang>/subtitles.tsv` and press **`F10`** to hot-reload.

### Multi-Mode Audio Matching
Because different engines resample, convert `u8 <-> s16`, or decode compressed audio differently, `Dictionary::find_sound(const AudioEvent&)` uses a two-level lookup:
1. **Level 1 (exact):** `crc32` (raw PCM hash) → `sfx_id` (numeric engine ID) → `resource_name` (case-insensitive / stem match against `sfx_define`).
2. **Level 2 (perceptual fallback):** `audio_fp` (64-bit Goertzel-band fingerprint via `std::popcount <= 8`, generated with `tools/fingerprint_audio.py` into the optional 9th `fingerprint` column or `fingerprints.tsv`).

### Audio Pitfalls
- **OpenAL DLL names & preloading:** `OpenALSensor` (`src/backends/hooks/openal/openal_sensor.cpp`) checks game-local `OpenAL32.dll` / `soft_oal.dll` first, then `wrap_oal.dll` / global `OpenAL32.dll` (and preloads before hooking when `Options::preload = true`), or loads a custom DLL via `OpenALSensor::Options::dll_name`.
- **DirectSound / Miles / XAudio2:** `DirectSoundSensor` tracks `DuplicateSoundBuffer`, 3D `IDirectSound3DBuffer`/`Listener` coordinates, and falls back to `GetVolume`/`GetPan` for software 3D mixers; `MilesSensor` hooks `mss32.dll`; `XAudio2Sensor` supports `2.7`–`2.9`.
- **Engine-level name fallback:** If a game plays compressed audio whose runtime PCM differs or needs name resolution from engine structs, register `host.subs.set_fallback_resolver(...)` so misses cleanly resolve via `resource_name`.
- **Stereo vs Mono:** By default `OpenALSensor` treats mono buffers as SFX and `STEREO16` as streaming music/cutscenes (`MediaEvent::SyncAudio`). Pass `Options{.capture_stereo_sfx = true}` for games with stereo voice lines.
- **Distance units:** Tune `max_distance` in `config.ini` (or `profile.ini`) to match the engine's world units (`0` disables distance culling).

---

## 2. Reading Time (TTL), Priorities, Cooldowns & `[CC]` Captions

### Display Duration & Animation (`dictionary.cpp`, `subtitle_manager.cpp`)
- Subtitle TTL is computed from `duration_sec` and text length:
  $$\text{TTL} = \text{clamp}(\max(\text{duration\_sec} \times 1000 + \text{tail\_ms},\; \text{utf8\_chars} \times 50),\; 1500,\; 30000)\text{ ms}$$
  (`tail_ms = 1200` by default in `[Subtitles]`). A new line from the same non-`CC` speaker fades out the previous one.
- Fade-in: `130` ms; fade-out: `320` ms. HUD pickup toasts: `2600` ms, up to `3` lines, `350` ms frame deduplication.

### Queue & Eviction
- Up to `5` simultaneous lines (`kMaxLines = 5`). When full, the line with the lowest `priority` is evicted if `victim->priority <= priority`; otherwise the lower-priority incoming line is dropped.

### Anti-Spam Cooldowns
- **Hero / Boss lines (`priority >= 8`):** different lines are never blocked; identical `crc32` / `sfx_id` is throttled to `2.0` s (`kVoiceCrcCooldown = 2000` ms). Re-triggering a visible line refreshes its `expires`.
- **Announcer (`priority == 3` or `speaker == Announcer`):** `10.0` s cooldown.
- **Looping/ambient NPC speech (`priority == 4`):** `30.0` s cooldown (barkers, radios, PA).
- **Mid-priority NPCs (`5 <= priority <= 7`):** `6.0` s cooldown.
- **Enemy barks (`priority == 2`) & `[CC]` (`priority == 1`):** `3.5` s cooldown on **identical text** (`kCombatTextCooldown = 3500` ms), plus a `2.5` s per-speaker rate limit at `priority == 2`.
- **Directional `[CC]` arrows (`◄` / `►`):** When `enable_directional_cc = 1`, spatial `[CC]` cues with `|pan| >= 0.35` automatically get `◄ ` or ` ►`.

---

## 3. Styling, Fonts & `OverlayHooks` (`overlay_ui.cpp`, `banner_renderer.cpp`)

- **`retro` style (`F8` -> `Retro Pixelation`):** Rasterized at `kRetroBasePx = 14.0` px (`Oversample = 1`, `PixelSnapH = true`, `RasterizerMultiply = 1.42`), integer-scaled (`clamp(round((screen_h / 1080) * 2 * font_scale), 1, 6)`), rendered with `Nearest` texture filtering (supported on DX11, DX9, and OpenGL) and a two-tone glyph gradient.
- **`modern` style (default):** Smooth serif (`clamp(round(screen_h * 0.0265 * font_scale), 16, 68)` px) with outline and drop shadow.
- **Glyph ranges (`kGlyphRanges`):** Basic Latin + Latin-1 (`0x0020–0x00FF`), Cyrillic (`0x0400–0x052F`), punctuation (`0x2010–0x203A`), and `№` (`0x2116`). Use `custom_font` in `config.ini` for any custom `.ttf`.

---

## 4. Hardcoded Text, Textures, Cutscenes & Dictionaries

- **Strings inside `.exe` / `.dll`:** Locate strings in `.rdata` via `strings` / Ghidra / IDA / x64dbg, hook the HUD/text draw function with `SafetyHook`, emit `UiTextEvent`, and translate via `lang/<lang>/ui.tsv`.
- **Text baked into textures:** Hook the pickup/document event or texture ID and emit `HudLine` or `DocumentEvent` (`lang/<lang>/docs.tsv`).
- **Cutscenes (`.bik`, `.smk`, `.ogv`, `.mp4`, `.avi`):** Emit `MediaEvent::Open` / `SyncAudio` / `Close`; `SrtPlayer` loads `lang/<lang>/movies/<name>.srt` and resolves `Speaker:` prefixes dynamically via `speakers.tsv`.
- **TSV header rule:** `subtitles.tsv` (8 cols), `ui.tsv` (2 cols), and `docs.tsv` (4 cols) **always skip line 1** as a header. `speakers.tsv` (`speaker_id \t display_label \t #RRGGBB`) skips `#` comments and `speaker_id\t`.

---

## 5. Render Backends & Proxy DLLs

- `RETROCC_RENDER=auto` bundles **DX11 + DX9 + DX8 + OpenGL 3.2+ + Vulkan** into one proxy DLL and claims the active API atomically on the first rendered frame.
- Standalone builds: `-DRETROCC_RENDER=dx11|dx9|dx8|gl|vulkan`.
- Proxy templates under `src/backends/proxy/`: `version_dll/`, `dinput8_dll/`, `winmm_dll/`.
- **Profile setup:** declare `retrocc_add_game_dll(...)` in `games/<game>/CMakeLists.txt`, start via `ProfileHost::run_dll_main(...)` + `backends::render::install_host(h)` in `game_profile.cpp`, and optionally ship `retrocc/profile.ini` + `retrocc/PACK_VERSION`.

---

## 6. Debugging Checklist

Check `<game_dir>/retrocc.log`:
1. **No log created:** The `.exe` does not import the chosen proxy DLL or `kTargetExe` in `ProfileHost::is_target_process()` did not match.
2. **Dictionary error:** Check UTF-8 encoding, 8 columns, and the header row in `subtitles.tsv`.
3. **Sensor init failed:** Game uses another audio API (`DirectSoundSensor` / `MilesSensor` / `XAudio2Sensor`) or a custom OpenAL DLL name.
4. **Audio plays, no subtitle:** Enable **`Log Unmatched CRC32`** in **`F8`**; check `max_distance` or `capture_stereo_sfx`.
5. **Overlay not visible:** Check which render backend hooked in `retrocc.log` (DX12 games are not yet supported).

---

## 7. Subtitle & SFX Pack Quality Checklist (Pre-Release)

### 1. Database & Formats
- **TSV validation:** `python tools/validate_tsv.py "<lang>/subtitles.tsv" --speakers "<lang>/speakers.tsv"` reports `0 error(s)` for all languages; strict UTF-8, 8 tab-separated columns, no duplicate `CRC32` / `sfx_id`.
- **Vocal spam cleaned:** non-verbal sounds (coughs, sighs, grunts, chuckles) are removed or moved to `CC` at low priority so they never evict dialogue.
- **Routine player sounds excluded:** player footsteps, weapon swings, routine pickup sounds, and continuous ambient loops (`*lp` / `loop`) are omitted from SFX.

### 2. Clarity & Readability
- **Actionable SFX cues:** raw filenames and single-word stubs are replaced with concise 2–3 word actions (`[Door creaks]`, `[Mechanism clicks]`, `[Fuse hisses]`) in a consistent style.
- **Off-screen speakers labeled:** story monologues, PA/radio lines, and voices in the dark map cleanly to `speakers.tsv`.
- **Line lengths & HUD:** no line overflows the banner or overlaps key HUD elements.

### 3. Timings, Priorities & 3D Audio
- **Priority tiers (`SubtitleManager`):** story/bosses `8`–`10`, regular NPCs/guards `5`–`7`, announcer/ambient speech `3`–`4`, enemy combat barks `2`, `[CC]` (SFX) `1`.
- **SFX duration capped:** long echoing samples (gongs, horns, explosions) are capped in `duration_sec` to `2.5`–`3.0` s so they do not linger on screen.
- **Distance & anti-spam:** `max_distance` in `config.ini` is tuned to the game's world scale so distant enemies are not subtitled across the map.
- **Cutscenes & display changes:** `.srt` timings are synced, and fonts/borders survive `Alt+Tab` and resolution changes cleanly.
