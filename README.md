# RetroCC

*Language / Язык: **[English](#english)** | **[Русский](#русский)***

---

<a id="english"></a>

Modular C++23 subtitle & closed-captions overlay engine/framework for classic PC games — without modifying original game assets.

- **Render backends (`-DRETROCC_RENDER=auto`):** DirectX 11, DirectX 9, DirectX 8, OpenGL, Vulkan (auto-detected at runtime).
- **Audio & Media hooks:** OpenAL (`OpenAL32.dll` / `soft_oal.dll` / `wrap_oal.dll`), DirectSound (`dsound.dll`), Miles (`mss32.dll`), XAudio2 (`2.8` / `2.9`), WaveOut (`winmm.dll`), and cutscene `.srt` playback (`MovieSubsSensor`).
- **In-game UI:** `F8` settings overlay (`Subtitles` / `Appearance` / `Audio Log` tabs, `Game` / `Default` / `Custom` themes, `Retro Style`, live `Audio Log` with `CRC`/`ID`/`RES`/`FP`), `F10` hot-reload.

### Where to Start

| Goal | Document |
| --- | --- |
| Port a new game in 10 minutes (Zero-C++) | [Quickstart Guide](docs/en/QUICKSTART.md) |
| Deep-dive into audio/text/video hooks & formats | [Porting Guide](docs/en/PORTING.md) |
| Run CLI/TUI scripts, Whisper/ASR, `.srt` alignment & packaging | [Tools Reference](docs/en/TOOLS.md) |
| Customize themes, `config.ini` / `profile.ini`, fonts & `OverlayHooks` | [Theming Guide](docs/en/THEMING.md) |
| Release history & version | [Changelog](CHANGELOG.md) (`VERSION`: `1.3.0`) |

### Requirements

- **C++ build:** CMake >= 3.25, Ninja (or Visual Studio MSVC), and a C++23 compiler (LLVM-MinGW `clang++` or MSVC).
  - Internet access is required on the first CMake configure so `FetchContent` can download `safetyhook` (`v0.7.0`), `zydis`, `imgui` (`c84ec1e`), and `vulkan_headers` (`v1.3.296`). No external DirectX or Vulkan SDK installation is required.
- **Python tools (`tools/`):** Python 3.10+. Core scripts (`validate_tsv.py`, `check_isolation.py`, `package_release.py`, `align_srt.py`, plus `dict_tool.py` `probe`/`init`/`check`/`--asr none`) use the standard library only; optional decoding and Whisper packages are listed in [tools/requirements.txt](tools/requirements.txt) (`pip install -r tools/requirements.txt`).

### Build & Tests (x64 / x86)

Use `build_x64/` for 64-bit profiles and `build_x86/` for 32-bit profiles (`-DRETROCC_GAME=<profile>`, `-DRETROCC_RENDER=auto|dx11|dx9|dx8|gl|vulkan`):

**64-bit (`build_x64/`):**
```powershell
# Ninja (LLVM-MinGW or MSVC environment):
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=_template -DRETROCC_RENDER=auto
cmake --build build_x64 --parallel
ctest --test-dir build_x64 -C Release --output-on-failure

# Or MSVC multi-config:
# cmake -S . -B build_x64 -A x64 -DRETROCC_GAME=_template -DRETROCC_RENDER=auto
# cmake --build build_x64 --config Release --parallel
# ctest --test-dir build_x64 -C Release --output-on-failure
```

**32-bit (`build_x86/`, LLVM-MinGW `i686` or MSVC `Win32`):**
```powershell
# LLVM-MinGW x86:
cmake -S . -B build_x86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=i686-w64-mingw32-clang -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
cmake --build build_x86 --parallel
ctest --test-dir build_x86 -C Release --output-on-failure

# Or MSVC Win32:
# cmake -S . -B build_x86 -A Win32 -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
# cmake --build build_x86 --config Release --parallel
# ctest --test-dir build_x86 -C Release --output-on-failure
```

**Layer isolation check:**
```powershell
python -B tools/check_isolation.py
```

### Installing into a Game Directory

1. Take the built proxy DLL (`version.dll`, `winmm.dll`, or `dinput8.dll`) from:
   - Ninja: `build_x64/<proxy>.dll` or `build_x86/<proxy>.dll`
   - MSVC multi-config: `build_x64/Release/<proxy>.dll` or `build_x86/Release/<proxy>.dll`
2. Copy it next to the game's `.exe` (`<game_dir>/<proxy>.dll`).
3. Copy `games/<profile>/assets/retrocc/` (or create `<game_dir>/retrocc/` with `profile.ini` and `lang/<lang>/subtitles.tsv`) into `<game_dir>/retrocc/`.

### Built-in Game Profiles

| Profile | Target `.exe` | Arch | Proxy DLL | Audio / Render | Docs |
| --- | --- | --- | --- | --- | --- |
| `_template` | `*` (configurable in `profile.ini`) | x64 / x86 | `version.dll` | OpenAL + Media / `auto` | [Quickstart](docs/en/QUICKSTART.md) · [Porting Guide](docs/en/PORTING.md) |
| `blood_fs` | `anuket_x64.exe` | x64 | `version.dll` | OpenAL + Media + `KexFontSensor` / `auto` (GL/VK) | [games/blood_fs/README.md](games/blood_fs/README.md) |
| `manhunt` | `manhunt.exe` | x86 | `version.dll` | Miles + `NativeSubsSensor` / `auto` (DX8) | [games/manhunt/README.md](games/manhunt/README.md) |
| `thief_gold` | `THIEF.EXE` | x86 | `winmm.dll` | OpenAL + DirectSound + Media + `cSfxSlot::Start` / `auto` (DX9) | [games/thief_gold/README.md](games/thief_gold/README.md) |

- **License:** No `LICENSE` file is currently present in the repository root; check with the repository owner before redistributing.

---

<a id="русский"></a>

Модульный C++23 движок/фреймворк оверлея субтитров и closed captions для классических PC-игр без модификации оригинальных ресурсов.

- **Рендер-бэкенды (`-DRETROCC_RENDER=auto`):** DirectX 11, DirectX 9, DirectX 8, OpenGL, Vulkan (автодетект в рантайме).
- **Аудио- и медиа-хуки:** OpenAL (`OpenAL32.dll` / `soft_oal.dll` / `wrap_oal.dll`), DirectSound (`dsound.dll`), Miles (`mss32.dll`), XAudio2 (`2.8` / `2.9`), WaveOut (`winmm.dll`) и `.srt`-ролики (`MovieSubsSensor`).
- **Внутриигровой UI:** `F8` меню настроек (вкладки `Субтитры` / `Внешний вид` / `Диагностика звука`, темы `Game` / `Default` / `Custom`, `Ретро-стиль`, живой `Audio Log` с `CRC`/`ID`/`RES`/`FP`), `F10` горячая перезагрузка.

### С чего начать

| Задача | Документ |
| --- | --- |
| Подключить новую игру за 10 минут (Zero-C++) | [Быстрый старт](docs/ru/QUICKSTART.md) |
| Подробно разобрать хуки, форматы словарей и приоритеты | [Руководство по портированию](docs/ru/PORTING.md) |
| Использовать CLI/TUI-скрипты, Whisper/ASR, `.srt` и упаковку | [Справочник инструментов](docs/ru/TOOLS.md) |
| Настроить темы, `config.ini` / `profile.ini`, шрифты и `OverlayHooks` | [Настройка тем](docs/ru/THEMING.md) |
| История релизов и версия | [История изменений](CHANGELOG.md) (`VERSION`: `1.3.0`) |

### Требования

- **Сборка C++:** CMake >= 3.25, Ninja (или Visual Studio MSVC) и компилятор C++23 (LLVM-MinGW `clang++` или MSVC).
  - При первой конфигурации CMake требуется доступ в интернет для загрузки через `FetchContent` (`safetyhook` `v0.7.0`, `zydis`, `imgui` `c84ec1e`, `vulkan_headers` `v1.3.296`). Отдельная установка DirectX SDK или Vulkan SDK не нужна.
- **Утилиты Python (`tools/`):** Python 3.10+. Базовые скрипты (`validate_tsv.py`, `check_isolation.py`, `package_release.py`, `align_srt.py`, а также `dict_tool.py` `probe`/`init`/`check`/`--asr none`) работают на стандартной библиотеке; опциональные пакеты для декодирования и Whisper указаны в [tools/requirements.txt](tools/requirements.txt) (`pip install -r tools/requirements.txt`).

### Сборка и тесты (x64 / x86)

Используйте `build_x64/` для 64-битных профилей и `build_x86/` для 32-битных (`-DRETROCC_GAME=<profile>`, `-DRETROCC_RENDER=auto|dx11|dx9|dx8|gl|vulkan`):

**64-битная сборка (`build_x64/`):**
```powershell
# Ninja (LLVM-MinGW или среда MSVC):
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=_template -DRETROCC_RENDER=auto
cmake --build build_x64 --parallel
ctest --test-dir build_x64 -C Release --output-on-failure

# Либо MSVC multi-config:
# cmake -S . -B build_x64 -A x64 -DRETROCC_GAME=_template -DRETROCC_RENDER=auto
# cmake --build build_x64 --config Release --parallel
# ctest --test-dir build_x64 -C Release --output-on-failure
```

**32-битная сборка (`build_x86/`, LLVM-MinGW `i686` или MSVC `Win32`):**
```powershell
# LLVM-MinGW x86:
cmake -S . -B build_x86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=i686-w64-mingw32-clang -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
cmake --build build_x86 --parallel
ctest --test-dir build_x86 -C Release --output-on-failure

# Либо MSVC Win32:
# cmake -S . -B build_x86 -A Win32 -DRETROCC_GAME=<profile> -DRETROCC_RENDER=auto
# cmake --build build_x86 --config Release --parallel
# ctest --test-dir build_x86 -C Release --output-on-failure
```

**Проверка изоляции слоёв:**
```powershell
python -B tools/check_isolation.py
```

### Установка в папку игры

1. Заберите готовую прокси-DLL (`version.dll`, `winmm.dll` или `dinput8.dll`) из:
   - Ninja: `build_x64/<proxy>.dll` или `build_x86/<proxy>.dll`
   - MSVC multi-config: `build_x64/Release/<proxy>.dll` или `build_x86/Release/<proxy>.dll`
2. Скопируйте её рядом с `.exe` игры (`<game_dir>/<proxy>.dll`).
3. Скопируйте `games/<profile>/assets/retrocc/` (или соберите свой `<game_dir>/retrocc/` с `profile.ini` и `lang/<lang>/subtitles.tsv`) в `<game_dir>/retrocc/`.

### Готовые профили игр

| Профиль | Целевой `.exe` | Разрядность | Прокси-DLL | Аудио / Рендер | Справка |
| --- | --- | --- | --- | --- | --- |
| `_template` | `*` (задаётся в `profile.ini`) | x64 / x86 | `version.dll` | OpenAL + Media / `auto` | [Быстрый старт](docs/ru/QUICKSTART.md) · [Портирование](docs/ru/PORTING.md) |
| `blood_fs` | `anuket_x64.exe` | x64 | `version.dll` | OpenAL + Media + `KexFontSensor` / `auto` (GL/VK) | [games/blood_fs/README.md](games/blood_fs/README.md) |
| `manhunt` | `manhunt.exe` | x86 | `version.dll` | Miles + `NativeSubsSensor` / `auto` (DX8) | [games/manhunt/README.md](games/manhunt/README.md) |
| `thief_gold` | `THIEF.EXE` | x86 | `winmm.dll` | OpenAL + DirectSound + Media + `cSfxSlot::Start` / `auto` (DX9) | [games/thief_gold/README.md](games/thief_gold/README.md) |

- **Лицензия:** файл `LICENSE` в корне репозитория отсутствует; перед распространением уточните условия у автора репозитория.
