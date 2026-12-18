# RetroCC Best Practices & Anti-Patterns / Как надо и как не надо делать

*Language / Язык: **[English](#english)** | **[Русский](#русский)***

<a id="english"></a>

Practical reference for architecture, game porting, audio/video hooks, rendering, and builds.

---

## 1. Architecture & Layer Isolation

| Do | Don't |
| --- | --- |
| Keep `src/core/` completely independent of specific games and graphics/audio APIs. Put all game-specific logic in `games/<game>/`. | Add `#ifdef` or `if (game == ...)` in `src/core/` for a single game. |
| Route all sensor-to-core communication through `EventBus::push(...)` under a short `scoped_lock`; drain batches on the render thread via `bus.drain()` in `ProfileHost::process_frame()`. | Call `SubtitleManager`, `Dictionary`, or `ImGui` directly from audio or game threads. |
| Verify isolation after architectural changes: `python -B tools/check_isolation.py`. | Leave direct includes of `games/` inside `core/` or `backends/`. |

---

## 2. Game Profiles (`profile.ini` vs C++)

| Do | Don't |
| --- | --- |
| For standard `OpenAL` / `DirectSound` / `Miles` / `XAudio2` / `WaveOut` games, use the **Zero-C++** template (`games/_template/`): declare only `PROXY` and `HOOKS` in `CMakeLists.txt` without `SOURCES`, and configure `[Profile]`, `[Appearance]`, and `[Banner]` in `assets/retrocc/profile.ini`. | Write boilerplate `game_profile.cpp` with `apply_profile_defaults()` for games without custom memory hooks. |
| Use a **hybrid profile** (`SOURCES game_profile.cpp` + `profile.ini`) only when custom memory hooks, `FallbackResolver`, `NativeSubsSensor`, or custom `OverlayHooks` geometry are needed. | Hardcode visual settings (`font_scale`, colors, offsets) in C++ when `profile.ini` can express them. |
| Keep base game defaults in `retrocc/profile.ini` (layered before `config.ini`, activates `Game` theme) and user overrides in `retrocc/config.ini`. | Mix profile defaults and user overrides in one file or overwrite `config.ini` on every launch. |

---

## 3. Audio Sensors, Line Matching & Dictionaries

| Do | Don't |
| --- | --- |
| Use multi-tier matching: 1) **`sfx_id` / resource name** (via engine hook or `FallbackResolver`) — most reliable; 2) **64-bit audio fingerprint (`fingerprint`)** — resilient to decoder/bitrate/resampling changes; 3) **PCM `CRC32`** — fast exact path. | Rely solely on `CRC32`: it breaks across different decoders, resampling, streaming chunks, or game versions/packs. |
| When using `CRC32`, compute it over the **decoded PCM bytes** reaching the hooked audio buffer (`alBufferData`, `Unlock`, `SubmitSourceBuffer`), or collect via `log_unmatched_crc = 1` in `retrocc.log`. | Compute `CRC32` over compressed `.ogg`/`.mp3`/`.wav` files on disk and expect it to match decoded PCM in memory. |
| Use `ScopedComPtr<T>` (RAII) in COM hooks (`DirectSound`, `XAudio2`) and check `is_target_process()` in `DllMain` so launchers are skipped. | Hold raw `AddRef`/`Release` pointers without RAII or spawn init threads for launchers/child processes. |
| Tune `max_distance` in `profile.ini` / `config.ini` to the game's world units and exclude footsteps/ambient loops (or move to `[CC]` with `priority = 1`). | Leave `max_distance = 0` on large levels (subtitles trigger across the map) or spam the screen with sighs/footsteps. |

---

## 4. Cutscenes & Native Subtitles

| Do | Don't |
| --- | --- |
| Normalize/snap `.srt` timings with `tools/align_srt.py`; when a game has good native Bink video subtitles (like `Manhunt`), toggle them during playback via open/frame/close hooks with an idle timeout. | Show both native video subtitles and duplicate `RetroCC` subtitles at once, or leave `movie_opened` stuck without a frame timeout. |

---

## 5. Rendering, Input (`F8`) & DLL Lifecycle

