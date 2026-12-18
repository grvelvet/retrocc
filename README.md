# RetroCC (v1.3.0)

*Language / Язык: **[English](#english)** | **[Русский](#русский)***

<a id="english"></a>

Modular C++23 subtitle & closed-captions overlay engine/framework for classic PC games — without modifying original game assets.

- **Render backends (`-DRETROCC_RENDER=auto`):** DirectX 11, DirectX 9, DirectX 8, OpenGL, Vulkan (auto-detected at runtime).
- **Audio & Media hooks:** OpenAL, DirectSound, Miles (`mss32.dll`), XAudio2 (`2.8`/`2.9`), WaveOut (`winmm.dll`), and cutscene `.srt` playback (`MovieSubsSensor`).
- **In-game UI:** `F8` settings overlay (`Game` / `Default` / `Custom` themes, `Retro Pixelation`, live `Audio Log` with `CRC`/`ID`/`RES`/`FP`), `F10` hot-reload.

### Build & Tests

Requires CMake >= 3.25, Ninja, and a C++23 compiler (LLVM-MinGW `clang++` or MSVC).

```powershell
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=_template -DRETROCC_RENDER=auto
cmake --build build_x64
ctest --test-dir build_x64 --output-on-failure
```

Use `build_x64` for 64-bit games and `build_x86` for 32-bit games.

### Adding a New Game Profile

1. Copy `games/_template` to `games/<my_game>`.
2. Set `PROXY` (`version` | `winmm` | `dinput8`) and `HOOKS` (`openal` | `dsound` | `miles` | `xaudio2` | `waveout` | `media`) in `games/<my_game>/CMakeLists.txt`.
3. Configure `[Profile]` and theme defaults in `games/<my_game>/assets/retrocc/profile.ini` (add `game_profile.cpp` to `SOURCES` only for custom memory hooks).

### Documentation

- [Porting Guide](docs/PORTING.md) — audio/text/video hooking, `subtitles.tsv` format, `tools/dict_tool.py`, release packaging.
- [Theming Guide](docs/THEMING.md) — `profile.ini`, `config.ini`, custom fonts, and `OverlayHooks`.
- [Best Practices](docs/BEST_PRACTICES.md) — architecture rules and common pitfalls.
- [Changelog](CHANGELOG.md) — release history.

---

<a id="русский"></a>

Модульный C++23 движок/фреймворк оверлея субтитров и closed captions для классических PC-игр без модификации оригинальных ресурсов.

- **Рендер-бэкенды (`-DRETROCC_RENDER=auto`):** DirectX 11, DirectX 9, DirectX 8, OpenGL, Vulkan (автодетект в рантайме).
- **Аудио и видео-хуки:** OpenAL, DirectSound, Miles (`mss32.dll`), XAudio2 (`2.8`/`2.9`), WaveOut (`winmm.dll`) и `.srt` ролики (`MovieSubsSensor`).
- **Внутриигровой UI:** `F8` меню настроек (темы `Game` / `Default` / `Custom`, `Retro Pixelation`, живой `Audio Log` с `CRC`/`ID`/`RES`/`FP`), `F10` горячая перезагрузка.

### Сборка и тесты

Требуются CMake >= 3.25, Ninja и компилятор C++23 (LLVM-MinGW `clang++` или MSVC).

```powershell
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=_template -DRETROCC_RENDER=auto
cmake --build build_x64
ctest --test-dir build_x64 --output-on-failure
```

Используйте `build_x64` для 64-битных игр и `build_x86` для 32-битных.

### Добавление нового игрового профиля

1. Скопируйте `games/_template` в `games/<my_game>`.
2. Укажите `PROXY` (`version` | `winmm` | `dinput8`) и `HOOKS` (`openal` | `dsound` | `miles` | `xaudio2` | `waveout` | `media`) в `games/<my_game>/CMakeLists.txt`.
3. Задайте `[Profile]` и тему в `games/<my_game>/assets/retrocc/profile.ini` (добавляйте `game_profile.cpp` в `SOURCES` только для нестандартных хуков в память).

### Документация

- [Руководство по портированию](docs/PORTING.md) — поиск звуков/текста/видео, формат `subtitles.tsv`, `tools/dict_tool.py`, упаковка релиза.
- [Настройка тем](docs/THEMING.md) — `profile.ini`, `config.ini`, кастомные шрифты и `OverlayHooks`.
- [Как надо и не надо](docs/BEST_PRACTICES.md) — правила архитектуры и частые ошибки.
- [История изменений](CHANGELOG.md) — список релизов.
