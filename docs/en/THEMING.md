# RetroCC Theming & Overlay Customization Guide

*Language / Язык: **English** | [Русский](../ru/THEMING.md)*

← [README](../../README.md) · [Games](GAMES.md) · [Quickstart](QUICKSTART.md) · [Porting](PORTING.md) · [Tools](TOOLS.md) · **Theming** · [Reference](REFERENCE.md)

## Contents
- [1. INI-Based Theming (`profile.ini` / `config.ini`)](#1-ini-based-theming-profileini--configini)
  - [Full `config.ini` Reference](#full-configini-reference-from-srccoreruntimeconfigcpp)
  - [Speaker Colors (`speakers.tsv`)](#speaker-colors-speakerstsv)
  - [Ready-to-Use Recipes](#ready-to-use-recipes)
- [2. Custom Rendering via `OverlayHooks` (C++)](#2-custom-rendering-via-overlayhooks-c)
- [3. Visual Verification Checklist](#3-visual-verification-checklist)

RetroCC supports two customization tiers:
1. **No recompilation (`profile.ini` + `config.ini` + `speakers.tsv` + fonts)** — for subtitle modders and players (`profile.ini` defines the game's base profile/theme and activates the `Game` theme, while `config.ini` stores user overrides; legacy `preset.ini` is supported as a fallback).
2. **`OverlayHooks` in C++** — for game profiles that need custom banner geometry or custom document cards (`games/<game>/game_profile.cpp`).

---

## 1. INI-Based Theming (`profile.ini` / `config.ini`)

Config files live at `<game_dir>/retrocc/profile.ini` *(optional; legacy `preset.ini` as fallback)* and `<game_dir>/retrocc/config.ini`. You can preview changes live in-game:
- **`F8`** opens the visual editor (including **`Retro Style`**, theme switching **`Game` / `Default` / `Custom`**, color pickers, and **Reset to Game Profile** / **Reset to Default** buttons in `Custom` mode).
- **`F10`** reloads `profile.ini`, `config.ini`, and dictionaries without restarting the game *(exception: changing `custom_font` requires a game restart to rebuild the font atlas)*.

> **Important:** `config.ini` overrides `profile.ini`. When testing changes to `profile.ini` via `F10`, remember that any keys already written to `config.ini` (or `theme_mode = custom`) take precedence over `profile.ini`.

### Full `config.ini` Reference (from `src/core/runtime/config.cpp`)

#### `[General]`
- `lang = en` — subfolder under `retrocc/lang/<lang>/`
- `ui_lang = en` — overlay UI language (`en` | `ru`)
- `profile =` *(commented = auto)* — force a specific game profile name

#### `[Appearance]`
- `theme_mode = default` — `game` | `default` | `custom` *(auto-switches to `game` on first launch when `profile.ini` or a game banner hook is present)*
- `custom_use_game_hooks = 1` — allow game `OverlayHooks` in `custom` mode (`1` | `0`)
- `style = modern` — `retro` (pixel SVGA) | `modern` (smooth HD)
- `font_scale = 1.0` — text & UI scale (`0.5` .. `3.0`)
- `custom_font =` — `.ttf`/`.otf` filename in `retrocc/fonts/`, path relative to `<game_dir>/`, or system font filename from Windows Fonts *(requires a game restart; not reloaded on `F10`)*
- `gameplay_y = 0.84` / `movie_y = 0.91` — vertical anchor (`0.40` .. `0.98`)
- `text_align = center` — subtitle text alignment (`center` | `left`; lines 2+ always wrap inline beneath the speaker label)
- `max_lines = 5` — max simultaneous dialogue lines (`1` .. `10`; separate top `[CC]` cues use their own bucket)
- `max_wrapped_lines = 0` — max visual wrapped lines on screen (`0` = unlimited, `1` .. `20`; uses balanced wrapping, drops older full replicas, and truncates the newest replica with `…` if it alone exceeds the cap)
- `slide_animation = 1` — smooth slide-in/out motion (`1` | `0`)
- `text_color = #F2EDE4` — main dialogue text color (`#RRGGBB`)
- `cc_color = #B8BCC4` — `[CC]` captions color (`#RRGGBB`)
- `source_color = #9E9E9E` — trailing `(Source)` citation color (`#RRGGBB`)
- `hud_color = #E6C25A` — HUD toast & document title color (`#RRGGBB`)
- `text_opacity = 0.96` — text opacity (`0.10` .. `1.00`)
- `text_weathering = 0` — distressed/weathered glyph effect (`1` | `0`)

#### `[Banner]`
- `bg_opacity = 0.68` — banner fill opacity (`0.0` .. `1.0`)
- `bg_color = #101214` — banner fill color (`#RRGGBB`)
- `border_top = #3A3F45` / `border_bottom = #3A3F45` — top highlight and bottom shadow (`#RRGGBB`)
- `glow = 0.0` — outer glow intensity (`0.0` .. `1.0`)
- `soft_edges = 0` — feathered banner edges (`1` | `0`)
- `border_thickness = 0.0` — border width in px (`0.0` .. `4.0`)
- `border_roughness = 0.0` — organic border unevenness (`0.0` .. `1.0`)
- `padding_x = 16.0` (`4.0` .. `64.0`), `padding_y = 9.0` (`2.0` .. `32.0`) — inner banner padding in px
- `max_width = 1.04` (`0.50` .. `1.60`) — max text wrap width as ratio of display height (Source-style `500/480`)
- `wing_ratio = 0.0` — feathered side-wing width ratio (`0.0` .. `0.60`)
- `rounding = 6.0` — corner rounding in px for solid banners (`0.0` .. `16.0`)
- `scanline_opacity = 0.24` — retro scanline darkness (`0.0` .. `1.0`)

#### `[Subtitles]`
- `enabled = 1` — master subtitle toggle (`1` | `0`)
- `show_speaker = 1` — show speaker name prefix (`1` | `0`)
- `show_quote_sources = 1` — show trailing `(Source)` attributions (`1` | `0`)
- `enable_enemies = 1` — enemy combat barks (`priority == 2`, `1` | `0`)
- `enable_announcer = 1` — announcer/PA voiceovers (`priority == 3`, `1` | `0`)
- `enable_cc = 1` — `[CC]` sound captions (`1` | `0`)
- `cc_position = inline` — `[CC]` placement (`inline` | `top_center` | `top_left` | `top_right`)
- `enable_directional = 1` — directional arrows `◄` / `►` (`1` | `0`; experimental, hidden from `F8`; glyphs `U+25C4`/`U+25BA` are included in `kGlyphRanges`)
- `enable_hud_pickups = 1` — HUD pickup alerts (`1` | `0`)
- `tail_ms = 1200` — extra display time after audio duration in ms (`0` .. `5000`)

#### `[Audio]`
- `max_distance = 0.0` — 3D audible cutoff in game world units (`0.0` = unlimited; applies to `priority < 7` only, preserving story dialogue)
- `distance_fade = 0` — fade subtitle alpha (`1.0` → `0.35`) between `0.5 * max_distance` and `max_distance` for non-dialogue audio (`priority < 7`, `1` | `0`)
- `clear_on_stop = 1` — fade out subtitle when its audio source stops (`1` | `0`)

#### `[Controls]`
- `enable_f8_menu = 1` — enable `F8` settings overlay (`1` | `0`)
- `enable_f10_reload = 1` — enable `F10` hot-reload (`1` | `0`)
*(The `F8` and `F10` keybindings themselves are fixed in `overlay_ui.cpp` and cannot be rebound via INI.)*

#### `[Input]`
- `overlay_cursor = auto` — `F8` cursor mode (`auto` | `system` | `software`)
- `restore_cursor_pos = 1` — return cursor to its pre-`F8` position on close (`1` | `0`)
- `block_game_mouse_buttons = 1` — hide mouse clicks from the game while `F8` is open (`1` | `0`)

#### `[Debug]`
- `log_unmatched_crc = 0` — dump unmatched audio CRC32/FP to `retrocc.log` (`1` | `0`)
- `mouse_debug_log = 0` — log `F8` mouse capture diagnostics (`1` | `0`)

*(Legacy key aliases also accepted by `config.cpp`: `banner_bg`/`banner_bg_color`, `banner_border_top`, `banner_border_bot`, `banner_border_color` [sets both top & bottom], `banner_glow`, `banner_soft_edges`, `banner_border_width`, `banner_padding_x`/`banner_pad_x`, `banner_padding_y`/`banner_pad_y`, `banner_max_width`, `banner_wing_ratio`, `banner_rounding`, `banner_scanline_opacity`, `enable_directional_cc`, `ttl_tail_ms`, `max_audio_distance`, `clear_on_audio_stop`.)*

### Speaker Colors (`speakers.tsv`)

`<game_dir>/retrocc/lang/<lang>/speakers.tsv` maps speaker IDs to display labels and `#RRGGBB` colors:

```tsv
speaker_id	display_label	color_hex
Hero	Hero	#E8C468
Guard	Guard	#7FA6C9
CC	CC	#CCCCD6
```

**Readability tips:**
- On dark backgrounds (`bg_color` luminance `< 0.15`), use pastel/light `#RRGGBB` colors (65%–90% brightness) so text stays legible over shadows.
- Setting `cc_position != inline` renders compact top-aligned `[CC]` badges without side borders — ideal for stealth and action games.

### Ready-to-Use Recipes

**1. Neutral (`default_rcc`, built-in):**
```ini
[Banner]
bg_opacity       = 0.68
bg_color         = #101214
border_top       = #3A3F45
border_bottom    = #3A3F45
glow             = 0.0
soft_edges       = 0
border_thickness = 0.0
border_roughness = 0.0
padding_x        = 16.0
padding_y        = 9.0
wing_ratio       = 0.0
rounding         = 6.0
```

**2. Crimson Gothic (*Blood: Fresh Supply* — `games/blood_fs/assets/retrocc/profile.ini`):**
```ini
[Appearance]
style            = retro
text_color       = #F5EDE0
hud_color        = #FAD975
text_opacity     = 1.00

[Banner]
bg_opacity       = 0.72
bg_color         = #120606
border_top       = #9E2921
border_bottom    = #3D0D0D
border_thickness = 1.0
padding_x        = 22.0
padding_y        = 8.0
wing_ratio       = 0.22
rounding         = 0.0
scanline_opacity = 0.28
```

**3. Forged Iron & Parchment (*Thief Gold* — `games/thief_gold/assets/retrocc/profile.ini`):**
```ini
[Appearance]
style            = modern
custom_font      = pala.ttf ; system Palatino, or place a custom .ttf in <game_dir>/retrocc/fonts/
slide_animation  = 0
text_color       = #F5EDE0
hud_color        = #FAD975
text_opacity     = 1.00

[Banner]
bg_opacity       = 0.72
bg_color         = #11161F
border_top       = #687078
border_bottom    = #32373C
glow             = 0.00
soft_edges       = 1
border_thickness = 2.2
border_roughness = 0.65
padding_x        = 28.0
padding_y        = 8.0
wing_ratio       = 0.34
rounding         = 0.0
scanline_opacity = 0.20

[Subtitles]
cc_position      = top_center
```

---

### Standalone Appearance Previewer (`retrocc_preview.exe`)

To tune typography, wrapping, colors, and banner geometry outside a game, configure and build with `-DRETROCC_BUILD_PREVIEW=ON`:

```powershell
cmake --preset x64-msvc -DRETROCC_BUILD_PREVIEW=ON
cmake --build --preset x64-msvc --target retrocc_preview --parallel
```

Run `build_x64\Release\retrocc_preview.exe` (Win32 + DX11). It includes the **`Showcase`** multi-speaker sample, drag-and-drop background screenshots, **6 built-in Style Templates** (`Default`, `Cinema Minimal`, `Retro Pixel`, `Forged Dark`, `Tactical HUD`, `High Contrast`), quick **`Formatting & Layout`** controls, and **`Copy INI`** to copy the resulting `[Appearance]` / `[Banner]` snippet straight into `profile.ini` or `config.ini`.

---

## 2. Custom Rendering via `OverlayHooks` (C++)

When a game needs custom banner geometry, corner brackets, or stylized document cards, register `OverlayHooks` on `host.ui` inside `games/<game>/game_profile.cpp`:

```cpp
#include <imgui.h>
#include "retrocc/overlay_ui.hpp"

// Inside init():
h.ui.set_hooks({
    .on_draw_banner = [](const retrocc::BannerDrawCtx& ctx) -> bool {
        if (ctx.kind != retrocc::BannerKind::Subtitle) return false; // fall back to built-in

        const float half_w = ctx.content_w * 0.5f + 20.0f;
        const ImU32 bg = ImGui::ColorConvertFloat4ToU32({0.05f, 0.09f, 0.12f, 0.82f * ctx.alpha});
        const ImU32 br = ImGui::ColorConvertFloat4ToU32({0.25f, 0.78f, 0.85f, 0.90f * ctx.alpha});
        ctx.dl->AddRectFilled({ctx.center_x - half_w, ctx.top_y},
                              {ctx.center_x + half_w, ctx.bottom_y}, bg, 4.0f);
        ctx.dl->AddRect({ctx.center_x - half_w, ctx.top_y},
                        {ctx.center_x + half_w, ctx.bottom_y}, br, 4.0f, 0, 1.5f);
        return true;
    },
    .on_draw_doc = [](const retrocc::DocDrawCtx& ctx) -> bool {
        // Return true to replace the built-in document card renderer.
        return false;
    },
});
```

### Context Fields
- **`BannerDrawCtx`** ([overlay_ui.hpp](../../src/core/retrocc/overlay_ui.hpp)):
  `dl`, `kind` (`Subtitle` | `Hud` | `Document`), `retro`, `center_x`, `top_y`, `bottom_y`, `content_w`, `px_scale`, `alpha`.
- **`DocDrawCtx`**:
  `dl`, `retro`, `center_x`, `display_w`, `display_h`, `font_px`, `px_scale`, `font_regular`, `font_bold`, `doc` (`const DocCard*`).

Returning `false` from any hook falls back to the built-in renderer in [banner_renderer.cpp](../../src/core/ui/banner_renderer.cpp).

---

## 3. Visual Verification Checklist

- **Layout & HUD:** no line overflows the banner or overlaps key HUD elements (health, ammo, keys); tune `gameplay_y`, `movie_y`, `font_scale`, and `cc_position` as needed.
- **Speakers & contrast:** all story/off-screen speakers map to `speakers.tsv` with readable `#RRGGBB` colors against `bg_color`.
- **Edge cases:** verify **`Retro Style`** and `Game`/`Default`/`Custom` theme switching in `F8`, `Alt+Tab`, and resolution changes. For the full subtitle/audio release checklist, see [PORTING.md](PORTING.md#7-subtitle-and-sfx-pack-quality-checklist-pre-release).
