# Техническая ретроспектива и инженерный аудит `RetroCC`

**Актуально на:** `v1.3.0` (`4b74716`, 14 декабря 2026)  
**История:** 106 коммитов в Git (`2026-11-28` → `2026-12-14`), 144 отслеживаемых файла.

---

## 1. Архитектурные победы (Что сработало отлично)

### Кросс-движковая и кросс-API переносимость
- **Трёхслойная изоляция без обратных зависимостей:** ядро (`src/core/`) не знает о конкретных играх и графических/аудио API; бэкенды (`src/backends/`) реализуют интерфейсы `Sensor`, `render::Callbacks` и `input_capture`; игровые профили (`games/<game>/`) лишь связывают нужные бэкенды. Изоляция автоматически проверяется скриптом `tools/check_isolation.py`.
- **Единый хост жизненного цикла (`ProfileHost`, `src/core/retrocc/profile_host.hpp`, `src/core/runtime/profile_host.cpp`):** вместо дублирования boilerplate в каждом профиле `ProfileHost` инкапсулирует `is_target_process()`, `run_dll_main()`, `load_assets()`, `reload_all()`, `init_sensors()` и `process_frame()`.
- **Автодетект рендера и lease-блокировка (`src/backends/render/auto/auto_backend.cpp`, `src/backends/render/render_backend.hpp`):** `active_lease_slot()` (атомарный слот) и `render::install_host()` гарантируют, что при переключении графического API на лету (например, OpenGL ↔ Vulkan в `Blood: Fresh Supply`) активным остаётся ровно один бэкенд, а у каждого бэкенда свой изолированный `ImGuiContext`.
- **Слой `profile.ini` / `preset.ini` и `FallbackResolver` (введены в `v1.2.1`):** профили могут задавать базовые значения в `profile.ini` (legacy `preset.ini` как fallback) до пользовательского `config.ini`, а `FallbackResolver` унифицирует многоуровневый поиск реплик (CRC32 → ID/имя → перцептивный аудио-отпечаток).

### Удачные паттерны в звуке, словарях и оверлее
- **Развязка потоков через `EventBus` (`src/core/retrocc/event_bus.hpp`):** аудио-сенсоры (`openal_sensor.cpp`, `dsound_sensor.cpp`, `xaudio2_sensor.cpp`, `miles_sensor.cpp`) никогда не вызывают логику субтитров напрямую из аудио-потоков игры — они кладут `Event` (`AudioEvent`, `MediaEvent`, `DocumentEvent`, `UiTextEvent`) в ограниченную очередь (`kMaxQueueSize = 4096`) под коротким `std::scoped_lock`, а поток рендера забирает всё пачкой через `bus.drain()` в `ProfileHost::process_frame()`.
- **Многоуровневая идентификация звука:**
  - `crc32.hpp` для точного совпадения сырых PCM-буферов;
  - `fingerprint.cpp` (64-битный перцептивный отпечаток) + 2-уровневый фоллбэк в `Dictionary` (`src/core/subs/dictionary.cpp`) для случаев, когда движок перекодирует или ресемплирует звук;
  - `MovieSubsSensor` (`src/backends/hooks/media/movie_subs_sensor.cpp`) + `SrtPlayer` (`src/core/subs/srt_player.cpp`) для видеороликов с автоматическим подавлением геймплейных субтитров (`subs.clear_gameplay_lines()`).
- **Управляемый вывод без спама:** приоритетные тиры (включая `P4` с 30-секундным кулдауном для зацикленной речи NPC), вытеснение по приоритету и вычисляемый `TTL` по скорости чтения (`CPS` + длина аудио + настраиваемый `tail_ms` в `[Subtitles]`).
- **Единый оверлей и `OverlayHooks`:** `banner_renderer.cpp`, `overlay_ui.cpp` и `settings_menu.cpp` рисуют единый UI в стиле HL2 (`F8` — настройки с `Retro Pixelation`, режимами `Game`/`Default`/`Custom` и кнопками `Reset to Game Profile`/`Reset to Default`, `F9` освобождена, `F10` — hot-reload; `Audio Log` показывает источник совпадения `CRC`/`ID`/`RES`/`FP`), а `OverlayHooks` позволяет профилю кастомизировать баннер/документы без правки ядра.
- **Zero-C++ профили и выравнивание `.srt`:** типовые игры подключаются без C++ через `generic_profile.cpp` и `assets/retrocc/profile.ini`, а `tools/align_srt.py` автоматизирует выравнивание таймингов роликов.

