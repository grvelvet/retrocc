# RetroCC (v1.3.0)

*Language / Язык: **[English](#english)** | **[Русский](#русский)***

<a id="english"></a>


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

See [docs/PORTING.md](docs/PORTING.md) for the full guide on finding hardcoded strings, audio (`CRC32` / `sfx_id` / `resource_name`), textures, cutscenes, and render backends.
For theme customization (`config.ini` + `OverlayHooks`), see [docs/THEMING.md](docs/THEMING.md).

---

<a id="русский"></a>


Модульный C++23 оверлей субтитров (Closed Captions + локализация озвучки, видеороликов и HUD-уведомлений) для игр без модификации оригинальных ресурсов.

## Архитектура

```
RetroCC/
├── src/
│   ├── core/                  # Независимое от игры ядро (очередь, кулдауны, словари, ImGui-оверлей, ProfileHost, config)
│   └── backends/
│       ├── input/             # Изоляция мыши/клавиатуры DirectInput8 + Win32 для меню F8
│       ├── proxy/             # Прокси-DLL для автозагрузки (version_dll/, dinput8_dll/, winmm_dll/)
│       ├── render/            # Рендер-бэкенды: auto/ (DX11+DX9+DX8+GL+Vulkan), dx11/, dx9/, dx8/, gl/, vulkan/
│       └── hooks/             # Аудио- и медиа-сенсоры: openal/, dsound/, miles/, xaudio2/, waveout/, media/
├── games/
│   ├── _template/             # Минимальный шаблон для создания профиля игры
│   └── <game_profile>/        # Профиль конкретной игры
├── tests/                     # Юнит-тесты ядра (CTest)
└── tools/
│   ├── dict_tool.py           # CLI/TUI-комбайн для моддеров: init, build (архивы + ASR), check --fix, probe
│   ├── align_srt.py           # Выравнивание и VAD-привязка таймингов .srt
│   ├── validate_tsv.py        # Валидатор словарей subtitles.tsv (8–9 колонок)
    ├── fingerprint_audio.py   # Генератор 64-битных аудио-отпечатков (WAV/OGG/MP3/CRF)
    ├── check_isolation.py     # Проверка изоляции src/core/ и профилей games/
    └── package_release.py     # Упаковщик релизного .zip архива
```

---

## Быстрый старт для моддеров субтитров

Все пользовательские файлы лежат рядом с игрой в `<game_dir>/retrocc/`:

```
<game_dir>/retrocc/
├── PACK_VERSION           # Опциональная версия пака субтитров (отображается в F8, логе и архиве)
├── profile.ini            # Опциональный профиль игры (загружается до config.ini)
├── config.ini             # Пользовательские настройки (создаётся автоматически при первом запуске)
└── lang/<lang>/           # Например: en, ru, de (переключается в меню F8)
    ├── subtitles.tsv      # Реплики и [CC] по CRC32 / sfx_id / resource_name (+ опц. fingerprint)
    ├── fingerprints.tsv   # Опциональные 64-битные аудио-отпечатки (фоллбэк к CRC32)
    ├── speakers.tsv       # Имена и цвета говорящих (опционально: speaker_id, display_label, #RRGGBB)
    ├── ui.tsv             # Локализация HUD-уведомлений (опционально)
    ├── docs.tsv           # Карточки документов/записок (опционально)
    └── movies/*.srt       # Субтитры видеороликов
```

### Горячие клавиши в игре
- **`F8`** — 3-вкладочное меню настроек (`Субтитры` / `Внешний вид` с темами `Game` / `Default` / `Custom`, `Retro Pixelation`, пипетками цветов и `Border Width` / `Отладка`, переключение `UI: EN/RU`, ввод значений с клавиатуры, тестовая плашка предпросмотра, перехват ввода от игры, сохранение `config.ini`) и живая таблица **`Audio Log`** (120 записей, фильтр `HIT`/`MISS`, источник совпадения `CRC`/`ID`/`RES`/`FP`, поиск)
- **`F10`** — горячая перезагрузка `config.ini` и всех словарей без перезапуска игры

### Формат `subtitles.tsv`

Кодировка **UTF-8**, 8 столбцов через `Tab` (первая строка — заголовок):

| Колонка | Описание | Пример |
|---|---|---|
| `crc32_u8` | CRC32 сырых PCM-данных из аудио-буфера (или `-`/`0` при поиске по ID/имени) | `1234abcd` |
| `sfx_id` | Числовой ID звука в игре | `1001` |
| `sfx_define` | Символьное имя звука или имя ресурса (`resource_name`) | `SFX_HERO_01` |
| `speaker` | Идентификатор говорящего (задаётся в `speakers.tsv`, или `CC` для ремарок) | `Hero` |
| `duration_sec` | Длительность показа в секундах | `3.200` |
| `priority` | Приоритет вытеснения (`10` — главный герой, `8` — боссы, `5` — NPC, `2` — враги, `1` — `CC`) | `10` |
| `text_en` | Оригинальный текст (пусто для `CC`) | `Watch your step.` |
| `text_ru` | Целевой текст или `[Ремарка]`. Хвост ` (Источник)` подсвечивается приглушённо | `Смотри под ноги.` |

### Поиск звуков без перекомпиляции

1. Нажмите **`F8`** → включите **`Log Unmatched Audio`** (или `log_unmatched_crc = 1` в `config.ini`).
2. Смотрите пойманные хеши/отпечатки прямо во вкладке **`Audio Log`** в меню **`F8`** или в `<game_dir>/retrocc.log`.
3. Добавьте строку в `subtitles.tsv` и нажмите **`F10`** для мгновенной проверки в игре.

### Валидация словаря

```powershell
python tools/validate_tsv.py "<game_dir>\retrocc\lang\ru\subtitles.tsv" --speakers "<game_dir>\retrocc\lang\ru\speakers.tsv"
```

### Основные параметры `config.ini`

При первом запуске `retrocc/config.ini` создаётся автоматически, а лог пишется в `<game_dir>/retrocc.log`.

- `lang = en` — папка языка в `retrocc/lang/<lang>/`
- `theme_mode = default` — тема оформления (`game` | `default` | `custom`)
- `style = modern` — `retro` (пиксельный SVGA) или `modern` (гладкий HD)
- `font_scale = 1.0` — масштаб шрифта (`0.5 .. 2.5`)
- `bg_opacity = 0.68` — непрозрачность подложки (`0.0 .. 1.0`)
- `text_opacity = 0.96` — непрозрачность текста субтитров (`0.10 .. 1.00`)
- `gameplay_y = 0.84` / `movie_y = 0.91` — вертикальное положение субтитров (`0.40 .. 0.98`)
- `show_speaker = 1` / `show_quote_sources = 1` — показывать имя говорящего и сноски `(Источник)`
- `enable_enemies = 1`, `enable_announcer = 1`, `enable_cc = 1`, `enable_directional_cc = 1`, `enable_hud_pickups = 1`
- `clear_on_audio_stop = 1` — плавно убирать субтитр при принудительной остановке звука (Quick Load / смерть / меню)
- `enable_f8_menu = 1`, `enable_f10_reload = 1`
- `max_distance = 0.0` — порог дистанции 3D-звуков (`0` = без ограничения)
- `log_unmatched_crc = 0` — логировать нераспознанные CRC32 аудио в `retrocc.log`
- `custom_font =` — путь к своему `.ttf` шрифту (относительно папки игры или абсолютный)

---

## Сборка из исходников (x86 / x64) и тесты

Требуются CMake >= 3.25, Ninja и компилятор C++23 (`clang++` из LLVM-MinGW или MSVC).

```powershell
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
cmake --build build_x64
ctest --test-dir build_x64 --output-on-failure
```

Все сборки складываются в `build_x64` (для 64-битных игр) или `build_x86` (для 32-битных игр). При смене профиля достаточно переконфигурировать нужную папку с `-DRETROCC_GAME=<profile>`.

Опция `RETROCC_RENDER`: `auto` (DX11 + DX9 + DX8 + OpenGL + Vulkan в одной прокси-DLL, по умолчанию), `dx11`, `dx9`, `dx8`, `gl`, `vulkan`.

Упаковка релиза в `.zip`:
```powershell
python tools/package_release.py --game-dir "<game_dir>" --game-name <profile>
```

---

## Добавление нового игрового профиля

1. Скопируйте `games/_template` в `games/<my_game>`.
2. В `games/<my_game>/CMakeLists.txt` выберите `PROXY` (`version` | `winmm` | `dinput8`) и `HOOKS` (`openal` | `dsound` | `miles` | `xaudio2` | `waveout` | `media`) через `retrocc_add_game_dll(...)` (без `SOURCES` подключится общий Zero-C++ `generic_profile.cpp`).
3. В `games/<my_game>/assets/retrocc/profile.ini` задайте `[Profile]` (`name`, `target_exe`, `hooks`, параметры видео) и тему оформления; для нестандартных хуков в память добавьте `game_profile.cpp` в `SOURCES`.
4. Соберите командой `cmake -S . -B build_x64 -DRETROCC_GAME=<my_game> && cmake --build build_x64 --config Release` (для 32-битных игр — `build_x86`).

Подробное руководство по поиску захардкоженных реплик, аудио (`CRC32` / `sfx_id` / `resource_name`), текстур, кат-сцен и добавлению новых рендер-бэкендов см. в [docs/PORTING.md](docs/PORTING.md).
Практические правила «как надо и как не надо делать» см. в [docs/BEST_PRACTICES.md](docs/BEST_PRACTICES.md).
Гайд по настройке тем оформления (`config.ini` + `OverlayHooks`) см. в [docs/THEMING.md](docs/THEMING.md).
