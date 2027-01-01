# RetroCC Modding & Build Tools Reference

*Language / Язык: **English** | [Русский](../ru/TOOLS.md)*

← [README](../../README.md) · [Games](GAMES.md) · [Quickstart](QUICKSTART.md) · [Porting](PORTING.md) · **Tools** · [Theming](THEMING.md) · [Reference](REFERENCE.md)

## Contents
- [1. Modder Pipeline Overview](#1-modder-pipeline-overview)
- [2. `tools/dict_tool.py` — Unified CLI & TUI](#2-toolsdict_toolpy--unified-cli--tui)
- [3. ASR Backends (`dict_tool.py build`) & Post-Processing](#3-asr-backends-dict_toolpy-build--post-processing)
- [4. Cutscene `.srt` Alignment (`dict_tool.py align`)](#4-cutscene-srt-alignment-dict_toolpy-align)
- [5. 64-Bit Audio Fingerprints (`dict_tool.py fingerprint`)](#5-64-bit-audio-fingerprints-dict_toolpy-fingerprint)
- [6. Dictionary Validation (`dict_tool.py check`)](#6-dictionary-validation-dict_toolpy-check)
- [7. Release `.zip` Packaging (`dict_tool.py package`)](#7-release-zip-packaging-dict_toolpy-package)
- [8. `tools/check_isolation.py` — Layer Isolation Audit](#8-toolscheck_isolationpy--layer-isolation-audit)
- [9. Internal Modules (`tools/lib/`)](#9-internal-modules-toolslib)
- [10. Game-Specific Offline Scripts (`scripts/<game>/`)](#10-game-specific-offline-scripts-scriptsgame)

---

## 1. Modder Pipeline Overview

All modder workflows run through a single entry point — **`tools/dict_tool.py`** (Python 3.10+). Core commands use Python stdlib only; for non-WAV decoding (`OGG`/`MP3`/`FLAC`/`WMA`/`AVI`) and built-in Whisper, install optional dependencies from [tools/requirements.txt](../../tools/requirements.txt):

```powershell
pip install -r tools/requirements.txt
# Optional for faster-whisper on NVIDIA GPU (Windows):
pip install nvidia-cublas-cu12 nvidia-cudnn-cu12
```

```text
1. Recon .exe / archives        ->  dict_tool.py probe <game.exe>
   (if archive is not ZIP-like, extract WAV/OGG first using the tool shown in `Unpack`)
2. Create starter TSVs          ->  dict_tool.py init <lang_dir>
3. Index audio + run ASR        ->  dict_tool.py build <audio_src> <lang_dir> [--asr ...]
   (only for 8-col TSVs w/o FP) ->  dict_tool.py fingerprint <audio_src> --out <lang_dir>/fingerprints.tsv
4. Translate & clean up text    ->  edit column 8 (`text_ru`) — used as target text for ANY lang code
5. Align cutscene .srt files    ->  dict_tool.py align <lang_dir>/movies --media <game_movies>
6. Clean & validate TSVs        ->  dict_tool.py check <lang_dir> --fix
7. Package release .zip         ->  dict_tool.py package --game-dir <game_dir> --game-name <game> --dll <dll>
```

*(Engine developers and CI also run `python -B tools/check_isolation.py` — see [Section 8](#8-toolscheck_isolationpy--layer-isolation-audit).)*

---

## 2. `tools/dict_tool.py` — Unified CLI & TUI

**Interactive TUI:** Running `python tools/dict_tool.py` with no arguments (or `python tools/dict_tool.py tui`) opens a bilingual RU/EN terminal menu covering all 7 workflows (`probe`, `build`, `align`, `fingerprint`, `check`, `init`, `package`). For `build`, the TUI also prompts for optional `prompt`, `min_speech_sec`, and (for built-in Whisper) `device` / `batch_size`. Locale is auto-detected from `RETROCC_LANG`, `LC_ALL`, `LANG`, or Windows UI language.

### Subcommands Overview

| Subcommand | Arguments / Key Flags | Description |
| --- | --- | --- |
| `probe` | `<target>` | Inspect `.exe` or game folder: architecture (`x86`/`x64`), static & delay-load imports, local `.dll`s (root plus common subdirs `bin`/`system`/`win32`/`x64`/`x86`/`engine`), proxy candidates (`Hint:` outputs `PROXY <stem>` directly), render/audio APIs, 40+ archive hints, and movies. |
| `init` | `<out_dir>` | Create starter `speakers.tsv`, `subtitles.tsv`, `ui.tsv`, and `docs.tsv` (skips existing files). |
| `build` | `<audio_src> <out_dir>` | Scan audio folder or ZIP-based archive (`.zip`, `.crf`, `.pk3`, `.pk4`, `.iwd`, `.gro`, `.hpk`, `.kpf`, or `PK\x03\x04`), compute PCM `crc32_u8` + 64-bit `fingerprint`, run ASR, merge safely into `subtitles.tsv` (backing up to `subtitles.tsv.bak`), update `speakers.tsv`, and validate. |
| | `--model <name>` | Built-in Whisper model or HTTP API `model` field (`tiny`/`base`/`small`/`medium`/`large-v3`; default: `base`). |
| | `--lang <code>` | Spoken audio language code (default: `en`). |
| | `--speaker <id>` | Override inferred `speaker_id` (default: first subfolder name, or `NPC`). |
| | `--asr <spec>` | ASR backend selector: empty (built-in Whisper), `none`/`off`/`no`, `http(s)://...`, batch CLI with `{dir}`, or single-file CLI with `{wav}`. |
| | `--device <dev>` | Whisper compute device: `auto` (CUDA `float16` → `int8_float16` → CPU `int8`), `cuda`, or `cpu`. |
| | `--batch-size <n>` | Whisper batch size (`> 1` enables `BatchedInferencePipeline`; default: `1`). |
| | `--prompt <text>` | Optional `initial_prompt` (character names, lore terms) for Whisper or HTTP ASR. |
| | `--glossary <tsv>` | Optional 2-column `glossary.tsv` — appends terms automatically to `initial_prompt`. |
| | `--min-speech-sec <f>` | Clips shorter than this duration (seconds) are tagged as `CC` / `[SFX]` (default: `0.45`). |
| | `--retranscribe` | Re-run ASR even for rows that already have non-placeholder text in `subtitles.tsv`. |
| `align` | `<srt_or_dir> [...]` | Shift, normalize (CPS / `subtitles.tsv`), and VAD-snap `.srt` cutscene cues (see [Section 4](#4-cutscene-srt-alignment-dict_toolpy-align)). |
| `fingerprint` | `<src> [--out <tsv>]` | Compute 64-bit Goertzel audio fingerprints (see [Section 5](#5-64-bit-audio-fingerprints-dict_toolpy-fingerprint)). |
| `check` | `<dir_or_tsv> [...]` | Validate `subtitles.tsv` (and `speakers.tsv`); `--fix` strips BOM/CRLF/blank lines/spaces, `--fix-priorities` aligns dialogue group priorities, `--sync-cues` mirrors `cues/*.srt` → `text_ru`, `--audio-src` checks real WAV durations, `--strict-qa` fails on warnings (see [Section 6](#6-dictionary-validation-dict_toolpy-check)). |
| `cues` | `<audio_src> <lang_dir> [...]` | Auto-split long clips (`--min-dur 9.0`, `--max-chars 90`, `--max-cue-sec 8.0`) into canonical `cues/0x<crc32>.srt` using VAD or `--timestamps <whisperx.json>`. |
| `package` | `--game-dir <dir> --game-name <name> [...]` | Build a distributable release `.zip` (see [Section 7](#7-release-zip-packaging-dict_toolpy-package)). |
| `tui` | *(none)* | Launch interactive terminal menu. |

*(Hidden backward-compatible aliases for `build`: `--no-whisper`, `--asr-cmd`, `--asr-batch-cmd`, `--asr-url`.)*

### Examples

```powershell
# 1. Inspect a game folder (prints Target, Proxy, Render, Audio, Archives/Unpack engine hints, Movies)
python tools/dict_tool.py probe "C:\Games\MyGame"
# Note: probe matches 40+ archive extensions (and checks .pak for ZIP magic bytes) as heuristic hints.
# Because extensions collide (e.g. .pak) and middleware (.fsb/.bnk) is engine-agnostic, verify the game's
# actual engine and archive format before extracting audio.

# 2. Build a skeleton dictionary without running ASR
python tools/dict_tool.py build "D:\ExtractedAudio" "C:\Games\MyGame\retrocc\lang\en" --asr none

# 3. Validate and auto-fix BOM/CRLF/blank lines/spaces in a language directory
python tools/dict_tool.py check "C:\Games\MyGame\retrocc\lang\en" --fix
```

---

## 3. ASR Backends (`dict_tool.py build`) & Post-Processing

`dict_tool.py build` resamples every decoded clip (`.wav`, `.ogg`, `.mp3`, `.flac`, `.wma`, `.aiff`, `.voc`) to **16 kHz mono signed 16-bit PCM** (PyAV → NumPy → stdlib linear fallback) and feeds it to any of four backends via `--asr`:

| Mode | `--asr` Value | How It Works |
| --- | --- | --- |
| **Built-in `faster-whisper`** | *(omitted)* | Uses local `faster-whisper` (`vad_filter=True`, `beam_size=5`, or `BatchedInferencePipeline` when `--batch-size > 1`). Auto-adds pip `nvidia/cublas/bin` and `nvidia/cudnn/bin` on Windows (install `nvidia-cublas-cu12` and `nvidia-cudnn-cu12` for NVIDIA GPU acceleration; otherwise falls back to CPU `int8`). |
| **Skip ASR** | `--asr none` (`off` / `no`) | Generates `[TODO:<stem>]` placeholders (and `[SFX]` for clips `< --min-speech-sec`) with valid `crc32_u8`, `duration_sec`, and `fingerprint`. |
| **External single-file CLI** | `--asr "tool --in {wav}"` | Writes a temporary 16 kHz mono WAV, substitutes `{wav}` (or appends the path if `{wav}` is omitted), and reads transcript text from `stdout`. |
| **External batch CLI** | `--asr "tool --dir {dir} --out {out}"` | Writes all clips (`000000.wav`, …) + `manifest.tsv` (`<fname>\t<sfx_define>`) into a temp `{dir}`. Reads tab-separated `<id>\t<text>` lines from `{out}` (or `stdout` if `{out}` was not created). |
| **HTTP ASR API** | `--asr "http://127.0.0.1:8000/v1/audio/transcriptions"` | Sends OpenAI-compatible `POST multipart/form-data` (`file=audio.wav`, `language`, `model` [defaults to `base` — pass `--model whisper-1` or your server's model ID explicitly if required], optional `prompt`, 60 s timeout). Parses JSON `{"text": "..."}` or raw plain text. |

### Examples

```powershell
# Built-in Whisper with CUDA/CPU auto-detect, batched inference, and lore prompt
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --model large-v3 --lang en --batch-size 8 --prompt "Character1, Faction, Location"

# External single-file CLI (e.g. whisper.cpp / custom Python wrapper)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --asr "whisper-cli.exe -m ggml-medium.bin -nt -f {wav}"

# External batch CLI (loads model once for all clips)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --asr "python my_asr_batch.py --dir {dir} --out {out}"

# Local OpenAI-compatible HTTP ASR server (e.g. faster-whisper-server, Speaches, vLLM)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --asr "http://127.0.0.1:8000/v1/audio/transcriptions" --model whisper-1 --lang en
```

### Post-Processing Checklist (After ASR)
- **Hallucinations:** `dict_tool.py` automatically drops common empty/YouTube artifacts (both EN and RU exact strings and substrings such as `thank you for watching`, `please subscribe`, `subtitles by`, `amara.org`, `see you in the next`, `субтитры сделал`, `спасибо за просмотр`, `подписывайтесь на канал`, `продолжение следует`, `редактор субтитров`, plus 1-character outputs), but short grunts, music stingers, or static can still produce false words — review rows with short `duration_sec` (`< 1.0 s`).
- **Non-verbal audio & loops:** remove or convert player footsteps, coughs, weapon swings, and `*lp` ambient loops into concise `[CC]` cues (`speaker = CC`, `priority = 1`).
- **Speaker IDs & priorities:** verify `speakers.tsv` labels/colors and adjust story/NPC/enemy priorities (`8–10` / `5–7` / `2`) before final validation.

---

## 4. Cutscene `.srt` Alignment (`dict_tool.py align`)

**Purpose:** Shifts, normalizes reading duration (by `subtitles.tsv` lookup or CPS), removes cue overlaps, and optionally snaps cue starts to speech onsets detected via energy VAD.

**Dependencies:** Python stdlib only for `.srt` / `.wav`; requires `ffmpeg` on `PATH` when `--media` points to non-WAV containers (`.bik`, `.mp4`, `.avi`, `.ogg`, `.wmv`).

| Flag | Default | Description |
| --- | --- | --- |
| `target` | *(required)* | `.srt` file or directory containing `.srt` files. |
| `--offset-ms` | `0` | Constant time shift in ms (e.g. `500` or `-300`). |
| `--min-ms` / `--max-ms` | `1200` / `12000` | Minimum and maximum cue duration in ms. |
| `--cps` | `16.0` | Target reading speed in characters/sec (`0` disables CPS stretching). |
| `--gap-ms` | `60` | Minimum gap preserved between consecutive cues in ms. |
| `--tsv <path>` | `None` | Optional `subtitles.tsv` to look up exact audio durations by normalized text. |
| `--media <path>` | `None` | Optional video/audio file or folder for 20 ms-frame energy VAD speech-onset snapping. |
| `--snap-window-ms` | `2500` | Maximum distance (ms) a cue start may snap to a detected speech segment. |
| `--dry-run` | `false` | Print alignment report without modifying files. |

### Examples

```powershell
# Preview VAD snapping and CPS normalization against cutscene videos
python tools/dict_tool.py align "<game_dir>\retrocc\lang\en\movies" --media "<game_dir>\movies" --cps 16 --dry-run

# Shift a single .srt file by +350 ms and apply changes
python tools/dict_tool.py align "<game_dir>\retrocc\lang\en\movies\intro.srt" --offset-ms 350
```

---

## 5. 64-Bit Audio Fingerprints (`dict_tool.py fingerprint`)

**Purpose:** Computes RetroCC's 64-bit perceptual Goertzel audio fingerprint (matching `src/core/subs/fingerprint.cpp` bit-for-bit on raw PCM) so lines still match when game re-releases resample or re-encode audio. Note that `dict_tool.py build` already fills column 9 (`fingerprint`) automatically; use `dict_tool.py fingerprint` when adding a sidecar `fingerprints.tsv` to legacy 8-column dictionaries.

**Dependencies:** Native `.wav` uses stdlib `wave`; `.ogg`, `.mp3`, `.flac` require `av` (PyAV).

### Examples

```powershell
# Generate a sidecar fingerprints.tsv from a folder or .crf archive
python tools/dict_tool.py fingerprint "C:\Games\MyGame\snd.crf" --out "<game_dir>\retrocc\lang\en\fingerprints.tsv"

# Inspect a single WAV file
python tools/dict_tool.py fingerprint "D:\Sounds\intro.wav"
```

---

## 6. Dictionary Validation (`dict_tool.py check`)

**Purpose:** Strict pre-release validator for `subtitles.tsv` (accepts either a language directory `<dir>` or a direct path to `subtitles.tsv`):
- **Errors (exit `1`):** UTF-8 encoding, 8–12 tab columns (`fingerprint`, `cues_file`, `layer`, `cooldown_group` optional), valid/unique 8-hex `crc32_u8` (or `-`/`0` when `sfx_id`/`sfx_define` is set), unique `sfx_define`, non-empty `speaker` (and membership in `speakers.tsv`), `duration_sec > 0`, integer `priority`, non-empty column 8 (`text_ru`), and valid 16-hex `fingerprint`.
- **QA warnings (exit `1` with `--strict-qa`):** `[TODO...]`, `[SFX]` not on `CC`, non-canonical/orphan `cues/*.srt` (must be `0x<8 hex>.srt` and referenced by `subtitles.tsv`), malformed/non-monotonic/overlapping `.srt` timecodes, `max_end` mismatch vs `duration_sec` or real WAV (`--audio-src`), `.srt` blocks `> 135` chars or `> 9.0 s`, unsplit clips (`>= --long-sec`, default `9.5 s`, or `>= 135` chars) without `cues/*.srt`, substring splices (`norm_en >= 20` chars) and multi-speaker heuristic (`>= 5.5 s`), translation length ratio (`< 0.45` or `> 2.2` for `len(en) > 50`), leading vocative speaker conflicts, inline `— Speaker:` switches, high reading speed (`> --max-cps`, default `22.0`), `--glossary <tsv>` mismatches, mixed informal/formal pronouns (`ты`/`вы`), and `priority 3..5` focus-block risk.
- **Auto-fix flags:** `--fix` (strip BOM, normalize LF, drop blank lines, trim trailing spaces), `--fix-priorities` (bump `3..5 → 7` in dialogue groups with `>= 7`), `--sync-cues` (update `text_ru` from `cues/0x<crc32>.srt`).

**Dependencies:** Python stdlib only.

### Examples

```powershell
python tools/dict_tool.py check "<game_dir>\retrocc\lang\en" --fix --fix-priorities --sync-cues
python tools/dict_tool.py check "<game_dir>\retrocc\lang\en\subtitles.tsv" --speakers "<game_dir>\retrocc\lang\en\speakers.tsv" --audio-src "<audio_dir_or_pak>" --glossary "scripts\<game>\glossary.tsv" --strict-qa
```

---

## 7. Release `.zip` Packaging (`dict_tool.py package`)

**Purpose:** Builds a distributable `.zip` containing the proxy DLL, all files under `<game_dir>/retrocc/` (excluding `*.log`), and a plain-text English `retrocc/README.txt` stub (generated automatically with the game name, DLL name, engine version, and optional pack version if `<game_dir>/retrocc/README.txt` does not already exist).

**Output filename:**
- `<out_dir>/<game>-v<pack>_RetroCC-v<engine>.zip` if `--pack-version` or `<game_dir>/retrocc/PACK_VERSION` is present;
- `<out_dir>/RetroCC-v<engine>-<game>.zip` otherwise.

| Flag | Default | Description |
| --- | --- | --- |
| `--game-dir` | *(required)* | Game directory containing `retrocc/`. |
| `--game-name` | *(required)* | Profile/package identifier (e.g. `my_game`). |
| `--dll` | auto-detect | Explicit path to built proxy DLL (e.g. `build_x86\winmm.dll`). Auto-detect checks `build_x64/` (`build_x64/Release/`) and `build_x86/` (`build_x86/Release/`); if both architectures or multiple DLLs are found, it aborts with an error asking for `--dll`. |
| `--pack-version` | `retrocc/PACK_VERSION` | Override subtitle pack version string. |
| `--out-dir` | `<repo>/dist` | Output folder for the `.zip` archive. |
| `--repo` | repo root | Path to RetroCC repository root. |

### Example

```powershell
python tools/dict_tool.py package --game-dir "C:\Games\MyGame" --game-name my_game --dll build_x86\version.dll --pack-version 1.0.0
```

---

## 8. `tools/check_isolation.py` — Layer Isolation Audit

**Purpose:** Standalone developer/CI guard that scans `src/core/` (`.hpp`, `.h`, `.cpp`) for dynamically discovered `games/*/` profile names (excluding `_*`) plus legacy tokens (`caleb`, `garrett`, `hl2`, `half-life`), and scans `games/<game>/` (`.hpp`, `.h`, `.cpp`, `.txt`) for cross-game references.

**Dependencies:** Python stdlib only. Python tool behavior is covered by `tests/test_tools.py` (`python -B -m unittest discover -s tests -v`).

```powershell
python -B tools/check_isolation.py
```

---

## 9. Internal Modules (`tools/lib/`)

Modular helpers imported by `tools/dict_tool.py`:
- **`tools/lib/pe_probe.py`** — Windows PE32/PE32+ import scanner + 40+ archive format hints (`probe`).
- **`tools/lib/audio_fp.py`** — 64-bit Goertzel audio fingerprinting & decoding (`fingerprint`, `build`).
- **`tools/lib/tsv_validate.py`** — strict `subtitles.tsv` + `speakers.tsv` validator (`check`, `build`).
- **`tools/lib/srt_align.py`** — `.srt` shifting, CPS/TSV normalization, and energy VAD snapping (`align`).
- **`tools/lib/packager.py`** — release `.zip` archive builder (`package`).
- **`tools/lib/tui.py`** — bilingual (RU/EN) interactive console menu and progress bar (`tui`).

---

## 10. Game-Specific Offline Scripts (`scripts/<game>/`)

Game-specific offline extraction and transcription scripts (for proprietary codecs or bespoke folder-to-speaker mappings) belong under `scripts/<game>/` rather than mixing into C++ profiles (`games/<game>/`) or generic `tools/`. Start with `tools/dict_tool.py` for all standard games; only add a script under `scripts/<game>/` when a game requires a custom codec or archive unpacker.