### Правила «не трогать, работает» (Критические инварианты)
1. **Порядок `Present` / `EndScene` и `sRGB` в DX9/DX8 (`dx9_backend.cpp`, `dx8_backend.cpp`):** отрисовка ImGui в DX9 должна выполняться в `EndScene` (с сохранением и временным отключением `D3DRS_SRGBWRITEENABLE`), а не в `Present` без `BeginScene`/RenderTarget.
2. **Фильтр процесса в `DllMain` (`ProfileHost::is_target_process`):** прокси-DLL (`version.dll`, `winmm.dll`, `dinput8.dll`) может быть подгружена лаунчером или дочерним процессом; инициализация `init_thread` допустима только при совпадении имени `.exe`.
3. **Разделение каталогов сборки (`build_x64/` и `build_x86/`):** строгое разделение по разрядности (зафиксировано в `GEMINI.md`), без создания локальных `build_<game>/`.
4. **Контракт `EventBus`:** сенсоры не должны захватывать `ImGui` или обращаться к `SubtitleManager`/`Dictionary` напрямую — только `bus.push(...)`.

---

## 2. Проблемы, баги и сложные обходные пути (Lessons Learned)

| Проблема | Где проявилась | Как решено в коде | Тупиковые подходы |
| :--- | :--- | :--- | :--- |
| **Эксклюзивный ввод и потеря фокуса** | Старые игры с Raw Input / DirectInput8 (`Blood`, `Thief Gold`, `Manhunt`) | `src/backends/input/input_capture.cpp`: перехват `SetCursorPos`/`GetCursorPos`/`ClipCursor`/`ShowCursor`, Raw Input и шаблонный `DI8` W/A перехват (`c3d9014`, `g_flush_di8_state_once`), виртуальная мышь `VirtualMouse`, счётчик `g_forced_shows`/`g_pending_show_delta` для восстановления курсора при закрытии `F8`. | Попытка обойтись только `ImGui_ImplWin32_WndProcHandler` без перехвата `ClipCursor` и `DI8` приводила к уходу курсора или залипанию кнопок в игре. |
| **Дублирование сабов в роликах и геймплее** | `Manhunt` (`Bink` + `NativeSubsSensor`) | Гибридная схема (`e9b6103`, `75d22c4`): хук `binkw32` (`_BinkOpen`, `_BinkDoFrame@4` с таймаутом кадра, `_BinkClose`) временно включает родные субтитры игры в видеороликах и отключает `RetroCC`, а в геймплее возвращает `RetroCC`. | Попытка дублировать или вручную пересинхронизировать `.srt` для всех роликов приводила к расхождению таймингов. |
| **Сброс и смена устройств DirectX** | `DX9` (`Thief Gold`), `DX8` (`Manhunt`) | `hk_Reset` в `dx9_backend.cpp` и `dx8_backend.cpp`: `InvalidateDeviceObjects()` / `invalidate_device_objects(s)` до вызова оригинала и `CreateDeviceObjects()` / `create_font_texture(s)` после; проверка `dev != s.device` в `hk_EndScene` для переинициализации при смене указателя устройства. | Отрисовка в `IDirect3DDevice9::Present` ломала рендер в ряде игр; пришлось добавить хук `IDirect3DSwapChain9::Present` и перенести вывод в `EndScene`. |
| **Self-deadlock в Vulkan** | `vk_backend.cpp` | Разорвана циклическая зависимость между `hk_CreateSwapchainKHR` и `hk_GetDeviceProcAddr` (коммит `608d212`). | — |
| **3D-позиционирование звука и дубли буферов** | `dsound_sensor.cpp` | Перехват `DuplicateSoundBuffer`, `IDirectSound3DBuffer`/`Listener` (GUID `kIid3DListener`, `kIid3DBuffer`) и 2D-фоллбэк через `SetVolume`/`SetPan` для программных 3D-микшеров; пропуск primary buffer. | Опора только на `IDirectSound3DBuffer` не работала в играх, использующих программное панорамирование через `SetPan`. |
| **Перекрытие и спам реплик** | Все профили | Приоритетные тиры, кулдаун на спикера/реплику, `P4` 30с для амбиента, плавное затухание предыдущей строки того же спикера. | Единый фиксированный TTL обрезал длинные фразы или держал короткие слишком долго. |
| **Кириллица и пиксельные шрифты** | `Blood`, `Manhunt`, `Thief` | `windows_fonts_dir()` через `GetWindowsDirectoryW`, `Nearest`-сэмплер в GL/DX9 для `retro`-стиля, отдельный `kex_font_patch.cpp` для шрифтов KEX Engine. | Жёстко зашитый путь `C:\Windows\Fonts` ломался на нестандартных установках Windows. |
| **Отладка рендера без игры** | Попытка сделать отдельный симулятор | — | Внешний Render Sandbox (`tools/`) оказался тупиковым (не работали хоткеи/ввод в отрыве от реального цикла игры) и был полностью удалён перед `v1.1.6`. |

---

## 3. Технический долг и зоны хрупкости (Где может сломаться)