| Do | Don't |
| --- | --- |
| On `DX9`/`DX8`, render the overlay in `EndScene` (saving/disabling `D3DRS_SRGBWRITEENABLE`) and handle `Reset` via `render::run_dx_reset(...)` (`InvalidateDeviceObjects` before original, `CreateDeviceObjects` after). | Render `ImGui` in `IDirect3DDevice9::Present` without `BeginScene`/RenderTarget and `sRGB` handling. |
| On unload (`DLL_PROCESS_DETACH`), stop threads cleanly and call `ISensor::shutdown()`, `render::shutdown()`, and `shutdown_input_capture()`. | Leave live hooks or background threads running after `FreeLibrary`. |
| When debugging mouse stickiness in `DI8`/`RawInput`, test both keyboard (`F8`) and mouse (`[x]`) close paths, resetting capture and button state on exit. | Rely solely on `ImGui_ImplWin32_WndProcHandler` in games using exclusive `DirectInput8` or `ClipCursor`. |

---

## 6. Building, Testing & Validation

| Do | Don't |
| --- | --- |
| Build strictly into shared `build_x64/` (64-bit) and `build_x86/` (32-bit) with `-DRETROCC_GAME=<game>`. | Create per-game `build_<game>/` directories. |
| Run `python -B tools/check_isolation.py`, `ctest --test-dir <build_dir> -C Release --output-on-failure`, and `python tools/validate_tsv.py` after changes. | Commit without running `ctest`, isolation checks, and TSV validation. |
| Copy the freshly built proxy DLL (`version.dll` / `winmm.dll`) and updated `profile.ini` to the game folder before testing in-game. | Test against a stale DLL in the game directory. |

---

<a id="русский"></a>

Практическая памятка по архитектуре, портированию игр, аудио/видео-хукам, рендеру и сборке.

---

## 1. Архитектура и изоляция слоёв

| Как надо | Как не надо |
| --- | --- |
| Держать `src/core/` полностью независимым от конкретных игр и графических/аудио API. Всю игровую специфику выносить в `games/<game>/`. | Добавлять `#ifdef` или `if (game == ...)` в `src/core/` ради одной игры. |
| Вся коммуникация из сенсоров в ядро идёт через `EventBus::push(...)` под коротким `scoped_lock`; рендер-поток забирает события пачкой через `bus.drain()` в `ProfileHost::process_frame()`. | Вызывать `SubtitleManager`, `Dictionary` или `ImGui` напрямую из аудио- или игровых потоков. |
| Проверять изоляцию после архитектурных правок: `python -B tools/check_isolation.py`. | Оставлять прямые включения `games/` из `core/` или `backends/`. |

---

## 2. Игровые профили (`profile.ini` vs C++)

| Как надо | Как не надо |
| --- | --- |
| Для типовых игр на `OpenAL` / `DirectSound` / `Miles` / `XAudio2` / `WaveOut` использовать **Zero-C++** шаблон (`games/_template/`): в `CMakeLists.txt` указать только `PROXY` и `HOOKS` без `SOURCES`, а `[Profile]`, `[Appearance]` и `[Banner]` задать в `assets/retrocc/profile.ini`. | Писать дублирующий `game_profile.cpp` с `apply_profile_defaults()` для игры без уникальных хуков в память. |
| Использовать **гибридный профиль** (`SOURCES game_profile.cpp` + `profile.ini`) только когда нужны нестандартные хуки в память, `FallbackResolver`, `NativeSubsSensor` или кастомная геометрия `OverlayHooks`. | Хардкодить визуальные настройки (`font_scale`, цвета, отступы) в C++, если они описываются через `profile.ini`. |
| Хранить базовые настройки игры в `retrocc/profile.ini` (загружается до `config.ini` и активирует тему `Game`), а пользовательские правки оставлять в `retrocc/config.ini`. | Смешивать профильные дефолты и пользовательские настройки в одном файле или перезаписывать `config.ini` при каждом запуске. |

---

## 3. Аудио-сенсоры, поиск реплик и словари

