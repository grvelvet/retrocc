# RetroCC — Blood: Fresh Supply (`blood_fs`)

← [README](../../README.md) · [Supported Games](../../docs/en/GAMES.md)

- **Target `.exe`:** `anuket_x64.exe` (x64)
- **Proxy DLL:** `version.dll` (`build_x64/version.dll`)
- **Render backend:** `auto` (OpenGL / Vulkan in KEX Engine)
- **Audio / Media sensors:**
  - `OpenALSensor` (`OpenAL32.dll` / `soft_oal.dll`)
  - `MovieSubsSensor` (`.ogv`, folder `movie`, `hook_before_open = true`, `track_close_handle = false`)
- **Game-specific hooks (`kex_font_patch.cpp` / `kex_font_patch.hpp`):**
  - `KexFontSensor` hooks `anuket_x64!kexFont::PrepareCodepoints` (RVA `0x7CE70`) to capture `"Picked up ..."` HUD notifications and push `UiTextEvent` to `EventBus`.
- **Theme (`assets/retrocc/profile.ini`):** `style = retro`, Crimson Gothic palette (`bg_color = #120606`, `border_top = #9E2921`, `wing_ratio = 0.22`, `scanline_opacity = 0.28`).
