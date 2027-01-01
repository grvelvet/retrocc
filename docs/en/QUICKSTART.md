# RetroCC Quickstart (10-Minute Guide)

*Language / Язык: **English** | [Русский](../ru/QUICKSTART.md)*

← [README](../../README.md) · [Games](GAMES.md) · **Quickstart** · [Porting](PORTING.md) · [Tools](TOOLS.md) · [Theming](THEMING.md) · [Reference](REFERENCE.md)

This linear tutorial walks you from cloning the repository to **catching your first audio hook and verifying that interception & rendering work** using a **Zero-C++ profile** (no C++ coding required). Once verified, you unpack the game's audio archives and feed them into the transcriber (`dict_tool.py build`).

> **Tip:** Prefer a menu over CLI flags? Run `python tools/dict_tool.py` with no arguments to open an interactive bilingual (EN/RU) TUI covering `probe`, `init`, `build`, `align`, `fingerprint`, `check`, and `package`.

---

## Prerequisites

1. **Install build tools, Git, and Python 3.10+** (one-line `winget` command on Windows):
   ```powershell
   winget install Kitware.CMake Ninja-build.Ninja MartinStorsjo.LLVM-MinGW.UCRT Git.Git Python.Python.3.13
   ```
   **Close and reopen PowerShell / your terminal after installing** so `PATH` updates (`cmake`, `ninja`, `git`, and `python` are recognized). *(Internet access is also needed on the first configure for `FetchContent`: `safetyhook`, `zydis`, `imgui`, `vulkan_headers`.)*
2. **Clone the repository:**
   ```powershell
   git clone https://github.com/grvelvet/retrocc.git
   cd retrocc
   ```

---

## Step 1. Inspect the Target Game (`probe`)

Point `dict_tool.py probe` at the game's `.exe` or installation folder:

```powershell
python tools/dict_tool.py probe "C:\Games\MyGame\game.exe"
```

Example output (shows detected architecture, proxy DLL, render/audio APIs, game archives with **engine & unpacker hints**, and cutscene formats):
```text
Target   : game.exe (x86)
Proxy    : version.dll
Render   : DX9
Audio    : DirectSoundSensor
Archives : .pak(3), .fsb(2)
Unpack   : .fsb: FMOD audio bank (vgmstream / fsb_aud_extr) | .pak: id Tech 1/2 / GoldSrc / CryEngine (PakScape / QuickBMS)
Movies   : .bik(12)
Hint     : copy games/_template -> games/<game>, PROXY version, build x86 (.\build.bat x86 <game>)
```
*(If `probe` detects a ZIP-based `.pak` or `.pk3`/`.pk4`/`.crf`/`.zip`/`.iwd`/`.gro`/`.hpk`/`.kpf`, it reports `dict_tool build reads directly` — no unpacker needed.)*

Note the key lines from the output:
- **`Target`** — executable name and architecture (`x86` or `x64`).
- **`Proxy`** — which system DLL the game imports (`version.dll`, `winmm.dll`, or `dinput8.dll`). In `CMakeLists.txt`, pass the stem shown in `Hint` (`version`, `winmm`, or `dinput8`).
- **`Audio`** — detected audio API. Map it to the `HOOKS` token:

  | `probe` Output | `HOOKS` Token |
  | --- | --- |
  | `OpenALSensor` | `openal` |
  | `DirectSoundSensor` | `dsound` |
  | `MilesSensor (mss32.dll)` | `miles` |
  | `CrySoundSensor (crysound.dll)` | `crysound` |
  | `XAudio2Sensor` | `xaudio2` |
  | `winmm (waveOut/PlaySound ...)` | `waveout` |
  | Cutscene videos in `Movies` | `media` |

  *(If `probe` reports `Custom (FMOD)`, `Custom (BASS)`, or `not detected`, the Zero-C++ template won't capture audio automatically — you'll need a custom sensor in C++; see [PORTING.md](PORTING.md).)*