1. **Жизненный цикл DLL при выгрузке (`ProfileHost::run_dll_main`, `src/core/runtime/profile_host.cpp`):**
   - *Закрыто (`7851fe7` + v1.3):* проверка `lpvReserved`, `join()` при `FreeLibrary`, `ISensor::shutdown()` во всех 6 аудио/медиа-сенсорах и `KexFontSensor`/`NativeSubsSensor`, `render::shutdown()` во всех 5 рендер-бэкендах (`dx8`, `dx9`, `dx11`, `gl`, `vk`), и `shutdown_input_capture()`.
2. **Сырые указатели и COM-интерфейсы в аудио-сенсорах:**
   - *Закрыто в `ca607ab`:* в `dsound_sensor.cpp` внедрён RAII `ScopedComPtr<T>` для `IDirectSound3DListener` и `IDirectSound3DBuffer`.
3. **Зависимость от таблицы виртуальных методов (vtable indices):**
   - В `dsound_sensor.cpp` (`kIdxRelease = 2`, `kIdxCreateSoundBuffer = 3`, `kIdxPlay = 12`, `kIdxStop = 18`, `kIdxUnlock = 19`) и `dx8_backend.cpp`/`dx9_backend.cpp` используются жёстко заданные индексы vtable. Любой сторонний оверлей или враппер (dgVoodoo2, DDrawCompat, ReShade), подменяющий vtable в другом порядке, может конфликтовать с хуками.
4. **Дублирование между `dx8_backend.cpp` и `dx9_backend.cpp`:**
   - *Частично закрыто в `ca607ab`:* логика `hk_Reset` вынесена в общий `render::run_dx_reset(...)` (`render_utils.hpp`), но в `dx8_backend.cpp` по-прежнему требуется ручное управление `StateBlock` и вершинным буфером ImGui.
5. **C++-обвязка в игровых профилях:**
   - *Закрыто в v1.3:* все настройки `apply_profile_defaults()` перенесены в `games/*/assets/retrocc/profile.ini`, для типовых игр реализован Zero-C++ `generic_profile.cpp` (`games/_template/` вообще без C++), а `game_profile.cpp` остался только там, где есть уникальные хуки (`blood_fs`, `thief_gold`, `manhunt`).

---

## 4. Статус подготовки к масштабированию (`id Tech 2`, `Build`, `UE1/2`)

Все ключевые задачи подготовки выполнены в `v1.2.1–v1.3.0`:
- Zero-C++ профили (`profile.ini` + `generic_profile.cpp`);
- безопасный `shutdown()` при `DLL_PROCESS_DETACH` во всех сенсорах и рендер-бэкендах (`7851fe7`, `v1.3.0`);
- сенсор `waveOut` (`77f75be`), унификация `DX8`/`DX9` reset и `ScopedComPtr` (`ca607ab`), расширение `retrocc_core_tests` (`840db67`);
- 4 пакета стабилизации по итогам аудита (`a413708`, `a021b78`, `d63144e`, `4b74716`): `StartDisabled` (`hook_utils.hpp`), убраны риски Loader Lock и UAF (`banner_renderer`, `DX8`, `DirectSound`), `std::from_chars`, усилены все 5 рендеров и `input_capture`.

---

## 5. Известные баги (Backlog)

1. **[BUG] Залипание мыши в меню `Manhunt` при закрытии окна `F8` кликом мыши (`[x]` / кнопка «Закрыть»)** *(Уровень рассуждения: **High / Extra High**)*
   - **Симптом:** в `Thief Gold` проблемы нет; в `Manhunt` при открытии/закрытии клавишей `F8` всё работает, но при закрытии кликом по крестику `[x]` или кнопке «Закрыть» мышь в игровом меню залипает на пункте, тогда как стрелки клавиатуры продолжают работать.
   - **Что уже проверено (`mouse_diag`, `input_capture.cpp`):**
     - `WndProc` (`wnd=0`), `GetCursorPos` (`getpos=0`) и `SetCursorPos` (`setpos=0`) не используются меню Manhunt — игра читает мышь только через `DirectInput8 GetDeviceState` (`di8_s`).
     - Наведение курсора на крестик + закрытие через `F8` не вызывает баг; клик внутри окна `F8` + пауза + закрытие через `F8` не вызывает баг.
     - Пост-диагностика `post_di8` показала, что после `end_capture()` игра получает корректные дельты `DI8` (`lX, lY`) и `btn=false`; перенос закрытия в начало следующего кадра (`pending_menu_close_`), маскировка `rgbButtons` до отпускания ЛКМ и 200 мс задержка снятия захвата проблему не сняли.
   - **Вектор будущего исправления:** проверить реакцию меню RenderWare в `Manhunt` на отсутствие/наличие клавиатурного события при выходе из оверлея или отличия состояния фокуса/`DI8` устройства в момент клика закрытия (`overlay_ui.cpp`, `input_capture.cpp`).
