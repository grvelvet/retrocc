# Contributing to RetroCC

Thank you for contributing! RetroCC enforces strict separation between the game-agnostic core, platform/render backends, and individual game profiles.

## Architecture Rules

- **`src/core/`** must stay completely game-agnostic (no `SafetyHook`, `Zydis`, graphics APIs, audio SDKs, or game-specific names/presets).
- **`src/backends/`** contains reusable hooks, proxies, input capture, and render backends.
- **`games/<game>/`** contains game-specific configs, assets, and optional custom sensors. Prefer the **Zero-C++** template (`games/_template/`, no `SOURCES` in `CMakeLists.txt`).
- **Build directories:** always build 64-bit in `build_x64/` and 32-bit in `build_x86/` — do not create per-game `build_<game>/` directories.

Full contract details: [docs/agents/ARCHITECTURE_RULES.md](docs/agents/ARCHITECTURE_RULES.md) and [docs/agents/CODE_MAP.md](docs/agents/CODE_MAP.md).

## Before Opening a Pull Request

1. **Build & run C++ tests** (using `build.bat` or `CMakePresets.json`):
   ```powershell
   .\build.bat x64 _template
   .\build.bat x86 _template
   ```
   *(When switching between Ninja and MSVC presets for the same architecture, delete `build_<arch>/CMakeCache.txt` first.)*
2. **Run Python checks & tool tests:**
   ```powershell
   python -B tools/check_isolation.py
   python -B -m unittest discover -s tests -v
   ```
3. **Validate any modified TSV dictionaries:**
   ```powershell
   python tools/dict_tool.py check "<lang_dir>" --fix
   ```
4. **Update documentation** (`docs/en/`, `docs/ru/`, and `docs/agents/CODE_MAP.md`) when adding or renaming files, CLI flags, or config keys.