- **`Movies`** — cutscene video extensions (e.g. `.ogv`, `.avi`, `.bik`), if any.
- **`Archives` / `Unpack`** — heuristic hints based on file extensions and ZIP magic bytes (`.pak`, for example, is used by many different engines). Check what engine and archive format your game actually uses before unpacking audio. *(ZIP-based archives like `.pk3`, `.pk4`, `.crf`, `.zip`, `.iwd`, `.gro`, `.hpk`, `.kpf`, and ZIP `.pak` can be passed straight to `dict_tool.py build`.)*

---

## Step 2. Copy `games/_template` to `games/<my_game>`

Copy the template folder:

```powershell
Copy-Item -Recurse games\_template games\my_game
```

1. Edit **`games/my_game/CMakeLists.txt`** to match your `probe` result (keep `SOURCES` omitted to use the built-in Zero-C++ `generic_profile.cpp`). If the game has no cutscenes, simply omit `media`:
   ```cmake
   retrocc_add_game_dll(retrocc_my_game
       PROXY   version        # version | winmm | dinput8 (no _dll suffix!)
       HOOKS   openal media   # openal | dsound | miles | crysound | xaudio2 | waveout | media
   )
   ```
2. Edit **`games/my_game/assets/retrocc/profile.ini`** and set `name`, `target_exe`, and `hooks` (if using `media`, set `movie_ext` and `movie_dir`, matched case-insensitively; leave `movie_before_open` / `movie_track_close` at defaults unless cutscene subs start off-timing or stay stuck when skipping):
   ```ini
   [Profile]
   name = my_game
   target_exe = game.exe
   hooks = openal, media
   movie_ext = .ogv
   movie_dir = movie
   movie_before_open = 1
   movie_track_close = 0

   [General]
   profile = my_game
   ; lang = en   ; optional initial language folder before config.ini is created
   ```

---

## Step 3. Build the Proxy DLL (`x64` or `x86`)

Run `build.bat` with the matching architecture (`x64` or `x86`; use `x64-msvc` / `x86-msvc` for Visual Studio MSVC):

```powershell
# 64-bit:
.\build.bat x64 my_game

# 32-bit:
.\build.bat x86 my_game
```

> **Good to know:**
> - On the **first run**, `[1/3] Configure` silently downloads dependencies (`FetchContent`) and may appear paused for 1–2 minutes — wait for it to finish.
> - Switching between Ninja (`x64`/`x86`) and MSVC (`x64-msvc`/`x86-msvc`) presets for the same architecture requires deleting `build_x64\CMakeCache.txt` (or `build_x86\CMakeCache.txt`) first.

*(Under the hood `build.bat` runs `cmake --preset <arch> -DRETROCC_GAME=my_game`, `cmake --build --preset <arch>`, `ctest --preset <arch>`, and `tools/check_isolation.py` using [CMakePresets.json](../../CMakePresets.json).)*

**Output DLL path:**
- `x64` / `x86` (Ninja): `build_x64/<proxy>.dll` or `build_x86/<proxy>.dll` (e.g. `build_x86/version.dll`).
- `x64-msvc` / `x86-msvc`: `build_x64/Release/<proxy>.dll` or `build_x86/Release/<proxy>.dll`.

---

## Step 4. Install DLL and Starter Dictionary

Replace `<game_dir>` below with your actual game folder (for example, `C:\Games\MyGame`):

1. Copy the built `<proxy>.dll` next to the game's `.exe` (`<game_dir>/<proxy>.dll`).
2. Copy `games/my_game/assets/retrocc/` into `<game_dir>/retrocc/`.
3. Initialize a starter dictionary folder:
   ```powershell
   python tools/dict_tool.py init "<game_dir>\retrocc\lang\en"
   ```

---

## Step 5. Smoke-Test Your First Sound via `Audio Log`

