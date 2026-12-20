# RetroCC

**English** | [Русский](README.ru.md)

![Version](https://img.shields.io/badge/version-1.3.0-blue)
![C++23](https://img.shields.io/badge/C%2B%2B-23-00599C)
![Platform](https://img.shields.io/badge/platform-Windows%20x86%20%2F%20x64-lightgrey)
![License: MIT](https://img.shields.io/badge/license-MIT-green)

Modular C++23 subtitle & closed-captions overlay engine for classic PC games — **without modifying original game assets**.

- **Render backends (`-DRETROCC_RENDER=auto`):** DirectX 11, DirectX 9, DirectX 8, OpenGL, Vulkan (auto-detected at runtime).
- **Audio & Media hooks:** OpenAL (`OpenAL32.dll` / `soft_oal.dll` / `wrap_oal.dll`), DirectSound (`dsound.dll`), Miles (`mss32.dll`), XAudio2 (`2.8` / `2.9`), WaveOut (`winmm.dll`), and cutscene `.srt` playback (`MovieSubsSensor`).
- **In-game UI:** `F8` settings overlay (`Subtitles` / `Appearance` / `Audio Log`, `Game` / `Default` / `Custom` themes, `Retro Style`), `F10` hot-reload.

## Documentation

- [Supported Games](docs/en/GAMES.md) — built-in game profiles (`blood_fs`, `manhunt`, `thief_gold`) and player installation steps.
- [Quickstart Guide](docs/en/QUICKSTART.md) — 10-minute tutorial from cloning to your first subtitle line (Zero-C++).
- [Porting Guide](docs/en/PORTING.md) — building from source, audio/text/video hooks, dictionary formats, priorities, and hybrid C++ profiles.
- [Tools Reference](docs/en/TOOLS.md) — CLI/TUI `dict_tool.py`, Whisper / external / HTTP ASR, `.srt` alignment, TSV validation, and release packaging.
- [Theming Guide](docs/en/THEMING.md) — full `config.ini` / `profile.ini` reference, custom fonts, and `OverlayHooks`.
- [Changelog](CHANGELOG.md) — release history (`VERSION`: `1.3.0`).

## License

MIT License — see [LICENSE](LICENSE).
