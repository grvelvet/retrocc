<h1 align="center">RetroCC</h1>

<p align="center">
  <strong>English</strong> | <a href="README.ru.md">Русский</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/version-1.3.0-blue" alt=""> <img src="https://img.shields.io/badge/C%2B%2B-23-00599C" alt=""> <img src="https://img.shields.io/badge/platform-Windows%20x86%20%2F%20x64-lightgrey" alt=""> <img src="https://img.shields.io/badge/license-MIT-green" alt="">
</p>

Modular C++23 subtitle & closed-captions overlay engine for classic PC games — **without modifying original game assets**.

## Why RetroCC?

Most games from the late 1990s and 2000s had no subtitles at all. Official translations were usually limited to five core languages and only covered menus and documents, leaving spoken dialogue untranslated. Text was often locked inside proprietary archives, so localizing a game meant unpacking assets and patching the `.exe`.

RetroCC, which grew out of the [HLCC](https://github.com/grvelvet/HLCC) subtitle engine for *Half-Life*, lets you add subtitles in dozens of languages without touching original game files. A proxy DLL next to the `.exe` intercepts audio and rendering on the fly, reading multi-language subtitles and `[CC]` cues from plain `.tsv` or `.srt` files. Modern render backends for remasters are supported as well.

To add a new game, build the `.dll` from source and transcribe/tag dialogue either manually or with speech-recognition models. If a rare engine requires custom C++ hooks, the documentation includes a step-by-step guide. *(The engine and Zero-C++ template are ready for modders today; prebuilt game packs listed in [Supported Games](docs/en/GAMES.md) are still WIP.)*

## Features

- **Render backends (`-DRETROCC_RENDER=auto`):** DirectX 11, DirectX 9, DirectX 8, OpenGL, Vulkan (auto-detected at runtime).
- **Audio & Media hooks:** OpenAL (`OpenAL32.dll` / `soft_oal.dll` / `wrap_oal.dll`), DirectSound (`dsound.dll`), Miles (`mss32.dll`), XAudio2 (`2.8` / `2.9`), WaveOut (`winmm.dll`), and cutscene `.srt` playback (`MovieSubsSensor`).
- **In-game UI:** `F8` settings overlay (`Subtitles` / `Appearance` / `Audio Log`, `Game` / `Default` / `Custom` themes, `Retro Style`), `F10` hot-reload.

## Documentation

- [Supported Games](docs/en/GAMES.md) — reference game profiles (WIP) and player installation/troubleshooting notes.
- [Quickstart Guide](docs/en/QUICKSTART.md) — 10-minute tutorial from cloning to your first subtitle line (Zero-C++).
- [Porting Guide](docs/en/PORTING.md) — building from source, audio/text/video hooks, dictionary formats, priorities, and hybrid C++ profiles.
- [Tools Reference](docs/en/TOOLS.md) — CLI/TUI `dict_tool.py`, Whisper / external / HTTP ASR, `.srt` alignment, TSV validation, and release packaging.
- [Theming Guide](docs/en/THEMING.md) — full `config.ini` / `profile.ini` reference, custom fonts, and `OverlayHooks`.
- [Changelog](CHANGELOG.md) — release history (`VERSION`: `1.3.0`).

## License

MIT License — see [LICENSE](LICENSE).
