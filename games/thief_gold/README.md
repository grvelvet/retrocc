# RetroCC — Thief Gold (`thief_gold`)

← [README](../../README.md) · [Supported Games](../../docs/en/GAMES.md)

- **Target `.exe`:** `THIEF.EXE` (x86)
- **Proxy DLL:** `winmm.dll` (`build_x86/winmm.dll`)
- **Render backend:** `auto` (DirectX 9)
- **Audio / Media sensors:**
  - `OpenALSensor` + `DirectSoundSensor`
  - `MovieSubsSensor` (`.avi`, folder `movies`, `hook_before_open = false`, `track_close_handle = true`)
- **Game-specific hooks (`thief_sound_hook.hpp`, `game_profile.cpp`):**
  - Installs a SafetyHook MidHook on Dark Engine's `cSfxSlot::Start` to capture sound `resource_name` strings and binds `host.subs.set_fallback_resolver(...)` so CRC/fingerprint misses still match by resource name.
- **Theme (`assets/retrocc/profile.ini`):** `style = modern`, `custom_font = pala.ttf`, Forged Iron palette (`bg_color = #11161F`, `border_thickness = 2.2`, `border_roughness = 0.65`, `wing_ratio = 0.34`), `cc_position = top_center`, `enable_directional = 0`, `max_distance = 35.0`.
- **Subtitle indexing & ASR source (`scripts/thief_gold/`):** `index_snd_crf.py` decodes Dark Engine IMA ADPCM WAVs from `RES/snd.crf` into `speakers.tsv`/`subtitles.tsv`, and `transcribe_thief.py` transcribes `RES/snd.crf` speech and `MOVIES/*.AVI` cutscenes via `faster-whisper` (`large-v3`).
