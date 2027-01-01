# Настройка тем и кастомизация оверлея в RetroCC

*Язык / Language: [English](../en/THEMING.md) | **Русский***

← [README](../../README.ru.md) · [Игры](GAMES.md) · [Быстрый старт](QUICKSTART.md) · [Портирование](PORTING.md) · [Инструменты](TOOLS.md) · **Темы** · [Справочник](REFERENCE.md)

## Содержание
- [1. Настройка темы через `profile.ini` / `config.ini` (без C++)](#1-настройка-темы-через-profileini--configini-без-c)
  - [Полный справочник ключей `config.ini`](#полный-справочник-ключей-configini-по-srccoreruntimeconfigcpp)
  - [Цвета говорящих (`speakers.tsv`)](#цвета-говорящих-speakerstsv)
  - [Готовые рецепты `[Banner]`](#готовые-рецепты-banner)
- [2. Кастомная отрисовка через `OverlayHooks` (C++)](#2-кастомная-отрисовка-через-overlayhooks-c)
- [3. Визуальный чеклист](#3-визуальный-чеклист)

Оформление субтитров в RetroCC устроено в два уровня:
1. **Без перекомпиляции (`profile.ini` + `config.ini` + `speakers.tsv` + шрифты)** — для моддеров субтитров и игроков (`profile.ini` задаёт базовый профиль/тему игры и включает тему `Game`, а `config.ini` хранит пользовательские правки; legacy `preset.ini` поддерживается как fallback).
2. **`OverlayHooks` на C++** — для профилей игр, которым нужна своя геометрия плашек или карточек документов (`games/<game>/game_profile.cpp`).

---

## 1. Настройка темы через `profile.ini` / `config.ini` (без C++)

Файлы лежат в `<game_dir>/retrocc/profile.ini` *(опционально; legacy `preset.ini` как fallback)* и `<game_dir>/retrocc/config.ini`. Изменения можно проверять прямо в игре:
- **`F8`** открывает визуальный редактор (включая **«Ретро-стиль»**, переключение тем **`Game` / `Default` / `Custom`**, пипетки цветов и кнопки **«Сбросить к профилю игры»** / **«Сбросить к стандартной»** в режиме `Custom`).
- **`F10`** мгновенно перечитывает `profile.ini`, `config.ini` и словари без перезапуска игры *(исключение: смена `custom_font` требует перезапуска игры для пересборки атласа шрифтов)*.

> **Важно:** `config.ini` перекрывает `profile.ini`. При проверке правок `profile.ini` через `F10` помните, что уже записанные в `config.ini` ключи (или `theme_mode = custom`) имеют приоритет над `profile.ini`.

### Полный справочник ключей `config.ini` (по `src/core/runtime/config.cpp`)

#### `[General]`
- `lang = en` — папка языка в `retrocc/lang/<lang>/`
- `ui_lang = en` — язык интерфейса меню `F8` (`en` | `ru`)
- `profile =` *(закомментировано = auto)* — принудительное имя профиля игры

#### `[Appearance]`
- `theme_mode = default` — активная тема (`game` | `default` | `custom`; *автоматически переключается на `game` при первом запуске, если есть `profile.ini` или игровой хук баннера*)
- `custom_use_game_hooks = 1` — использовать игровые `OverlayHooks` в режиме `custom` (`1` | `0`)
- `style = modern` — стиль шрифта и подложки (`retro` — пиксельный SVGA | `modern` — гладкий HD)
- `font_scale = 1.0` — масштаб текста и UI (`0.5` .. `3.0`)
- `custom_font =` — имя `.ttf`/`.otf` из `retrocc/fonts/`, относительный путь от `<game_dir>/` или системный шрифт Windows *(требует перезапуска игры; по `F10` не перечитывается)*
- `gameplay_y = 0.84` / `movie_y = 0.91` — вертикальный якорь (`0.40` .. `0.98`)
- `text_align = center` — выравнивание текста (`center` | `left`; 2-я и следующие строки всегда обтекают под именем спикера)
- `max_lines = 5` — максимум одновременных реплик (`1` .. `10`; отдельные верхние `[CC]` считаются отдельно)
- `max_wrapped_lines = 0` — максимум визуальных строк с учётом переносов (`0` = без ограничения, `1` .. `20`; используется сбалансированный перенос, старые реплики скрываются целиком, а самая свежая при превышении лимита усекается с `…`)
- `slide_animation = 1` — плавный сдвиг строк при появлении/затухании (`1` | `0`)
- `text_color = #F2EDE4` — цвет текста реплик (`#RRGGBB`)
- `cc_color = #B8BCC4` — цвет звуковых ремарок `[CC]` (`#RRGGBB`)
- `source_color = #9E9E9E` — цвет сноски `(Источник)` (`#RRGGBB`)
- `hud_color = #E6C25A` — цвет HUD-уведомлений и заголовков документов (`#RRGGBB`)
- `text_opacity = 0.96` — непрозрачность текста (`0.10` .. `1.00`)
- `text_weathering = 0` — эффект потёртых/состаренных глифов (`1` | `0`)

#### `[Banner]`
- `bg_opacity = 0.68` — непрозрачность фона плашки (`0.0` .. `1.0`)
- `bg_color = #101214` — цвет фона (`#RRGGBB`)
- `border_top = #3A3F45` / `border_bottom = #3A3F45` — верхний блик и нижняя тень рамки (`#RRGGBB`)
- `glow = 0.0` — интенсивность внешнего свечения (`0.0` .. `1.0`)
- `soft_edges = 0` — мягкое затухание краёв (`1` | `0`)
- `border_thickness = 0.0` — толщина рамки в пикселях (`0.0` .. `4.0`)
- `border_roughness = 0.0` — неровность/«рваность» краёв рамки (`0.0` .. `1.0`)
- `padding_x = 16.0` (`4.0` .. `64.0`), `padding_y = 9.0` (`2.0` .. `32.0`) — внутренние отступы в пикселях
- `max_width = 1.04` (`0.50` .. `1.60`) — максимальная ширина переноса текста как доля высоты экрана (в стиле Source `500/480`)
- `wing_ratio = 0.0` — доля ширины градиентных «крыльев» по бокам (`0.0` .. `0.60`)
- `rounding = 6.0` — скругление углов для сплошных плашек (`0.0` .. `16.0`)
- `scanline_opacity = 0.24` — плотность сканлайнов в стиле `retro` (`0.0` .. `1.0`)

#### `[Subtitles]`
- `enabled = 1` — главный выключатель субтитров (`1` | `0`)
- `show_speaker = 1` — показывать имя говорящего (`1` | `0`)
- `show_quote_sources = 1` — показывать сноски `(Источник)` (`1` | `0`)
- `enable_enemies = 1` — боевые выкрики врагов (`priority == 2`, `1` | `0`)
- `enable_announcer = 1` — реплики диктора/объявлений (`priority == 3`, `1` | `0`)
- `enable_cc = 1` — звуковые эффекты `[CC]` (`1` | `0`)
- `cc_position = inline` — позиция `[CC]` (`inline` | `top_center` | `top_left` | `top_right`)
- `enable_directional = 1` — стрелки направления `◄` / `►` (`1` | `0`; экспериментально, скрыто из `F8`; глифы `U+25C4`/`U+25BA` включены в `kGlyphRanges`)
- `enable_hud_pickups = 1` — HUD-уведомления о подборе (`1` | `0`)
- `tail_ms = 1200` — добавка к длительности показа после окончания фразы в мс (`0` .. `5000`)

#### `[Audio]`
- `max_distance = 0.0` — максимальный радиус слышимости 3D-звуков (`0.0` = без ограничения; отсекает только `priority < 7`, сюжетные диалоги сохраняются)
- `distance_fade = 0` — плавно снижать альфу (`1.0` → `0.35`) между `0.5 * max_distance` и `max_distance` для не-сюжетных звуков (`priority < 7`, `1` | `0`)
- `clear_on_stop = 1` — гасить субтитр при принудительной остановке звука (`1` | `0`)

#### `[Controls]`
- `enable_f8_menu = 1` — включить меню `F8` (`1` | `0`)
- `enable_f10_reload = 1` — включить перезагрузку `F10` (`1` | `0`)
*(Сами клавиши `F8` и `F10` зашиты в `overlay_ui.cpp` и через INI не переназначаются.)*

#### `[Input]`
- `overlay_cursor = auto` — режим курсора в `F8` (`auto` | `system` | `software`)
- `restore_cursor_pos = 1` — возвращать курсор на позицию до `F8` при закрытии (`1` | `0`)
- `block_game_mouse_buttons = 1` — скрывать клики мыши от игры при открытом `F8` (`1` | `0`)

#### `[Debug]`
- `log_unmatched_crc = 0` — писать ненайденные CRC32/FP аудио в `retrocc.log` (`1` | `0`)
- `mouse_debug_log = 0` — логировать диагностику захвата мыши в `F8` (`1` | `0`)

*(Поддерживаемые устаревшие алиасы ключей в `config.cpp`: `banner_bg`/`banner_bg_color`, `banner_border_top`, `banner_border_bot`, `banner_border_color` [задаёт сразу верх и низ], `banner_glow`, `banner_soft_edges`, `banner_border_width`, `banner_padding_x`/`banner_pad_x`, `banner_padding_y`/`banner_pad_y`, `banner_max_width`, `banner_wing_ratio`, `banner_rounding`, `banner_scanline_opacity`, `enable_directional_cc`, `ttl_tail_ms`, `max_audio_distance`, `clear_on_audio_stop`.)*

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

**2. Кроваво-готический (*Blood: Fresh Supply* — `games/blood_fs/assets/retrocc/profile.ini`):**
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

**3. Кованое железо и пергамент (*Thief Gold* — `games/thief_gold/assets/retrocc/profile.ini`):**
```ini
[Appearance]
style            = modern
custom_font      = pala.ttf ; системный Palatino или свой .ttf в <game_dir>/retrocc/fonts/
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

### Автономный превьюер оформления (`retrocc_preview.exe`)

Чтобы подбирать шрифты, переносы, цвета и геометрию плашки без запуска игры, соберите цель с флагом `-DRETROCC_BUILD_PREVIEW=ON`:

```powershell
cmake --preset x64-msvc -DRETROCC_BUILD_PREVIEW=ON
cmake --build --preset x64-msvc --target retrocc_preview --parallel
```

Запустите `build_x64\Release\retrocc_preview.exe` (Win32 + DX11). Внутри доступны демонстрация **`Showcase`**, перетаскивание фонового скриншота, **6 готовых шаблонов** (`Default`, `Cinema Minimal`, `Retro Pixel`, `Forged Dark`, `Tactical HUD`, `High Contrast`), быстрые настройки **`Formatting & Layout`** и кнопка **`Copy INI`** для копирования готовых секций `[Appearance]` / `[Banner]` в `profile.ini` или `config.ini`.

---

## 2. Кастомная отрисовка через `OverlayHooks` (C++)

Если игре нужна принципиально другая геометрия плашек или карточек документов, профиль в `games/<game>/game_profile.cpp` может подключить `OverlayHooks` через `host.ui.set_hooks(...)`:

```cpp
#include <imgui.h>
#include "retrocc/overlay_ui.hpp"

// В init() профиля игры:
h.ui.set_hooks({
    .on_draw_banner = [](const retrocc::BannerDrawCtx& ctx) -> bool {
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
- **`BannerDrawCtx`** ([overlay_ui.hpp](../../src/core/retrocc/overlay_ui.hpp)):
  `dl`, `kind` (`Subtitle` | `Hud` | `Document`), `retro`, `center_x`, `top_y`, `bottom_y`, `content_w`, `px_scale`, `alpha`.
- **`DocDrawCtx`**:
  `dl`, `retro`, `center_x`, `display_w`, `display_h`, `font_px`, `px_scale`, `font_regular`, `font_bold`, `doc` (`const DocCard*`).

Возврат `false` из любого коллбэка передаёт управление стандартному рендереру [banner_renderer.cpp](../../src/core/ui/banner_renderer.cpp).

---

## 3. Визуальный чеклист

- **Вёрстка и HUD:** ни одна реплика не выходит за границы плашки и не перекрывает ключевые элементы HUD (здоровье, патроны, ключи); при необходимости подберите `gameplay_y`, `movie_y`, `font_scale` и `cc_position`.
- **Говорящие и контраст:** все сюжетные и закадровые реплики привязаны к `speakers.tsv` с контрастными `#RRGGBB` цветами под выбранный `bg_color`.
- **Граничные случаи:** проверены переключение **«Ретро-стиля»** и тем `Game`/`Default`/`Custom` в `F8`, сворачивание (`Alt+Tab`) и смена разрешения экрана. Полный чеклист перед релизом пакета см. в [PORTING.md](PORTING.md#7-чеклист-качества-пакета-субтитров-и-sfx-перед-релизом).
