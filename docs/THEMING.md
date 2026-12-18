# RetroCC Theming & Overlay Guide / Настройка тем и оверлея

*Language / Язык: **[English](#english)** | **[Русский](#русский)***

<a id="english"></a>
*Language / Язык: [Русский](THEMING.md) | **English***

**RetroCC** supports theme customization at two levels:
1. **No recompilation (`profile.ini` + `config.ini` + `speakers.tsv` + fonts)** — for subtitle modders and players (`profile.ini` defines the game's base profile/theme and enables the `Game` theme, while `config.ini` stores user overrides; legacy `preset.ini` is supported as a fallback).
2. **`OverlayHooks` in C++ (`games/<game>/game_profile.cpp`)** — for profile authors when the built-in banner does not match a game's UI.

---

## 1. INI-Based Theming (`profile.ini` / `config.ini`)

Config files live at `<game_dir>/retrocc/profile.ini` *(optional; legacy `preset.ini` as fallback)* and `<game_dir>/retrocc/config.ini`. You can preview changes live in-game:
- **`F8`** — `Game` / `Default` / `Custom` theme selector, `Retro Pixelation` toggle, compact sliders with direct keyboard input, color pickers, keyboard navigation, live preview subtitle banner, game input capture, and **Save config.ini**.
- **`F10`** — hot-reload `config.ini` and all dictionaries.

### Key Theme Parameters

| Section | Key | Default (`default_rcc`) | Description |
|---|---|---|---|
| `[Appearance]` | `theme_mode` | `default` (`game` when preset exists) | Theme mode: `game` \| `default` \| `custom` |
| `[Appearance]` | `custom_use_game_hooks` | `1` | Use `OverlayHooks::on_draw_banner` in `custom` mode |
| `[Appearance]` | `style` | `modern` | `retro` (crisp pixel SVGA with chiseled glyph gradient & scanlines) or `modern` (smooth HD) |
| `[Appearance]` | `text_color` / `cc_color` | `#F2EDE4` / `#B8BCC4` | Subtitle text and `[CC]` hex colors (`#RRGGBB`) |
| `[Appearance]` | `text_opacity` | `0.96` | Subtitle text opacity (`0.10` – `1.00`) |
| `[Appearance]` | `custom_font` | *(empty)* | `.ttf`/`.otf` filename in `retrocc/fonts/` or full system font path |
| `[Appearance]` | `font_scale` | `1.0` | Text scale multiplier (`0.5` – `3.0`) |
| `[Appearance]` | `gameplay_y` / `movie_y` | `0.84` / `0.91` | Vertical banner anchor (`0.40` – `0.98`) |
| `[Appearance]` | `slide_animation` | `1` | Smooth slide-in motion (`1` = on, `0` = off) |
| `[Banner]` | `bg_opacity` | `0.68` | Background opacity (`0.0` – `1.0`) |
| `[Banner]` | `bg_color` | `#101214` | Banner fill color (`#RRGGBB`) |
| `[Banner]` | `border_top` / `border_bottom` | `#3A3F45` | Border color (`#RRGGBB`) |
| `[Banner]` | `glow` | `0.0` | Outer glow intensity (`0.0` – `1.0`; requires `soft_edges = 1`) |
| `[Banner]` | `soft_edges` | `0` | Feathered horizontal wings and outer glow (`1` = on, `0` = off) |
| `[Banner]` | `border_thickness` | `0.0` | Border width in px (`0.0` off – `4.0`) |
| `[Banner]` | `border_roughness` | `0.0` | Organic hammered border unevenness via value-noise (`0.0` solid – `1.0`) |
| `[Banner]` | `padding_x` / `padding_y` | `16.0` / `9.0` | Inner banner padding in px |
| `[Banner]` | `wing_ratio` / `rounding` | `0.0` / `6.0` | Feathered side-wing ratio (`0.0` = closed) and corner rounding in px |
| `[Subtitles]` | `cc_position` | `inline` | `[CC]` placement: `inline`, `top_center`, `top_left`, `top_right` |

### Speaker Colors (`speakers.tsv`)

`<game_dir>/retrocc/lang/<lang>/speakers.tsv` maps speaker IDs to display labels and `#RRGGBB` colors:

```tsv
speaker_id	display_label	color_hex
Hero	Hero	#E8C468
Guard	Guard	#7FA6C9
CC	CC	#CCCCD6
```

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

**2. Crimson Gothic (*Blood: Fresh Supply* style):**
```ini
[Banner]
bg_opacity       = 0.76
bg_color         = #120606
border_top       = #9E2921
border_bottom    = #3D0D0D
glow             = 0.35
soft_edges       = 1
border_thickness = 1.5
border_roughness = 0.0
```

**3. Forged Iron & Parchment (*Thief Gold* style):**
```ini
[Appearance]
slide_animation  = 0
custom_font      = C:\Windows\Fonts\pala.ttf

[Banner]
bg_opacity       = 0.74
bg_color         = #11161F
border_top       = #687078
border_bottom    = #32373C
glow             = 0.0
soft_edges       = 1
border_thickness = 2.2
border_roughness = 0.65

[Subtitles]
cc_position      = top_center
```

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
- **`BannerDrawCtx`** ([overlay_ui.hpp](../src/core/retrocc/overlay_ui.hpp)):
  `dl`, `kind` (`Subtitle` | `Hud` | `Document`), `retro`, `center_x`, `top_y`, `bottom_y`, `content_w`, `px_scale`, `alpha`.
- **`DocDrawCtx`**:
  `dl`, `retro`, `center_x`, `display_w`, `display_h`, `font_px`, `px_scale`, `font_regular`, `font_bold`, `doc` (`const DocCard*`).

Returning `false` from any hook falls back to the built-in renderer in [banner_renderer.cpp](../src/core/ui/banner_renderer.cpp).

---

## 3. Quick Readability & Presentation Checklist

- **Layout & HUD:** no line overflows the banner or overlaps key HUD elements (health, ammo, keys); tune `gameplay_y`, `movie_y`, `font_scale`, and `cc_position` as needed.
- **Concise SFX:** `[CC]` cues follow a consistent 2–3 word action style without spoilers, looped `*lp` samples, or overly long durations (cap `duration_sec` around `2.5`–`3.0` s).
- **Speakers & contrast:** all story/off-screen speakers map to `speakers.tsv` with readable `#RRGGBB` colors against `bg_color`.
- **Edge cases:** cutscene `.srt` sync, `Retro Pixelation` and `Game`/`Default`/`Custom` theme switching in `F8`, `Alt+Tab`, and resolution changes verified. See [docs/en/PORTING.md](PORTING.md#7-subtitle--sfx-pack-quality-checklist-pre-release) for the full pre-release checklist.

---

<a id="русский"></a>
*Language / Язык: **Русский** | [English](en/THEMING.md)*

В **RetroCC** оформление субтитров настраивается на двух уровнях:
1. **Без перекомпиляции (`profile.ini` + `config.ini` + `speakers.tsv` + шрифты)** — для моддеров субтитров и игроков (`profile.ini` задаёт базовый стиль игры и включает тему `Game`, а `config.ini` хранит пользовательские правки; legacy `preset.ini` поддерживается как fallback).
2. **Через `OverlayHooks` в C++ (`games/<game>/game_profile.cpp`)** — для авторов профилей, когда стандартная плашка не подходит под стиль игры.

---

## 1. Настройка темы через `profile.ini` / `config.ini` (без C++)

Файлы лежат в `<game_dir>/retrocc/profile.ini` *(опционально; legacy `preset.ini` как fallback)* и `<game_dir>/retrocc/config.ini`. Изменения можно проверять прямо в игре:
- **`F8`** — выбор темы (`Game` / `Default` / `Custom`), чекбокс `Retro Pixelation`, ползунки с прямым вводом чисел с клавиатуры, пипетки цветов, клавиатурная навигация, тестовая плашка предпросмотра, перехват мыши/клавиатуры от игры и сохранение `config.ini`.
- **`F10`** — горячая перезагрузка `config.ini` и словарей.

### Основные параметры темы

| Секция | Ключ | По умолчанию (`default_rcc`) | Описание |
|---|---|---|---|
| `[Appearance]` | `theme_mode` | `default` (`game` при наличии пресета) | Тема оформления: `game` \| `default` \| `custom` |
| `[Appearance]` | `custom_use_game_hooks` | `1` | Использовать `OverlayHooks::on_draw_banner` в режиме `custom` |
| `[Appearance]` | `style` | `modern` | `retro` (пиксельный SVGA-рендер с градиентом символов и сканлайнами) или `modern` (гладкий HD-рендер) |
| `[Appearance]` | `text_color` / `cc_color` | `#F2EDE4` / `#B8BCC4` | Цвета основного текста и `[CC]` (`#RRGGBB`) |
| `[Appearance]` | `text_opacity` | `0.96` | Непрозрачность текста субтитров (`0.10` – `1.00`) |
| `[Appearance]` | `custom_font` | *(пусто)* | Имя `.ttf`/`.otf` из `retrocc/fonts/` или путь к системному шрифту (например, `C:\Windows\Fonts\pala.ttf`) |
| `[Appearance]` | `font_scale` | `1.0` | Множитель размера текста (`0.5` – `3.0`) |
| `[Appearance]` | `gameplay_y` / `movie_y` | `0.84` / `0.91` | Вертикальный якорь плашки (`0.40` – `0.98`) |
| `[Appearance]` | `slide_animation` | `1` | Плавный сдвиг строк при появлении (`1` = вкл, `0` = выкл) |
| `[Banner]` | `bg_opacity` | `0.68` | Непрозрачность фона (`0.0` – `1.0`) |
| `[Banner]` | `bg_color` | `#101214` | Основной цвет фона плашки (`#RRGGBB`) |
| `[Banner]` | `border_top` / `border_bottom` | `#3A3F45` | Цвет рамки (`#RRGGBB`) |
| `[Banner]` | `glow` | `0.0` | Интенсивность внешнего свечения (`0.0` – `1.0`; работает при `soft_edges = 1`) |
| `[Banner]` | `soft_edges` | `0` | Мягкие размытые крылья и внешнее свечение (`1` = вкл, `0` = выкл) |
| `[Banner]` | `border_thickness` | `0.0` | Толщина рамки в пикселях (`0.0` выкл – `4.0`) |
| `[Banner]` | `border_roughness` | `0.0` | «Кованая» неровность рамки на value-noise (`0.0` ровная – `1.0` грубая) |
| `[Banner]` | `padding_x` / `padding_y` | `16.0` / `9.0` | Внутренние отступы плашки в пикселях |
| `[Banner]` | `wing_ratio` / `rounding` | `0.0` / `6.0` | Доля боковых крыльев (`0.0` = закрытая) и скругление углов в px |
| `[Subtitles]` | `cc_position` | `inline` | Позиция `[CC]`: `inline` (в общем баннере), `top_center`, `top_left`, `top_right` |

### Цвета говорящих (`speakers.tsv`)

В `<game_dir>/retrocc/lang/<lang>/speakers.tsv` задаются имена и цвета спикеров:

```tsv
speaker_id	display_label	color_hex
Hero	Герой	#E8C468
Guard	Стражник	#7FA6C9
CC	CC	#CCCCD6
```

**Советы по читаемости:**
- Для тёмного фона (`bg_color` яркости `< 0.15`) выбирайте пастельные/светлые оттенки `#RRGGBB` (яркость 65%–90%), иначе текст сольётся с тенью.
- Для `[CC]` при `cc_position != inline` отображаются компактные верхние плашки без боковых границ — удобно для стелс- и экшен-игр.

### Готовые рецепты `[Banner]`

**1. Нейтральный (`default_rcc`, встроенный):**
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

**2. Кроваво-готический (в духе *Blood: Fresh Supply*):**
```ini
[Banner]
bg_opacity       = 0.76
bg_color         = #120606
border_top       = #9E2921
border_bottom    = #3D0D0D
glow             = 0.35
soft_edges       = 1
border_thickness = 1.5
border_roughness = 0.0
```

**3. Кованое железо и пергамент (в духе *Thief Gold*):**
```ini
[Appearance]
slide_animation  = 0
custom_font      = C:\Windows\Fonts\pala.ttf

[Banner]
bg_opacity       = 0.74
bg_color         = #11161F
border_top       = #687078
border_bottom    = #32373C
glow             = 0.0
soft_edges       = 1
border_thickness = 2.2
border_roughness = 0.65

[Subtitles]
cc_position      = top_center
```

---

## 2. Кастомная отрисовка через `OverlayHooks` (C++)

Если игре нужна принципиально другая геометрия плашек или карточек документов (например, Sci-Fi терминал, рамка с уголками, свой фон свитков), профиль в `games/<game>/game_profile.cpp` может подключить `OverlayHooks` через `host.ui.set_hooks(...)`:

```cpp
#include <imgui.h>
#include "retrocc/overlay_ui.hpp"

// В init() профиля игры:
h.ui.set_hooks({
    .on_draw_banner = [](const retrocc::BannerDrawCtx& ctx) -> bool {
        // Например, заменяем только плашку документов или все плашки:
        if (ctx.kind != retrocc::BannerKind::Subtitle) return false; // fallback на встроенную

        const float half_w = ctx.content_w * 0.5f + 20.0f;
        const ImU32 bg = ImGui::ColorConvertFloat4ToU32({0.05f, 0.09f, 0.12f, 0.82f * ctx.alpha});
        const ImU32 br = ImGui::ColorConvertFloat4ToU32({0.25f, 0.78f, 0.85f, 0.90f * ctx.alpha});
        ctx.dl->AddRectFilled({ctx.center_x - half_w, ctx.top_y},
                              {ctx.center_x + half_w, ctx.bottom_y}, bg, 4.0f);
        ctx.dl->AddRect({ctx.center_x - half_w, ctx.top_y},
                        {ctx.center_x + half_w, ctx.bottom_y}, br, 4.0f, 0, 1.5f);
        return true; // true = отрисовано хуком, встроенный рендер пропускается
    },
    .on_draw_doc = [](const retrocc::DocDrawCtx& ctx) -> bool {
        // Верните true, чтобы полностью заменить карточку документа (ctx.doc->title / body)
        return false;
    },
});
```

### Поля контекстов
- **`BannerDrawCtx`** ([overlay_ui.hpp](../src/core/retrocc/overlay_ui.hpp)):
  `dl`, `kind` (`Subtitle` | `Hud` | `Document`), `retro`, `center_x`, `top_y`, `bottom_y`, `content_w`, `px_scale`, `alpha`.
- **`DocDrawCtx`**:
  `dl`, `retro`, `center_x`, `display_w`, `display_h`, `font_px`, `px_scale`, `font_regular`, `font_bold`, `doc` (`const DocCard*`).

Возврат `false` из любого коллбэка передаёт управление стандартному рендереру [banner_renderer.cpp](../src/core/ui/banner_renderer.cpp).

---

## 3. Быстрый чеклист читаемости и оформления перед релизом

- **Вёрстка и HUD:** ни одна реплика не выходит за границы плашки и не перекрывает ключевые элементы HUD (здоровье, патроны, ключи); при необходимости подберите `gameplay_y`, `movie_y`, `font_scale` и `cc_position`.
- **Лаконичность SFX:** `[CC]`-подсказки выдержаны в едином стиле длиной 2–3 слова без спойлеров и длинных затухающих хвостов (длительность `<= 3.0` с, без `*lp`-лупов).
- **Говорящие и контраст:** все сюжетные и закадровые реплики привязаны к `speakers.tsv` с контрастными `#RRGGBB` цветами под выбранный `bg_color`.
- **Граничные случаи:** проверены кат-сцены (`.srt`), переключение `Retro Pixelation` и тем `Game`/`Default`/`Custom` в `F8`, сворачивание (`Alt+Tab`) и смена разрешения экрана. Полный чеклист перед релизом пакета см. в [docs/PORTING.md](PORTING.md#7-чеклист-качества-пакета-субтитров-и-sfx-перед-релизом).
