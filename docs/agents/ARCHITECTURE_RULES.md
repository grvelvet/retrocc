# RetroCC — Architecture & Contribution Rules (`v1.3.1`)

Follow strict layer separation between the engine core (`src/core/`), platform/render/audio backends (`src/backends/`), and game profiles (`games/<game>/`). **Always read [CODE_MAP.md](CODE_MAP.md) first before exploring or editing code** instead of scanning the whole repository.

## 1. Layer Isolation

- **`src/core/`** (`retrocc/`, `runtime/`, `subs/`, `ui/`) — strictly game-agnostic core with no dependencies on `SafetyHook`, `Zydis`, graphics APIs, or audio SDKs. Do not add game-specific colors, fonts, banner geometry, names, or presets (`blood_fs`, `thief_gold`, `manhunt`, etc.) here.
- `src/core/` (`config.hpp`, `banner_renderer.cpp`) stores ONLY one neutral base preset `default_rcc` (`#101214`, rounded banner, `#F2EDE4` text).
- **`src/backends/`** (`input/`, `proxy/`, `render/`, `hooks/`) — platform hooks, render backends, and proxy DLLs. Also game-agnostic; profiles declare required modules via `retrocc_add_game_dll(PROXY ... HOOKS ... SOURCES ...)` in `games/<game>/CMakeLists.txt` (pass only `version` / `winmm` / `dinput8` without `_dll` to `PROXY`).
- **Zero-C++ by default:** for standard games without custom memory hooks, copy `games/_template/` and leave `CMakeLists.txt` without `SOURCES` (automatically links `src/backends/proxy/generic_profile.cpp`, while `target_exe`, `hooks`, movie options, and theme live in `assets/retrocc/profile.ini`). Do not create a boilerplate `game_profile.cpp` when `generic_profile.cpp` suffices.

## 2. Preserving Game Presets & Banner Settings

- When refactoring or cleaning `src/core/`, **never** delete or overwrite existing banner settings, palettes, or `OverlayHooks` of existing games.
- Define game-specific styling only at the game/profile level:
  - in `games/<game>/game_profile.cpp` (via `host.mutable_game_preset()` before `init_config()`, `host.ui.set_hooks(...)`, `backends::render::install_host(...)`, and `ProfileHost::run_dll_main(...)`),
  - and/or in `<game_dir>/retrocc/profile.ini` (layered before user `config.ini` and reloaded on `F10`; legacy `preset.ini` supported as fallback) and `games/<game>/assets/retrocc/config.ini`.

## 3. Scope Boundaries

- Engine work touches `src/core/`, `src/backends/`, `tools/`, and `tests/` without breaking existing profiles in `games/`.
- Game-specific work touches **only** `games/<game>/` (`CMakeLists.txt`, `profile.ini`, `assets/retrocc/config.ini`, `lang/<lang>/{subtitles,speakers,ui,docs}.tsv`, `movies/*.srt`, optional `game_profile.cpp` / sensors), without altering `src/core/` behavior for a single game.
- Offline extraction and transcription scripts belong in `tools/` (generic) or `scripts/<game>/` (game-specific), never mixed into C++ profiles under `games/<game>/`.

## 4. Build Directories & Mandatory Verification

- Use `CMakePresets.json` / `build.bat` (all **64-bit** builds go strictly into `build_x64/`, all **32-bit** builds into `build_x86/`):
  ```powershell
  .\build.bat x64 <game>
  .\build.bat x86 <game>
  ```
  Or directly via CMake presets (`x64`, `x86`, `x64-msvc`, `x86-msvc`):
  ```powershell
  cmake --preset x64 -DRETROCC_GAME=<game>
  cmake --build --preset x64 --parallel
  ctest --preset x64
  ```
- **Never** create per-game build directories (`build_<game>/`) or `build/` — reconfigure `build_x64/` or `build_x86/` with `-DRETROCC_GAME=<game>`.
- After code or structural changes:
  - run `ctest --preset x64` and/or `ctest --preset x86` (or `ctest --test-dir <build_dir> -C Release --output-on-failure`);
  - run `python -B tools/check_isolation.py`;
  - run `python -B -m unittest discover -s tests -v` when modifying `tools/` or `tests/`;
  - update [CODE_MAP.md](CODE_MAP.md) whenever files or contracts are added or moved.
- Switching between Ninja (`x64`/`x86`) and MSVC (`x64-msvc`/`x86-msvc`) presets for the same architecture requires deleting `build_<arch>/CMakeCache.txt` first.
