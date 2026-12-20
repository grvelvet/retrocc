# RetroCC Quickstart (10-Minute Guide)

*Language / Язык: **English** | [Русский](../ru/QUICKSTART.md)*

← [README](../../README.md) · [Games](GAMES.md) · **Quickstart** · [Porting](PORTING.md) · [Tools](TOOLS.md) · [Theming](THEMING.md)

This linear tutorial walks you from cloning the repository to seeing your first live subtitle line in a new game using a **Zero-C++ profile** (no C++ coding required).

---

## Prerequisites

- **C++23 build tools:** CMake `>= 3.25`, Ninja (or Visual Studio MSVC), and a C++23 compiler (LLVM-MinGW `clang++` or MSVC). Internet access is needed on the first configure for `FetchContent` (`safetyhook`, `zydis`, `imgui`, `vulkan_headers`).
- **Python 3.10+:** required for `tools/dict_tool.py` (standard library only for `probe`, `init`, `check`, and `--asr none`).

---

## Step 1. Inspect the Target Game (`probe`)

Point `dict_tool.py probe` at the game's `.exe` or installation folder:

```powershell
python tools/dict_tool.py probe "C:\Games\MyGame\game.exe"
```

Note four lines from the output:
- **`Target`** — executable name and architecture (`x86` or `x64`).
- **`Proxy`** — which system DLL the game imports (`version.dll`, `winmm.dll`, or `dinput8.dll`).
- **`Audio`** — detected audio API (`OpenALSensor`, `DirectSoundSensor`, `MilesSensor`, `XAudio2Sensor`, or `WaveOutSensor`).
- **`Movies`** — cutscene video extensions (e.g. `.ogv`, `.avi`, `.bik`), if any.

---

## Step 2. Copy `games/_template` to `games/<my_game>`

Copy the template folder:

```powershell
Copy-Item -Recurse games\_template games\my_game
```

1. Edit **`games/my_game/CMakeLists.txt`** to match your `probe` result (keep `SOURCES` omitted to use the built-in Zero-C++ `generic_profile.cpp`). Note: pass only the stem (`version`, `winmm`, or `dinput8`) to `PROXY` — omit `_dll` even if `probe` prints `version_dll`:
   ```cmake
   retrocc_add_game_dll(retrocc_my_game
       PROXY   version        # version | winmm | dinput8
       HOOKS   openal media   # openal | dsound | miles | xaudio2 | waveout | media
   )
   ```
2. Edit **`games/my_game/assets/retrocc/profile.ini`** and set `name`, `target_exe`, `hooks`, and (if using `media`) `movie_ext` / `movie_dir`:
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

## Step 3. Build the Proxy DLL (`x64` or `x86`)

Always use `build_x64/` for 64-bit games and `build_x86/` for 32-bit games:

**64-bit (`build_x64/`):**
```powershell
cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=my_game -DRETROCC_RENDER=auto
cmake --build build_x64 --parallel
```

**32-bit (`build_x86/`, LLVM-MinGW `i686`):**
```powershell
cmake -S . -B build_x86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=i686-w64-mingw32-clang -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ -DRETROCC_GAME=my_game -DRETROCC_RENDER=auto
cmake --build build_x86 --parallel
```

*(With MSVC multi-config generators, use `-A x64` or `-A Win32` and `cmake --build build_x86 --config Release --parallel`.)*

**Output DLL path:**
- Ninja: `build_x64/<proxy>.dll` or `build_x86/<proxy>.dll` (e.g. `build_x86/version.dll`).
- MSVC multi-config: `build_x64/Release/<proxy>.dll` or `build_x86/Release/<proxy>.dll`.

---

## Step 4. Install DLL and Starter Dictionary

1. Copy the built `<proxy>.dll` next to the game's `.exe` (`<game_dir>/<proxy>.dll`).
2. Copy `games/my_game/assets/retrocc/` into `<game_dir>/retrocc/`.
3. Initialize a starter dictionary folder:
   ```powershell
   python tools/dict_tool.py init "<game_dir>\retrocc\lang\en"
   ```

---

## Step 5. Capture Your First Sound via `Audio Log`

1. Launch the game. RetroCC creates `<game_dir>/retrocc.log` and `<game_dir>/retrocc/config.ini`.
2. Press **`F8`** to open the Settings overlay and switch to the **`Audio Log`** tab.
3. Trigger a voice line or sound effect in the game.
4. Look at the **`Audio Log`** table (or enable **`Log Unmatched Audio`** and check `retrocc.log`): hover over a `MISS` row to see its `CRC32`, `ID`, and `FP` (64-bit audio fingerprint).

---

## Step 6. Add the Line and Hot-Reload with `F10`

1. Open `<game_dir>/retrocc/lang/en/subtitles.tsv` in a UTF-8 editor and add a tab-separated row using the captured `CRC32` (8 lowercase hex digits, without `0x`):
   ```tsv
   crc32_u8	sfx_id	sfx_define	speaker	duration_sec	priority	text_en	text_ru	fingerprint
   1234abcd	0	intro_line	NPC	2.50	8	Watch your step.	Watch your step.	0000000000000000
   ```
2. Return to the game and press **`F10`** — RetroCC reloads `profile.ini`, `config.ini`, and `subtitles.tsv` without restarting.
3. Replay the sound: your subtitle appears on screen, and **`Audio Log`** now marks it as **`CRC`** (green).

---

## Next Steps

- **[TOOLS.md](TOOLS.md)** — automate dictionary creation with `dict_tool.py build` (Whisper / external CLI / HTTP ASR), `fingerprint_audio.py`, `align_srt.py`, `validate_tsv.py`, and `package_release.py`.
- **[PORTING.md](PORTING.md)** — multi-tier matching (`CRC`/`ID`/`RES`/`FP`), priorities, cooldowns, `.srt` cutscenes, and hybrid C++ profiles.
- **[THEMING.md](THEMING.md)** — full `config.ini` / `profile.ini` reference, custom fonts, speaker colors, and `OverlayHooks`.