| Как надо | Как не надо |
| --- | --- |
| Использовать многоуровневую идентификацию: 1) **`sfx_id` / имя ресурса** (через хук движка или `FallbackResolver`) — самый надёжный ключ; 2) **64-битный аудио-отпечаток (`fingerprint`)** — устойчив к смене декодера, битрейта и ресемплингу; 3) **`CRC32` PCM-буфера** — как быстрый точный путь. | Полагаться только на `CRC32`: он ломается при другом декодере, ресемплинге, потоковой нарезке буферов или отличиях версий/паков игры. |
| Если всё же используете `CRC32`, считать его по **декодированным PCM-байтам**, попадающим в перехваченный аудиобуфер (`alBufferData`, `Unlock`, `SubmitSourceBuffer`), либо собирать через `log_unmatched_crc = 1` в `retrocc.log`. | Считать `CRC32` по сжатым `.ogg`/`.mp3`/`.wav`-файлам на диске и ждать совпадения с декодированным PCM в памяти. |
| В COM-хуках (`DirectSound`, `XAudio2`) использовать `ScopedComPtr<T>` (RAII) и проверять `is_target_process()` в `DllMain`, чтобы не инициализироваться внутри лаунчера. | Держать сырые `AddRef`/`Release` указатели без RAII или запускать поток инициализации для дочерних процессов и лаунчеров. |
| Настраивать `max_distance` в `profile.ini` / `config.ini` под единицы мира игры и убирать шаги/рутинный эмбиент из словаря (или выносить в `[CC]` с `priority = 1`). | Оставлять `max_distance = 0` в играх с большими уровнями (субтитры будут приходить с другого конца карты) или засорять экран вздохами/шагами. |

---

## 4. Видеоролики и нативные субтитры

| Как надо | Как не надо |
| --- | --- |
| Для `.srt` роликов сдвигать и выравнивать тайминги через `tools/align_srt.py`, а при наличии качественных родных субтитров в Bink-роликах (как в `Manhunt`) переключать их на время ролика через хуки открытия/кадра/закрытия с таймаутом кадра. | Оставлять одновременно родные субтитры ролика и дублирующие субтитры `RetroCC`, или держать флаг `movie_opened` без таймаута при пропуске/аварийном закрытии видео. |

---

## 5. Рендер, ввод (`F8`) и жизненный цикл DLL

| Как надо | Как не надо |
| --- | --- |
| Для `DX9`/`DX8` рисовать оверлей в `EndScene` (с сохранением и временным отключением `D3DRS_SRGBWRITEENABLE`), а `Reset` обрабатывать через общий `render::run_dx_reset(...)` (`InvalidateDeviceObjects` до оригинала, `CreateDeviceObjects` после). | Рисовать `ImGui` в `IDirect3DDevice9::Present` без учёта `BeginScene`/RenderTarget и `sRGB`. |
| При закрытии/выгрузке (`DLL_PROCESS_DETACH`) корректно останавливать поток и вызывать `ISensor::shutdown()`, `render::shutdown()` и `shutdown_input_capture()`. | Оставлять живые хуки и фоновые потоки при выгрузке DLL (`FreeLibrary`). |
| При отладке залипания мыши в `DI8`/`RawInput` (особенно в меню) проверять и клавиатурные, и мышиные пути закрытия (`F8` vs клик по `[x]`), сбрасывая захват и состояние кнопок при выходе из оверлея. | Полагаться только на `ImGui_ImplWin32_WndProcHandler` в играх с эксклюзивным `DirectInput8` или `ClipCursor`. |

---

## 6. Сборка, тестирование и валидация

| Как надо | Как не надо |
| --- | --- |
| Собирать строго в общие `build_x64/` (64-bit) и `build_x86/` (32-bit), передавая `-DRETROCC_GAME=<game>`. | Создавать отдельные папки `build_<game>/` под каждую игру и засорять дерево проекта. |
| После правок ядра или профилей прогонять `python -B tools/check_isolation.py`, `ctest --test-dir <build_dir> -C Release --output-on-failure` и `python tools/validate_tsv.py` для изменённых словарей. | Коммитить изменения без проверки `ctest`, изоляции слоёв и валидации TSV. |
| Завершать работу с кодом в `E:\Game\*` копированием свежей прокси-DLL (`version.dll` / `winmm.dll`) и обновлением `profile.ini` при изменении ассетов. | Проверять старую DLL в папке игры и думать, что правка не сработала. |
