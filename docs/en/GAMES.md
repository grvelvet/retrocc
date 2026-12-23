# Supported Games & Built-in Profiles

*Language / Язык: **English** | [Русский](../ru/GAMES.md)*

← [README](../../README.md) · **Games** · [Quickstart](QUICKSTART.md) · [Porting](PORTING.md) · [Tools](TOOLS.md) · [Theming](THEMING.md) · [Reference](REFERENCE.md)

> **Note (WIP):** This repository currently hosts the RetroCC engine source code and the Zero-C++ template (`games/_template/`). Game-specific profile builds and subtitle packs (`blood_fs`, `manhunt`, `thief_gold`, `thief_remastered`) are still in progress and not yet published in this repository — use `_template` with [QUICKSTART.md](QUICKSTART.md) to build your own profile today.

| Game / Profile | Target `.exe` | Arch | Proxy DLL | Audio / Render | Profile Notes |
| --- | --- | --- | --- | --- | --- |
| **Blood: Fresh Supply** (`blood_fs`) | `anuket_x64.exe` | x64 | `version.dll` | OpenAL + Media + `KexFontSensor` / `auto` (GL/VK) | [games/blood_fs/README.md](../../games/blood_fs/README.md) |
| **Manhunt** (`manhunt`) | `manhunt.exe` | x86 | `version.dll` | Miles + `NativeSubsSensor` / `auto` (DX8) | [games/manhunt/README.md](../../games/manhunt/README.md) |
| **Thief Gold** (`thief_gold`) | `THIEF.EXE` | x86 | `winmm.dll` | OpenAL + DirectSound + Media + `cSfxSlot::Start` / `auto` (DX9) | [games/thief_gold/README.md](../../games/thief_gold/README.md) |
| **Thief: The Dark Project Remastered** (`thief_remastered`) | `Thief1Remastered.exe` | x64 | `winmm.dll` | `KexSndSensor` (`cKexSndMixer` / SDL3) + Media (`.webm`) / `auto` (Vulkan) | [games/thief_remastered/README.md](../../games/thief_remastered/README.md) |
| **New Game Template** (`_template`) | `*` (`profile.ini`) | x64 / x86 | `version.dll` | OpenAL + Media / `auto` | [Quickstart](QUICKSTART.md) · [Porting Guide](PORTING.md) |

---

## Installation & Controls

1. Build the profile DLL following [PORTING.md](PORTING.md#building-from-source-x64--x86) (or unpack a prebuilt release archive if available).
2. Copy `<proxy>.dll` (`version.dll`, `winmm.dll`, or `dinput8.dll`) and the `retrocc/` folder (containing `profile.ini` and `lang/<lang>/`) next to the game's `.exe`.
3. Launch the game:
   - **`F8`** — open settings overlay (language, `Game` / `Default` / `Custom` themes, `Retro Style`, live `Audio Log`).
   - **`F10`** — hot-reload `profile.ini`, `config.ini`, and subtitle dictionaries.

---

## Troubleshooting & Uninstall

- **Uninstall:** Delete `<proxy>.dll`, the `retrocc/` folder, and `retrocc.log` from the game directory. Original game files are never modified.
- **Conflict with ASI loaders or other mods:** If another mod already places `version.dll`, `winmm.dll`, or `dinput8.dll` in the game folder, rebuild the profile with a different `PROXY` value in `games/<profile>/CMakeLists.txt` (see [PORTING.md](PORTING.md#4-proxy-dlls-mod-compatibility--hotkeys)).
- **Linux / Proton (Steam):** set launch options to `WINEDLLOVERRIDES="version=n,b" %command%` (replace `version` with `winmm` or `dinput8` to match your proxy DLL).
- **Antivirus false positives:** Because RetroCC uses a proxy DLL and runtime hooking (`SafetyHook`) to render the overlay, some antivirus scanners may flag freshly built DLLs. You can always verify and compile the DLL directly from source.
