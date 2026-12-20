# RetroCC — Manhunt (`manhunt`)

← [README](../../README.md) · [Supported Games](../../docs/en/GAMES.md)

- **Target `.exe`:** `manhunt.exe` (x86)
- **Proxy DLL:** `version.dll` (`build_x86/version.dll`)
- **Render backend:** `auto` (DirectX 8)
- **Audio / Media sensors:**
  - `MilesSensor` (`mss32.dll`)
- **Game-specific hooks (`native_subs_sensor.cpp` / `native_subs_sensor.hpp`):**
  - `NativeSubsSensor` pattern-scans `TriggerHunterSubtitle` to toggle the game's native subtitle flag (`subs_enabled_addr`) and hooks `binkw32.dll` (`_BinkOpen@8`, `_BinkDoFrame@4` with 350 ms idle timeout, `_BinkClose@4`).
  - During Bink cutscenes, native video subtitles are enabled while RetroCC gameplay subtitles are muted (`frame_mute_guard()`); during gameplay, native subtitles are disabled and RetroCC handles subtitles.
- **Theme (`assets/retrocc/profile.ini`):** `style = modern`, `custom_font = Oswald-SemiBold.ttf`, `text_weathering = 1`, `bg_opacity = 0.00`, `max_distance = 35.0`.
- **Notes:** Nested `.srt` paths (`movies/<subdir>/<name>.srt`) are supported alongside `en`/`ru` subtitle packs under `assets/retrocc/`.
