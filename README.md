<h1 align="center">RetroCC</h1>

<p align="center">
  <strong>English</strong> | <a href="README.ru.md">Русский</a>
</p>

<p align="center">
  <img src="https://img.shields.io/badge/version-1.3.0-blue" alt=""> <img src="https://img.shields.io/badge/C%2B%2B-23-00599C" alt=""> <img src="https://img.shields.io/badge/platform-Windows%20x86%20%2F%20x64-lightgrey" alt=""> <img src="https://img.shields.io/badge/license-MIT-green" alt="">
</p>

Modular C++23 subtitle & closed-captions overlay engine for classic PC games — **without modifying original game assets**.

## Why RetroCC?

Many classic PC games and console ports from the late 1990s and 2000s shipped with **no in-game subtitles at all** — often English-only, with captions limited to cutscenes or, in rare cases, text hardcoded inside proprietary archives. Adding subtitles or a translation meant patching game resources and `.exe` binaries, which is how most fan localizations and mods have traditionally been built.

RetroCC grew out of [HLCC](https://github.com/grvelvet/HLCC) (a subtitle engine for the original *Half-Life*) as a universal overlay: drop a proxy DLL next to the `.exe` to intercept audio/video events and the game's renderer on the fly, displaying customizable multi-language subtitles and `[CC]` cues from plain `.tsv` / `.srt` files without touching original game files. Modern render backends are included for remasters as well. Porting a game is still meticulous work, but the heavy lifting is already done — in rare cases a bit of C++ is needed, and that workflow is covered in the documentation.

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