> **You do not have to capture the whole game manually.** Steps 5–6 only test **one sound** to confirm that the DLL, audio hook, and overlay are working. For the full game, run `python tools/dict_tool.py build <audio_folder_or_archive> <lang_dir>` — it batch-computes `CRC32`, duration, and 64-bit fingerprints for all audio files and can transcribe speech automatically via Whisper / external / HTTP ASR (see [TOOLS.md](TOOLS.md)). Keep `Audio Log` for smoke tests and rare missing sounds.

1. Launch the game. RetroCC creates `<game_dir>/retrocc.log` and `<game_dir>/retrocc/config.ini`.
   *(If `retrocc.log` is not created or `F8` does not open, check proxy DLL name and `x86`/`x64` bitness in [PORTING.md](PORTING.md#6-debugging-checklist).)*
2. Press **`F8`** to open the Settings overlay and switch to the **`Audio Log`** tab.
3. Enable **`Log Unmatched Audio`** so unknown sound hashes are written to `<game_dir>/retrocc.log` (tooltip text inside the overlay cannot be selected/copied, so copying from `retrocc.log` is much easier).
4. Trigger a voice line or sound effect in the game. You'll see a `MISS` row in **`Audio Log`** and a line like this in `retrocc.log`:
   ```text
   audio: unmatched crc=0x1234abcd fp=0x0123456789abcdef fmt=22050Hz/1ch/16bit dur=1420ms rel=false dist=0
   ```

---

## Step 6. Add the Line and Hot-Reload with `F10`

1. Open `<game_dir>/retrocc/lang/en/subtitles.tsv` in a UTF-8 code/text editor (**VS Code** or **Notepad++** — avoid Excel, which can break encoding/quoting). Add a row separated by real **`Tab`** characters (not spaces), using the captured `CRC32` (8 lowercase hex digits, without `0x`):
   ```tsv
   crc32_u8	sfx_id	sfx_define	speaker	duration_sec	priority	text_en	text_ru	fingerprint
   1234abcd	0	intro_line	NPC	2.50	8	Watch your step.	Watch your step.	0000000000000000
   ```
2. Return to the game and press **`F10`** — RetroCC reloads `profile.ini`, `config.ini`, and `subtitles.tsv` without restarting.
3. Replay the sound: your subtitle appears on screen, and a **new** green **`CRC`** row appears at the top of **`Audio Log`** (previous `MISS` rows stay in history).

## Next Steps (Building the Full Dictionary)

Now that the audio hook and overlay are confirmed working, do **not** add lines one by one — process the whole game at once:

1. **Find & unpack all game audio files** using the hint from Step 1's `Unpack` line (if the archive is `.zip`/`.crf`/`.pk3`/etc., `dict_tool.py build` reads it directly without unpacking).
2. **Feed the audio folder/archive into the transcriber:**
   ```powershell
   python tools/dict_tool.py build "D:\ExtractedAudio" "<game_dir>\retrocc\lang\en" --lang en
   ```
   This batch-computes `CRC32`, durations, and 64-bit fingerprints and transcribes speech via Whisper (or any external CLI / HTTP ASR — see [TOOLS.md](TOOLS.md)).
3. **Translate & polish:** edit column 8 (`text_ru`, used as target text for any language), align cutscene `.srt` files (`align`), validate (`check --fix`), and package (`package`).

Further reading:
- **[TOOLS.md](TOOLS.md)** — full CLI/TUI guide, Whisper GPU setup, external/HTTP ASR, `.srt` alignment, and packaging.
- **[PORTING.md](PORTING.md)** — multi-tier matching (`CRC`/`ID`/`RES`/`FP`), priorities, cooldowns, `.srt` cutscenes, and hybrid C++ profiles.
- **[THEMING.md](THEMING.md)** — full `config.ini` / `profile.ini` reference, custom fonts, speaker colors, and `OverlayHooks`.
