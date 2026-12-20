# Быстрый старт RetroCC (за 10 минут)

*Язык / Language: [English](../en/QUICKSTART.md) | **Русский***

← [README](../../README.ru.md) · [Игры](GAMES.md) · **Быстрый старт** · [Портирование](PORTING.md) · [Инструменты](TOOLS.md) · [Темы](THEMING.md)

Линейный туториал от клонирования репозитория до первой рабочей строки субтитров в новой игре на базе **Zero-C++ профиля** (писать код на C++ не требуется).

---

## Что понадобится

- **Инструменты сборки C++23:** CMake `>= 3.25`, Ninja (или Visual Studio MSVC) и компилятор C++23 (LLVM-MinGW `clang++` или MSVC). При первой конфигурации нужен интернет для `FetchContent` (`safetyhook`, `zydis`, `imgui`, `vulkan_headers`).
- **Python 3.10+:** для `tools/dict_tool.py` (команды `probe`, `init`, `check` и `--asr none` работают на стандартной библиотеке).

---

## Шаг 1. Разведка `.exe` игры (`probe`)

Запустите `dict_tool.py probe`, указав путь к `.exe` или папке игры:

```powershell
python tools/dict_tool.py probe "C:\Games\MyGame\game.exe"
```

Зафиксируйте 4 строки из вывода:
- **`Target`** — имя исполняемого файла и разрядность (`x86` или `x64`).
- **`Proxy`** — какую системную DLL импортирует игра (`version.dll`, `winmm.dll` или `dinput8.dll`).
- **`Audio`** — обнаруженный аудио-API (`OpenALSensor`, `DirectSoundSensor`, `MilesSensor`, `XAudio2Sensor` или `WaveOutSensor`).
- **`Movies`** — расширения видеороликов (например, `.ogv`, `.avi`, `.bik`), если они есть.

---

## Шаг 2. Копирование `games/_template` в `games/<my_game>`

Скопируйте шаблон профиля:

```powershell
Copy-Item -Recurse games\_template games\my_game
```

1. Отредактируйте **`games/my_game/CMakeLists.txt`** по результатам `probe` (не добавляйте `SOURCES` — тогда автоматически подключится встроенный Zero-C++ `generic_profile.cpp`). Важно: в `PROXY` указывается короткое имя (`version`, `winmm` или `dinput8`) **без** `_dll`, даже если `probe` выводит `version_dll`:
   ```cmake
   retrocc_add_game_dll(retrocc_my_game
       PROXY   version        # version | winmm | dinput8
       HOOKS   openal media   # openal | dsound | miles | xaudio2 | waveout | media
   )
   ```
2. Отредактируйте **`games/my_game/assets/retrocc/profile.ini`**: укажите `name`, `target_exe`, `hooks` и (если подключён `media`) `movie_ext` / `movie_dir`:
   ```ini
   [Profile]
   name = my_game
   target_exe = game.exe
   hooks = openal, media
   movie_ext = .ogv
   movie_dir = movie
   movie_before_open = 1
   movie_track_close = 0
   ```

---

## Шаг 3. Сборка прокси-DLL (`x64` или `x86`)

Используйте строго `build_x64/` для 64-битных игр и `build_x86/` для 32-битных:

**64-битная сборка (`build_x64/`):**
```powershell
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=my_game -DRETROCC_RENDER=auto
cmake --build build_x64 --parallel
```

**32-битная сборка (`build_x86/`, LLVM-MinGW `i686`):**
```powershell
cmake -S . -B build_x86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=i686-w64-mingw32-clang -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ -DRETROCC_GAME=my_game -DRETROCC_RENDER=auto
cmake --build build_x86 --parallel
```

*(Для multi-config генераторов MSVC используйте `-A x64` или `-A Win32` и `cmake --build build_x86 --config Release --parallel`.)*

**Где лежит готовая DLL:**
- Ninja: `build_x64/<proxy>.dll` или `build_x86/<proxy>.dll` (например, `build_x86/version.dll`).
- MSVC multi-config: `build_x64/Release/<proxy>.dll` или `build_x86/Release/<proxy>.dll`.

---

## Шаг 4. Установка DLL и стартового словаря

1. Скопируйте собранную `<proxy>.dll` рядом с `.exe` игры (`<game_dir>/<proxy>.dll`).
2. Скопируйте папку `games/my_game/assets/retrocc/` в `<game_dir>/retrocc/`.
3. Создайте заготовку словаря:
   ```powershell
   python tools/dict_tool.py init "<game_dir>\retrocc\lang\ru"
   ```

---

## Шаг 5. Поимка первого звука через `Audio Log`

1. Запустите игру. RetroCC создаст `<game_dir>/retrocc.log` и `<game_dir>/retrocc/config.ini` (по умолчанию с `lang = en`, поэтому сразу откройте **`F8`** → вкладка **`Subtitles` / `Субтитры`** и выберите язык `ru`, либо задайте `lang = ru` в `profile.ini`).
2. Перейдите в **`F8`** на вкладку **`Audio Log`** (в русском интерфейсе — **`Диагностика звука`**).
3. Вызовите в игре нужную реплику или звуковой эффект.
4. Посмотрите таблицу **`Audio Log`** (или включите **`Log Unmatched Audio`** / **`Лог неизвестных звуков`** и откройте `retrocc.log`): при наведении на строку `MISS` отображаются `CRC32`, `ID` и `FP` (64-битный аудио-отпечаток).

---

## Шаг 6. Добавление строки и проверка через `F10`

1. Откройте `<game_dir>/retrocc/lang/ru/subtitles.tsv` в редакторе с кодировкой UTF-8 и добавьте строку через `Tab`, подставив пойманный `CRC32` (8 hex-символов без `0x`):
   ```tsv
   crc32_u8	sfx_id	sfx_define	speaker	duration_sec	priority	text_en	text_ru	fingerprint
   1234abcd	0	intro_line	NPC	2.50	8	Watch your step.	Смотри под ноги.	0000000000000000
   ```
2. Вернитесь в игру и нажмите **`F10`** — RetroCC перечитает `profile.ini`, `config.ini` и словари без перезапуска.
3. Повторите звук: на экране появится субтитр, а в **`Audio Log`** статус сменится на **`CRC`** (зелёный).

---

## Куда двигаться дальше

- **[TOOLS.md](TOOLS.md)** — автоматизация сборки словаря через `dict_tool.py build` (Whisper / внешний CLI / HTTP ASR), `fingerprint_audio.py`, `align_srt.py`, `validate_tsv.py` и `package_release.py`.
- **[PORTING.md](PORTING.md)** — многоуровневый поиск (`CRC`/`ID`/`RES`/`FP`), приоритеты, кулдауны, `.srt`-ролики и гибридные C++-профили.
- **[THEMING.md](THEMING.md)** — полный справочник `config.ini` / `profile.ini`, кастомные шрифты, цвета спикеров и `OverlayHooks`.
