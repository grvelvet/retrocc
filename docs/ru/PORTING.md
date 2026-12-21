# Руководство по портированию RetroCC

*Язык / Language: [English](../en/PORTING.md) | **Русский***

← [README](../../README.ru.md) · [Игры](GAMES.md) · [Быстрый старт](QUICKSTART.md) · **Портирование** · [Инструменты](TOOLS.md) · [Темы](THEMING.md)

> Нужен быстрый пошаговый старт за 10 минут? Начните с [QUICKSTART.md](QUICKSTART.md).

## Содержание
- [Сборка из исходников (`x64` / `x86`)](#сборка-из-исходников-x64--x86)
- [1. Поиск реплик, аудио и подводные камни](#1-поиск-реплик-аудио-и-подводные-камни)
  - [1.1. Время на прочтение (TTL), приоритеты, кулдауны и `[CC]`](#11-время-на-прочтение-ttl-приоритеты-кулдауны-и-cc)
  - [1.2. Оформление, шрифты и перевод на другие языки](#12-оформление-шрифты-и-перевод-на-другие-языки)
- [2. Захардкоженный текст, кат-сцены, форматы словарей и минимальный шаблон](#2-захардкоженный-текст-кат-сцены-форматы-словарей-и-минимальный-шаблон)
- [3. Рендер-бэкенды (`src/backends/render/`)](#3-рендер-бэкенды-srcbackendsrender)
- [4. Прокси-DLL, совместимость с модами и горячие клавиши](#4-прокси-dll-совместимость-с-модами-и-горячие-клавиши)
- [5. Структура игрового модуля и рантайм-дерево](#5-структура-игрового-модуля-и-рантайм-дерево)
- [6. Чеклист отладки](#6-чеклист-отладки)
- [7. Чеклист качества пакета субтитров и SFX (перед релизом)](#7-чеклист-качества-пакета-субтитров-и-sfx-перед-релизом)
- [8. Инструменты для моддеров и сборки (`tools/`)](#8-инструменты-для-моддеров-и-сборки-tools)
- [9. Работа с ИИ-агентами (рекомендуется)](#9-работа-с-ии-агентами-рекомендуется)

RetroCC спроектирован как модульный оверлей: ядро (`src/core/`) не зависит от конкретной игры и общается с ней через события (`AudioEvent`, `MediaEvent`, `DocumentEvent`, `UiTextEvent`). При портировании на новую игру настраиваются **три слоя**: прокси-загрузка, сенсоры (аудио/текст/видео) и рендер-бэкенд.

### Два способа подключить игру
- **Zero-C++ (для типовых игр на OpenAL / DirectSound / Miles / XAudio2 / WaveOut + видео):** скопируйте `games/_template/` в `games/<game>/`, укажите в `CMakeLists.txt` только `PROXY` и `HOOKS` без `SOURCES` (подключится общий `generic_profile.cpp`), а имя процесса, настройки роликов и тему задайте в `assets/retrocc/profile.ini`. *Примечание:* Zero-C++ означает, что писать код на C++ не нужно, однако сборка прокси-DLL через CMake всё равно требуется (если не используется готовый бинарник).
- **Гибридный профиль (C++ + `profile.ini`):** если нужны нестандартные хуки в память, `FallbackResolver`, `NativeSubsSensor` или кастомная геометрия `OverlayHooks`, добавьте `game_profile.cpp` / свои сенсоры в `SOURCES`, оставив оформление в `profile.ini`.

---

## Сборка из исходников (`x64` / `x86`)

Требуются **CMake >= 3.25**, **Ninja** + **LLVM-MinGW** (или Visual Studio MSVC) и **Git**. Быстрая установка тулчейна на Windows одной командой:
```powershell
winget install Kitware.CMake Ninja-build.Ninja MartinStorsjo.LLVM-MinGW.UCRT Git.Git Python.Python.3.13
```
При первой конфигурации `FetchContent` скачивает `safetyhook` (`v0.7.0`), `zydis`, `imgui` (`c84ec1e`) и `vulkan_headers` (`v1.3.296`) — отдельная установка DirectX SDK или Vulkan SDK не нужна.

**Вариант 1 — сборка и тесты одной командой (`build.bat`):**
```powershell
.\build.bat x64 _template        # 64-bit LLVM-MinGW + Ninja -> build_x64/
.\build.bat x86 my_game          # 32-bit LLVM-MinGW + Ninja -> build_x86/
.\build.bat x86-msvc my_game dx9 # 32-bit MSVC + явный рендер-бэкенд
```

**Вариант 2 — напрямую через `CMakePresets.json` (`x64`, `x86`, `x64-msvc`, `x86-msvc`):**
```powershell
cmake --preset x64 -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
cmake --build --preset x64 --parallel
ctest --preset x64
```

- **Готовая DLL:** `build_<arch>/<proxy>.dll` (`x64` / `x86`) или `build_<arch>/Release/<proxy>.dll` (`x64-msvc` / `x86-msvc`).
- **Переключение Ninja ↔ MSVC:** перед сменой генератора для той же разрядности удалите `build_<arch>/CMakeCache.txt`.
- **Проверка изоляции слоёв:** `python -B tools/check_isolation.py`.

---

## 1. Поиск реплик, аудио и подводные камни

### Вариант А: Через рантайм (без распаковки архивов)
1. В меню **`F8`** включите **`Log Unmatched Audio`** (или `log_unmatched_crc = 1` в `retrocc/config.ini`).
2. Пройдите нужный эпизод и откройте вкладку **`Audio Log`** в **`F8`** или файл `<game_dir>/retrocc.log`:
   ```text
   audio: unmatched crc=0x1234abcd fp=0x0123456789abcdef fmt=22050Hz/1ch/16bit dur=1420ms rel=false dist=0
   ```
3. Добавьте строку в `retrocc/lang/<lang>/subtitles.tsv` и нажмите **`F10`** для мгновенной проверки в игре.

### Вариант Б: Статический разбор ресурсов (`.pak`, `.wad`, `.grp`, `.zip`, `.bsa`, `.rff`, `.crf`)
- **Знайте формат архивов игры:** `python tools/dict_tool.py probe "<game_dir>"` даёт эвристические подсказки по расширениям (и проверяет `.pak` на сигнатуру ZIP). Поскольку `.pak` различается от движка к движку, а `.fsb`/`.bnk` относятся к аудио-middleware, перед распаковкой проверьте реальный движок и формат контейнера игры.
- **Важен декодированный PCM:** `CRC32` в `subtitles.tsv` считается именно по **декодированным PCM-байтам**, попадающим в аудиобуфер (`alBufferData`, `IDirectSoundBuffer::Unlock`, `IXAudio2SourceVoice::SubmitSourceBuffer`, `waveOutWrite`), а не по сжатым `.ogg`/`.mp3` на диске.
- **Многоуровневый поиск (`Dictionary::find_sound`):** `crc32` -> `sfx_id` -> `resource_name` (точный lowercase, затем имя файла без расширения) -> 64-битный аудио-отпечаток `fingerprint` (расстояние Хэмминга `<= 8` бит). При разных декодерах/ресемплинге опирайтесь на `sfx_id`/`resource_name` (`FallbackResolver`) или `fingerprint`.
- **Единицы дистанции:** подберите `max_distance` в `profile.ini` или `config.ini` под масштаб мира игры (`0` отключает отсечение по расстоянию).
- **Аудио-API:** `OpenALSensor` сам находит и подгружает локальный `OpenAL32.dll` / `soft_oal.dll` или `wrap_oal.dll` (моно-буферы идут как SFX, стерео — как `MediaEvent::SyncAudio`); `DirectSoundSensor` поддерживает `DuplicateSoundBuffer`, 3D-позиционирование и `SetVolume`/`SetPan`; `MilesSensor` перехватывает `mss32.dll`; `XAudio2Sensor` поддерживает **XAudio2 `2.8` / `2.9`**; `WaveOutSensor` перехватывает `winmm.dll`.

---

### 1.1. Время на прочтение (TTL), приоритеты, кулдауны и `[CC]`

- **Формула TTL (`dictionary.cpp`):**
  $$\text{TTL} = \text{clamp}(\max(\text{duration\_sec} \times 1000 + \text{tail\_ms},\; \text{utf8\_chars} \times 50),\; 1500,\; 30000)\text{ мс}$$
  По умолчанию `tail_ms = 1200` (`[Subtitles]`), `fade-in` = `130 мс`, `fade-out` = `320 мс`, HUD-уведомления = `2600 мс` (до `3` строк, защита от покадрового повтора `350 мс`).
- **Очередь и вытеснение (`SubtitleManager`):** до `kMaxLines = 5` строк; при заполнении вытесняется строка с минимальным приоритетом, если `victim->priority <= incoming.priority`.
- **Фокус диалога (Dialogue focus):** пока активна (не затухает) любая строка с `priority >= 7`, новые не-`CC` строки с `priority <= 5` пропускаются; при появлении строки с `priority >= 7` существующие не-`CC` строки с `priority <= 5` плавно гаснут (`320 мс`). Строки с `priority == 6` (тревога/бой) и `CC` не блокируются и не гасятся.
- **Кулдауны:** `priority >= 8` (`2000 мс` на CRC/ID), `priority == 3` / `Announcer` (`10000 мс`), `priority == 4` (`30000 мс`), `5..7` (`6000 мс`), `priority <= 2` / `CC` (`3500 мс` на одинаковый текст + лимит `2500 мс` на спикера при `priority == 2`).
- **Ремарки `[CC]`:** используйте `speaker = CC`, `priority = 1`, пустой `text_en` и краткое действие в квадратных скобках `[Скрип двери]` в 8-й колонке (`text_ru`). Примечание: `enable_directional` (`◄` / `►`) сохранён в `config.ini` / `profile.ini`, но скрыт из `F8` и пока экспериментальный (3D-панорамирование нестабильно в старых движках, а глифы `U+25C4`/`U+25BA` пока не включены в `kGlyphRanges`).

---

### 1.2. Оформление, шрифты и перевод на другие языки

Настройка тем (`retro`/`modern`, цвета, `custom_font`, `OverlayHooks`) вынесена в [THEMING.md](THEMING.md).

- **Поддерживаемые диапазоны глифов (`kGlyphRanges` в `overlay_ui.cpp`):**
  - Basic Latin и Latin-1 Supplement (`0x0020–0x00FF`)
  - Latin Extended-A (`0x0100–0x017F` — польский, чешский, венгерский, балтийские языки и др.)
  - Кириллица и Cyrillic Supplement (`0x0400–0x052F`)
  - Типографская пунктуация (`0x2010–0x203A`) и знак `№` (`0x2116`)
  *(Для CJK/иероглифов или RTL-языков нужно расширить `kGlyphRanges` и подключить соответствующий `.ttf` через `custom_font`.)*
- **Перевод на третий язык (например, `pl`, `de`, `es`):**
  Создайте `<game_dir>/retrocc/lang/<код>/` и выберите язык в `F8` (или `lang = <код>` в `config.ini`). В `subtitles.tsv` 7-я колонка (`text_en`) — это **оригинал/фоллбэк**, а 8-я колонка (`text_ru`) — **целевой перевод** для любой активной папки `lang/<код>/` (несмотря на историческое имя заголовка `text_ru`, именно она выводится для польского, немецкого и любых других языков).

---

## 2. Захардкоженный текст, кат-сцены, форматы словарей и минимальный шаблон

### Текст в `.exe` и на текстурах
- **Строки в `.exe`/`.dll`:** найдите XREFs в Ghidra/IDA/x64dbg, перехватите функцию вывода HUD в `games/<game>/`, отправьте `UiTextEvent` и переведите через `ui.tsv`.
- **Текст на текстурах:** перехватывайте событие подбора (`UiTextEvent`) или загрузку текстуры (`DocumentEvent` + `docs.tsv`).

### Видеоролики (`.srt`)
- `MovieSubsSensor` отслеживает открытие/закрытие видео и отправляет `MediaEvent::Open`.
- **Вложенные пути `.srt`:** по умолчанию `SrtPlayer` ищет `lang/<lang>/movies/<stem>.srt`. Если родительская папка видеофайла отличается от `movie_dir` (`folder_token`), например `movies/asylum/asylum.srt` (как в `manhunt`), `MovieSubsSensor` сначала проверяет `lang/<lang>/movies/<parent>/<stem>.srt`.
- Префиксы `Имя:` в начале реплики `.srt` сопоставляют `CC:` → `CC`, `Voice:`/`Голос:` → `NPC`, `Announcer:`/`Диктор:` → `Announcer`, а также любые ID и отображаемые имена из `speakers.tsv`; строки без распознанного префикса получают пустого спикера (`""`, выводятся без тега персонажа).

### Форматы словарей (`lang/<lang>/`)
> **Правило первой строки:** `subtitles.tsv`, `fingerprints.tsv`, `ui.tsv` и `docs.tsv` **всегда пропускают 1-ю строку** как заголовок. `speakers.tsv` пропускает пустые строки, `#`-комментарии и `speaker_id\t`. Все TSV-парсеры читают **по одной строке** — литеральные `\n` внутри ячеек не преобразуются в перенос, длинный текст переносится автоматически по ширине баннера.

- **`subtitles.tsv` (8–9 столбцов через Tab):**
  `crc32_u8 \t sfx_id \t sfx_define \t speaker \t duration_sec \t priority \t text_en \t text_ru [\t fingerprint]`
- **`fingerprints.tsv` (опционально, 2 столбца):** `key_crc_or_define \t hex64_fp`
- **`speakers.tsv` (опционально, 3 столбца):** `speaker_id \t display_label \t #RRGGBB`
- **`ui.tsv` (опционально, 2 столбца):** `key \t localized_text`
- **`docs.tsv` (опционально, 4 столбца):** `doc_id \t kind \t title \t text` (`kind` — произвольная строка категории документа, например `note`, `book`, `letter`, сохраняемая вместе с `title` и `text`).

### Copy-paste минимум для Zero-C++ профиля (`games/<my_game>/`)

**`games/<my_game>/CMakeLists.txt`:**
```cmake
retrocc_add_game_dll(retrocc_my_game
    PROXY   version
    HOOKS   openal media
)
```

**`games/<my_game>/assets/retrocc/profile.ini`** (все 7 ключей `[Profile]`, которые читает `generic_profile.cpp`):
```ini
[Profile]
name = my_game
target_exe = game.exe          ; или * для любого процесса
hooks = openal, media          ; подмножество CMake HOOKS (пусто = все)
movie_ext = .ogv
movie_dir = movie
movie_before_open = 1
movie_track_close = 0

[General]
profile = my_game

[Appearance]
style = modern
```

**`games/<my_game>/assets/retrocc/lang/ru/subtitles.tsv`:**
```tsv
crc32_u8	sfx_id	sfx_define	speaker	duration_sec	priority	text_en	text_ru	fingerprint
1234abcd	1001	VO_INTRO_01	Hero	3.200	10	Watch your step.	Смотри под ноги.	0f1e2d3c4b5a6978
0	-	SFX_DOOR_CREAK	CC	1.800	1		[Скрип двери]	-
```

---

## 3. Рендер-бэкенды (`src/backends/render/`)

- `auto/` (`-DRETROCC_RENDER=auto`, по умолчанию) объединяет **DX11 + DX9 + DX8 + OpenGL + Vulkan** и атомарно захватывает активный API на первом кадре.
- Отдельная сборка: `-DRETROCC_RENDER=dx11|dx9|dx8|gl|vulkan`.
- Добавление нового API (например, DX12): реализуйте `render::Callbacks` в `src/backends/render/<api>/`:
  ```cpp
  struct Callbacks {
      std::function<void(ImGuiIO&, unsigned int screen_height)> on_init_fonts;
      std::function<void()> on_frame;
  };
  ```

---

## 4. Прокси-DLL, совместимость с модами и горячие клавиши

- **Разрядность (`x86` vs `x64`):** должна совпадать с целевым `.exe` (`x86` для большинства игр 1998–2008 гг., `x64` для современных ремастеров).
- **Шаблоны прокси (`src/backends/proxy/`):** `version_dll/`, `winmm_dll/`, `dinput8_dll/`. Проверить импорты можно через `python tools/dict_tool.py probe <game.exe>` или `dumpbin /imports`.
- **Сторонние моды и врапперы (Widescreen Fix, SilentPatch, `d3d8to9`, `dgVoodoo2`, `ReShade`):**
  - ASI-лоадеры часто используют `version.dll` / `dinput8.dll` / `winmm.dll`. Выбирайте прокси-DLL, которая не конфликтует с файлами других модов в `<game_dir>/`.
  - Графические врапперы (`dgVoodoo2`, `d3d8to9`, `DDrawCompat`, `ReShade`) транслируют или хукают vtable: `auto` подхватывает итоговый API (`DX11` у `dgVoodoo2`, `DX9` у `d3d8to9`). Если сторонний оверлей перехватывает те же слоты vtable в другом порядке, попробуйте сборку с явным `-DRETROCC_RENDER=...` или отключите конфликтующий оверлей.
- **Горячие клавиши (`F8` / `F10`):** включение/отключение задаётся через `enable_f8_menu` и `enable_f10_reload` в `config.ini` `[Controls]`, но сами клавиши `F8` и `F10` фиксированы в `overlay_ui.cpp` и через INI не переназначаются.
- **Приоритет `config.ini` над `profile.ini`:** `config.ini` накладывается *поверх* `profile.ini`. При правке `profile.ini` и нажатии `F10` значения, уже сохранённые в `config.ini` (или `theme_mode = custom`), перекрывают `profile.ini`.

---

## 5. Структура игрового модуля и рантайм-дерево

### Карта исходников репозитория
```text
src/
├── core/              # Game-agnostic ядро (EventBus, Dictionary, SubtitleManager, OverlayUI)
└── backends/
    ├── proxy/         # version_dll, winmm_dll, dinput8_dll + generic_profile.cpp (Zero-C++)
    ├── hooks/         # openal, dsound, miles, xaudio2, waveout, media
    ├── render/        # auto, dx11, dx9, dx8, gl, vulkan
    └── input/         # захват ввода Win32 + DirectInput8 для меню F8
games/_template/       # стартовый Zero-C++ шаблон профиля игры
tools/                 # dict_tool.py (CLI/TUI) + check_isolation.py
```
*(Полное дерево файлов и схема потоков данных: [CODE_MAP.md](../agents/CODE_MAP.md).)*

### Дерево рантайм-файлов (`<game_dir>/retrocc/`)
```text
<game_dir>/retrocc/
├── PACK_VERSION           # Опциональная версия пака субтитров (отображается в F8, логе и архиве)
├── profile.ini            # Опциональный профиль игры (загружается до config.ini; fallback на preset.ini)
├── config.ini             # Пользовательские настройки (создаётся автоматически при первом запуске)
└── lang/<lang>/           # Например: en, ru, pl (переключается в меню F8)
    ├── subtitles.tsv      # Реплики и [CC] (8–9 столбцов)
    ├── fingerprints.tsv   # Опциональные 64-битные аудио-отпечатки
    ├── speakers.tsv       # Имена и цвета говорящих
    ├── ui.tsv             # Локализация HUD-уведомлений (опционально)
    ├── docs.tsv           # Карточки документов/записок (опционально)
    └── movies/*.srt       # Субтитры видеороликов (поддерживаются movies/<subdir>/<name>.srt)
```

### Гибридный C++-пайплайн (`games/<game>/game_profile.cpp`, опционально)
1. Передайте `kTargetExe` в `ProfileHost::run_dll_main(module, reason, kTargetExe, &init, &shutdown, reserved)`, чтобы пропустить лаунчеры.
2. Вызовите `init_config(retrocc_dir() / "config.ini")` и `host.load_assets()`.
3. Добавьте сенсоры в `host.sensors` (и при необходимости `host.subs.set_fallback_resolver(...)`), вызовите `host.init_sensors()`.
4. Подключите рендер через `backends::render::install_host(host)`.

---

## 6. Чеклист отладки

Проверьте `<game_dir>/retrocc.log`:
1. **Лог не создался:** `.exe` не грузит выбранную прокси-DLL, не та разрядность (`x86` vs `x64`) или не совпал `target_exe`.
2. **Ошибка словаря:** проверьте `retrocc/lang/<lang>/subtitles.tsv`, кодировку UTF-8, заголовок и 8–9 столбцов.
3. **Ошибка сенсора:** игра использует другой аудио-API или нестандартное имя DLL.
4. **Звук есть, субтитра нет:** включите **`Log Unmatched Audio`** в **`F8`** и посмотрите **`Audio Log`**; проверьте `max_distance` (`0` = без ограничения).
5. **Оверлей не рисуется:** проверьте в `retrocc.log`, какой рендер-бэкенд подключился (DX12 и нативный DX7 без враппера не поддерживаются).

---

## 7. Чеклист качества пакета субтитров и SFX (перед релизом)

1. **Валидация:** `python tools/dict_tool.py check "<lang>/subtitles.tsv" --speakers "<lang>/speakers.tsv"` завершается с `0 error(s)`.
2. **Чистота очереди:** невербальные вздохи/кашель, шаги игрока, взмахи оружием и зацикленный эмбиент (`*lp`) исключены или вынесены в низкоприоритетный `CC`.
3. **Читаемость:** `[CC]`-подсказки выдержаны в едином стиле на 2–3 слова (`[Скрип двери]`), закадровые голоса привязаны к `speakers.tsv`, строки не перекрывают HUD.
4. **Тайминги и приоритеты:** сюжет/боссы `8–10`, NPC `5–7`, диктор/эмбиент `3–4`, враги `2`, `[CC]` `1` (длинные SFX обрезаны до `2.5–3.0 с`), `max_distance` настроен, `.srt` синхронизированы, `Alt+Tab` и смена разрешения проверены.

---

## 8. Инструменты для моддеров и сборки (`tools/`)

Все команды моддера объединены в едином CLI/TUI (`tools/dict_tool.py`); полные таблицы флагов и примеры см. в **[TOOLS.md](TOOLS.md)**:

- **[`dict_tool.py probe` / `init` / `build`](TOOLS.md#2-toolsdict_toolpy--единый-cli-и-tui)** — разведка `.exe`, заготовки TSV, индексация аудио + [Whisper / внешний CLI / HTTP ASR](TOOLS.md#3-подключение-нейросетей-dict_toolpy-build-и-постобработка) и интерактивный TUI.
- **[`dict_tool.py align`](TOOLS.md#4-выравнивание-srt-роликов-dict_toolpy-align)** — сдвиг таймингов `.srt`, нормализация CPS/TSV и VAD-привязка к речи.
- **[`dict_tool.py fingerprint`](TOOLS.md#5-64-битные-аудио-отпечатки-dict_toolpy-fingerprint)** — генератор 64-битных аудио-отпечатков (`WAV`/`OGG`/`MP3`/`FLAC`/`.crf`/`.zip`).
- **[`dict_tool.py check`](TOOLS.md#6-валидация-словарей-dict_toolpy-check)** — предрелизный валидатор `subtitles.tsv` и `speakers.tsv` + авточистка `--fix`.
- **[`dict_tool.py package`](TOOLS.md#7-упаковка-релизного-zip-dict_toolpy-package)** — упаковка релизных `.zip`-архивов в `dist/`.
- **[`tools/check_isolation.py`](TOOLS.md#8-toolscheck_isolationpy--проверка-изоляции-слоёв)** — отдельный CI-скрипт проверки изоляции слоёв `src/core/` и `games/`.

---

## 9. Работа с ИИ-агентами (рекомендуется)

Использование ИИ-агента — **рекомендуемый способ** прежде всего для **разведки ресурсов игры** (определение движка, форматов архивов, нужных распаковщиков, аудио/видео-middleware и прокси-DLL по списку файлов, выводу `probe` и логам), а также для портирования, отладки `retrocc.log` / рендера / ввода и обработки больших паков субтитров. В `docs/agents/` подготовлены нейтральные англоязычные контекстные файлы, чтобы агент сразу знал архитектуру и правила репозитория:

- **[`docs/agents/ARCHITECTURE_RULES.md`](../agents/ARCHITECTURE_RULES.md)** — правила изоляции слоёв (`src/core/` vs `src/backends/` vs `games/<game>/`), требования к папкам сборки (`build_x64/` и `build_x86/`) и обязательные проверки.
- **[`docs/agents/CODE_MAP.md`](../agents/CODE_MAP.md)** — подробная карта файлов, схема потоков данных (`EventBus` → `ProfileHost` → `OverlayUI`) и контракты ядра (`Dictionary`, `SubtitleManager`, форматы TSV).

### Облачный или локальный агент

| Критерий | Облачный агент *(Antigravity, Claude Code, Cursor, Codex и др.)* | Локальный агент / LLM *(Ollama, LM Studio, llama.cpp + Cline / Aider / Continue)* |
| --- | --- | --- |
| **Для каких задач подходит** | **Разведка ресурсов** (поиск движка, форматов архивов, middleware и распаковщиков) и полный цикл портирования: разбор `probe` и `retrocc.log`, создание Zero-C++ и гибридных C++-профилей, отладка COM/vtable, рендера и ввода, рефакторинг. | Приватная и офлайн-работа: пакетный перевод и вычитка `subtitles.tsv` / `.srt`, чистка галлюцинаций после Whisper, настройка `profile.ini`, разметка `[CC]` и приоритетов. |
| **Что давать в контекст** | `docs/agents/ARCHITECTURE_RULES.md` + `docs/agents/CODE_MAP.md`, вывод `probe`, `retrocc.log` и нужные фрагменты TSV. | Компактный контекст: `docs/agents/CODE_MAP.md` (или только целевой `.tsv`/`.ini`) небольшими пачками по 50–150 строк. |
| **Практические нюансы** | Передавайте логи, отчёты `probe` и фрагменты TSV, а не защищённые архивы и бинарники игры. | Первая конфигурация CMake требует интернет для `FetchContent` (`safetyhook`, `imgui`, `vulkan_headers`) — для офлайн-сборки кэшируйте зависимости заранее. Удобно совмещать с локальным OpenAI-совместимым HTTP ASR через `dict_tool.py build --asr http://...`. |

### Стартовые промпты (copy-paste)

**1. Портирование новой игры (Zero-C++ или гибридный профиль):**
```text
Сначала прочитай docs/agents/ARCHITECTURE_RULES.md и docs/agents/CODE_MAP.md.
Задача: портировать RetroCC на <Название игры>.
Входные данные: вывод `dict_tool.py probe` и/или `retrocc.log` ниже.
Правила:
- Скопируй games/_template/ -> games/<game>/ и по умолчанию используй Zero-C++ профиль (без SOURCES).
- В PROXY в CMakeLists.txt передавай только короткое имя (version / winmm / dinput8, без _dll).
- Все игровые правки вноси только в games/<game>/ — не меняй src/core/ ради одной игры.
- Не рассчитывай, что референсные профили (blood_fs, manhunt, thief_gold) есть на диске.
- Проверь результат через `.\build.bat <x64|x86> <game>` (configure, build, ctest и check_isolation.py).
```

**2. Перевод и чистка пака субтитров (`subtitles.tsv` / `.srt`):**
```text
Задача: перевести и вычистить этот фрагмент RetroCC subtitles.tsv (8–9 столбцов через Tab).
Правила:
- Сохраняй UTF-8, настоящие символы Tab, заголовок на 1-й строке и колонки 1–7 и 9 без изменений.
- Целевой перевод записывай в 8-ю колонку (text_ru) независимо от кода языка.
- Невербальные вздохи, шаги и зацикленный эмбиент удали или переведи в краткий CC (priority 1, [Действие]).
- Не додумывай несуществующие реплики; спорные строки пометь для ручной проверки.
- После правок прогони `python tools/dict_tool.py check "<lang_dir>" --fix`.
```

### Чеклист проверки и важные оговорки
- **Расшифровку лучше запускать на локальной модели:** прогоняйте аудио локально (`faster-whisper` или локальный HTTP ASR через `dict_tool.py build`), а не отправляйте тысячи клипов в облачные API — так быстрее на GPU, приватнее и без лимитов.
- **Остерегайтесь галлюцинаций аудио-моделей и делайте вычитку:** модели распознавания речи часто «додумывают» слова на коротких вздохах, криках, шумах, музыке и зацикленном эмбиенте. Обязательно вычитывайте результат (LLM поможет подсветить подозрительные строки, но не заменит проверку глазами).
- **Плейтест в игре всё равно необходим:** ни агент, ни валидатор не заменят реальный запуск — проверяйте тайминги, `max_distance`, цвета спикеров, перекрытие HUD, ролики и пропущенные звуки прямо в игре.
- **Технические проверки:** убедитесь, что `src/core/` не изменён ради одной игры (`git diff --stat`), прогоните `.\build.bat <x64|x86> <game>` (или `ctest --preset <preset>` + `python -B tools/check_isolation.py`) и `python tools/dict_tool.py check "<lang_dir>" --fix` (`0 error(s)`).
