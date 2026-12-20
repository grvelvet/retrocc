# RetroCC — Architecture & Contribution Rules (`v1.3.0`)

Follow strict layer separation between the engine core (`src/core/`), platform/render/audio backends (`src/backends/`), and game profiles (`games/<game>/`). For the full file tree and runtime contracts, see [CODE_MAP.md](CODE_MAP.md).

## 1. Layer Isolation

- **`src/core/`** (`retrocc/`, `runtime/`, `subs/`, `ui/`) — strictly game-agnostic core with no dependencies on `SafetyHook`, `Zydis`, graphics APIs, or audio SDKs. Do not add game-specific colors, fonts, banner geometry, names, or presets (`blood_fs`, `thief_gold`, `manhunt`, etc.) here.
- `src/core/` (`config.hpp`, `banner_renderer.cpp`) stores ONLY one neutral base preset `default_rcc` (`#101214`, rounded banner, `#F2EDE4` text).
- **`src/backends/`** (`input/`, `proxy/`, `render/`, `hooks/`) — platform hooks, render backends, and proxy DLLs. Also game-agnostic; profiles declare required modules via `retrocc_add_game_dll(PROXY ... HOOKS ... SOURCES ...)` in `games/<game>/CMakeLists.txt`.
- **Zero-C++ by default:** for standard games without custom memory hooks, copy `games/_template/` and leave `CMakeLists.txt` without `SOURCES` (automatically links `src/backends/proxy/generic_profile.cpp`, while `target_exe`, `hooks`, movie options, and theme live in `assets/retrocc/profile.ini`). Do not create a boilerplate `game_profile.cpp` when `generic_profile.cpp` suffices.

## 2. Preserving Game Presets & Banner Settings

- When refactoring or cleaning `src/core/`, **never** delete or overwrite existing banner settings, palettes, or `OverlayHooks` of existing games.
- Define game-specific styling only at the game/profile level:
  - in `games/<game>/game_profile.cpp` (via `host.mutable_game_preset()` before `init_config()`, `host.ui.set_hooks(...)`, `backends::render::install_host(...)`, and `ProfileHost::run_dll_main(...)`),
  - and/or in `<game_dir>/retrocc/profile.ini` (layered before user `config.ini` and reloaded on `F10`; legacy `preset.ini` supported as fallback) and `games/<game>/assets/retrocc/config.ini`.

## 3. Scope Boundaries

- Engine work touches `src/core/`, `src/backends/`, `tools/`, and `tests/` without breaking existing profiles in `games/`.
- Game-specific work touches **only** `games/<game>/` (`subtitles.tsv`, `speakers.tsv`, `game_profile.cpp`, `profile.ini`, `assets/retrocc/config.ini`), without altering `src/core/` behavior for a single game.
- Offline extraction and transcription scripts belong in `tools/` (generic) or `scripts/<game>/` (game-specific), never mixed into C++ profiles under `games/<game>/`.

## 4. Build Directories & Mandatory Verification

- Perform all **64-bit** builds strictly in `build_x64/`:
  ```powershell
  cmake -S . -B build_x64 -G Ninja -DCMAKE_BUILD_TYPE=Release -DRETROCC_GAME=<game> -DRETROCC_RENDER=auto
  cmake --build build_x64 --parallel
  ctest --test-dir build_x64 -C Release --output-on-failure
  ```
- Perform all **32-bit** builds strictly in `build_x86/`:
  ```powershell
  cmake -S . -B build_x86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=i686-w64-mingw32-clang -DCMAKE_CXX_COMPILER=i686-w64-mingw32-clang++ -DRETROCC_GAME=<game> -DRETROCC_RENDER=auto
  cmake --build build_x86 --parallel
  ctest --test-dir build_x86 -C Release --output-on-failure
  ```
- **Never** create per-game build directories (`build_<game>/`) or `build/` — reconfigure `build_x64/` or `build_x86/` with `-DRETROCC_GAME=<game>`.
- After code or structural changes:
  - run `ctest --test-dir build_x64 -C Release --output-on-failure` and/or `ctest --test-dir build_x86 -C Release --output-on-failure`;
  - run `python -B tools/check_isolation.py`;
  - update [CODE_MAP.md](CODE_MAP.md) whenever files or contracts are added or moved.

## 5. Task Planning & Model Selection

- Before starting a non-trivial or multi-step task, break it down into concrete steps (table or list) specifying for each step:
  - **recommended model tier** (lightweight/fast for routine edits, tests, and template sensors; primary/senior model for architectural changes and low-level debugging),
  - **reasoning effort** (`Low` — routine edits, tests, template porting; `Medium` — lifecycle, COM, render hook debugging; `High` — architectural and cross-module contract changes; `Extra High` — deep redesign, thread races, and complex low-level debugging).
