# RetroCC Modding & Build Tools Reference

*Language / Язык: **English** | [Русский](../ru/TOOLS.md)*

← [README](../../README.md) · [Games](GAMES.md) · [Quickstart](QUICKSTART.md) · [Porting](PORTING.md) · **Tools** · [Theming](THEMING.md)

## Contents
- [1. Modder Pipeline Overview](#1-modder-pipeline-overview)
- [2. `tools/dict_tool.py` — All-in-One CLI & TUI](#2-toolsdict_toolpy--all-in-one-cli--tui)
- [3. ASR Backends in `dict_tool.py` & Post-Processing](#3-asr-backends-in-dict_toolpy--post-processing)
- [4. `tools/align_srt.py` — Cutscene `.srt` Timing & VAD Snap](#4-toolsalign_srtpy--cutscene-srt-timing--vad-snap)
- [5. `tools/fingerprint_audio.py` — 64-Bit Audio Fingerprints](#5-toolsfingerprint_audiopy--64-bit-audio-fingerprints)
- [6. `tools/validate_tsv.py` — Dictionary Validator](#6-toolsvalidate_tsvpy--dictionary-validator)
- [7. `tools/package_release.py` — Release `.zip` Packager](#7-toolspackage_releasepy--release-zip-packager)
- [8. `tools/check_isolation.py` — Layer Isolation Audit](#8-toolscheck_isolationpy--layer-isolation-audit)
- [9. Helper Modules (`tools/lib/`)](#9-helper-modules-toolslib)
- [10. Game-Specific Offline Scripts (`scripts/<game>/`)](#10-game-specific-offline-scripts-scriptsgame)

---

## 1. Modder Pipeline Overview

All scripts require **Python 3.10+**. Optional packages for non-WAV decoding and built-in Whisper live in [tools/requirements.txt](../../tools/requirements.txt).

```text
1. Recon .exe / archives        ->  dict_tool.py probe <game.exe>
2. Create starter TSVs          ->  dict_tool.py init <lang_dir>
3. Index audio + run ASR        ->  dict_tool.py build <audio_src> <lang_dir> [--asr ...]
   (only for 8-col TSVs w/o FP) ->  fingerprint_audio.py <audio_src> --out <lang_dir>/fingerprints.tsv
4. Align cutscene .srt files    ->  align_srt.py <lang_dir>/movies --media <game_movies>
5. Clean & validate TSVs        ->  dict_tool.py check <lang_dir> --fix
                                    validate_tsv.py <lang_dir>/subtitles.tsv --speakers <lang_dir>/speakers.tsv
6. Verify engine isolation      ->  python -B tools/check_isolation.py
7. Package release .zip         ->  package_release.py --game-dir <game_dir> --game-name <game> --dll <dll>
```

---

## 2. `tools/dict_tool.py` — All-in-One CLI & TUI

**Purpose:** Central utility for game binary recon, starter template creation, audio/archive indexing + ASR transcription + safe merge into `subtitles.tsv`, and dictionary cleanup/validation.

**Interactive TUI:** Running `python tools/dict_tool.py` with no arguments (or `python tools/dict_tool.py tui`) launches an interactive RU/EN terminal menu (auto-detected from `RETROCC_LANG`, `LC_ALL`, `LANG`, or Windows UI language).

**Inputs & Outputs:**
- `probe <target>`: reads `.exe` / game folder PE headers and scans archives/movies → prints console report.
- `init <out_dir>`: creates starter `speakers.tsv`, `subtitles.tsv`, `ui.tsv`, `docs.tsv` (skips existing files).
- `build <audio_src> <out_dir>`: reads audio folder or ZIP-based archive (`.zip`, `.crf`, `.pk3`, `.pk4`, `.iwd`, `.gro`, `.hpk`, `.kpf`, or any `PK\x03\x04` file) containing `.wav`, `.ogg`, `.mp3`, `.flac`, `.wma`, `.aiff`, `.voc` → creates/merges `<out_dir>/subtitles.tsv` (backing up previous file to `subtitles.tsv.bak`), updates `<out_dir>/speakers.tsv`, and runs `validate_tsv`.
- `check <dir> [--fix]`: reads `<dir>/subtitles.tsv` (and `<dir>/speakers.tsv`, `ui.tsv`, `docs.tsv` when `--fix` is set) → validates and optionally strips UTF-8 BOM, normalizes line endings to LF, removes blank lines, and trims trailing spaces.

### Subcommands & Key Flags

| Subcommand | Arguments / Flags | Description |
| --- | --- | --- |
| `probe` | `<target>` | Inspect `.exe` or game folder: architecture (`x86`/`x64`), static & delay-load imports, sibling `.dll`s, proxy candidates (note: use `version`/`winmm`/`dinput8` without `_dll` in `CMakeLists.txt` `PROXY`), render/audio APIs, 40+ archive hints, and movies. |
| `init` | `<out_dir>` | Create starter `speakers.tsv`, `subtitles.tsv`, `ui.tsv`, and `docs.tsv`. |
| `build` | `<audio_src> <out_dir>` | Scan audio files, compute decoded PCM `crc32_u8` + 64-bit `fingerprint`, run ASR, and merge with existing `subtitles.tsv` without overwriting manual translations. |
| | `--model <name>` | Built-in Whisper model or HTTP API `model` field (`tiny`/`base`/`small`/`medium`/`large-v3`; default: `base`). |
| | `--lang <code>` | Spoken audio language code (default: `en`). |
| | `--speaker <id>` | Override inferred `speaker_id` (default: first subfolder name, or `NPC`). |
| | `--asr <spec>` | ASR backend selector: empty (built-in Whisper), `none`/`off`/`no`, `http(s)://...`, batch CLI with `{dir}`, or single-file CLI with `{wav}`. |
| | `--device <dev>` | Whisper compute device: `auto` (default: CUDA `float16` → `int8_float16` → CPU `int8`), `cuda`, or `cpu`. |
| | `--batch-size <n>` | Whisper batch size (`> 1` enables `BatchedInferencePipeline`; default: `1`). |
| | `--prompt <text>` | Optional `initial_prompt` (character names, lore terms) for Whisper or HTTP ASR. |
| | `--min-speech-sec <f>` | Clips shorter than this duration (seconds) are tagged as `CC` / `[SFX]` (default: `0.45`). |
| | `--retranscribe` | Re-run ASR even for rows that already have non-placeholder text in `subtitles.tsv`. |
| `check` | `<dir> [--fix]` | Validate `<dir>/subtitles.tsv` (and `speakers.tsv` if present). `--fix` strips BOM, normalizes LF, removes blank lines, and trims trailing spaces across TSV files in `<dir>`. |
| `tui` | *(none)* | Launch interactive terminal menu. |

*(Hidden backward-compatible aliases for `build`: `--no-whisper`, `--asr-cmd`, `--asr-batch-cmd`, `--asr-url`.)*

### Examples

```powershell
# 1. Inspect a game folder and build a skeleton dictionary without running ASR
python tools/dict_tool.py probe "C:\Games\MyGame"
python tools/dict_tool.py build "D:\ExtractedAudio" "C:\Games\MyGame\retrocc\lang\en" --asr none

# 2. Validate and auto-fix BOM/CRLF/trailing spaces in a language directory
python tools/dict_tool.py check "C:\Games\MyGame\retrocc\lang\en" --fix
```

---

## 3. ASR Backends in `dict_tool.py` & Post-Processing

`dict_tool.py build` resamples every decoded clip to **16 kHz mono signed 16-bit PCM** (using PyAV → NumPy → stdlib linear fallback) and feeds it to any of four backends via `--asr`:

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
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --model large-v3 --lang en --batch-size 8 --prompt "Garrett, Hammerites, Keepers"

# External single-file CLI (e.g. whisper.cpp / custom Python wrapper)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --asr "whisper-cli.exe -m ggml-medium.bin -nt -f {wav}"

# External batch CLI (loads model once for all clips)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --asr "python my_asr_batch.py --dir {dir} --out {out}"

# Local OpenAI-compatible HTTP ASR server (e.g. faster-whisper-server, Speaches, vLLM)
python tools/dict_tool.py build D:\Sounds "<game_dir>\retrocc\lang\en" --asr "http://127.0.0.1:8000/v1/audio/transcriptions" --model whisper-1 --lang en
```

### Post-Processing Checklist (After ASR)
- **Hallucinations:** `dict_tool.py` automatically drops common empty/YouTube artifacts (`you`, `thank you`, `thanks for watching`, `bye`, `subtitles by`, `amara.org`, 1-character outputs), but short grunts, music stingers, or static can still produce false words — review rows with short `duration_sec` (`< 1.0 s`).
- **Non-verbal audio & loops:** remove or convert player footsteps, coughs, weapon swings, and `*lp` ambient loops into concise `[CC]` cues (`speaker = CC`, `priority = 1`).
- **Speaker IDs & priorities:** verify `speakers.tsv` labels/colors and adjust story/NPC/enemy priorities (`8–10` / `5–7` / `2`) before final validation.

---

## 4. `tools/align_srt.py` — Cutscene `.srt` Timing & VAD Snap

**Purpose:** Shifts, normalizes reading duration (by `subtitles.tsv` lookup or CPS), removes cue overlaps, and optionally snaps cue starts to speech onsets detected via energy VAD.

**Dependencies:** Python stdlib only for `.srt` / `.wav`; requires `ffmpeg` on `PATH` when `--media` points to non-WAV containers (`.bik`, `.mp4`, `.avi`, `.ogg`, `.wmv`).

**Inputs & Outputs:** Reads one `.srt` file or recursively scans a directory of `.srt` files; rewrites them in place (unless `--dry-run` is passed).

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
python tools/align_srt.py "<game_dir>\retrocc\lang\en\movies" --media "<game_dir>\movies" --cps 16 --dry-run

# Shift a single .srt file by +350 ms and apply changes
python tools/align_srt.py "<game_dir>\retrocc\lang\en\movies\intro.srt" --offset-ms 350
```

---

## 5. `tools/fingerprint_audio.py` — 64-Bit Audio Fingerprints

**Purpose:** Computes RetroCC's 64-bit perceptual Goertzel audio fingerprint (matching `src/core/subs/fingerprint.cpp` bit-for-bit on raw PCM) so lines still match when game re-releases resample or re-encode audio. Note that `dict_tool.py build` already fills column 9 (`fingerprint`) automatically; use `fingerprint_audio.py` when adding a sidecar `fingerprints.tsv` to legacy 8-column dictionaries (such as `scripts/thief_gold/index_snd_crf.py` output).

**Dependencies:** Native `.wav` uses stdlib `wave`; `.ogg`, `.mp3`, `.flac` require `av` (PyAV).

**Inputs & Outputs:** Accepts a single audio file, a directory, or a `.crf`/`.zip` archive. Prints `<stem>\t<hex64>` to stdout, or writes a 2-column `fingerprints.tsv` (`sfx_define\tfingerprint`) when `--out` is set.

### Examples

```powershell
# Generate a sidecar fingerprints.tsv from a folder or .crf archive
python tools/fingerprint_audio.py "C:\Games\Thief Gold\RES\snd.crf" --out "<game_dir>\retrocc\lang\en\fingerprints.tsv"

# Inspect a single WAV file
python tools/fingerprint_audio.py "D:\Sounds\intro.wav"
```

---

## 6. `tools/validate_tsv.py` — Dictionary Validator

**Purpose:** Strict pre-release validator for `subtitles.tsv`. Checks UTF-8 encoding, 8 or 9 tab columns, valid/unique 8-hex `crc32_u8` (or `-`/`0` when `sfx_id`/`sfx_define` is set), unique `sfx_define`, non-empty `speaker` (and membership in `speakers.tsv` when `--speakers` is given), `duration_sec > 0`, integer `priority`, non-empty column 8 (`text_ru`), and valid 16-hex `fingerprint` when column 9 is present.

**Dependencies:** Python stdlib only.

### Example

```powershell
python tools/validate_tsv.py "<game_dir>\retrocc\lang\en\subtitles.tsv" --speakers "<game_dir>\retrocc\lang\en\speakers.tsv"
```

---

## 7. `tools/package_release.py` — Release `.zip` Packager

**Purpose:** Builds a distributable `.zip` containing the proxy DLL, all files under `<game_dir>/retrocc/` (excluding `*.log`), plus `README.md`, `CHANGELOG.md`, and `VERSION` under `retrocc/`.

**Dependencies:** Python stdlib only.

**Output filename:**
- `<out_dir>/<game>-v<pack>_RetroCC-v<engine>.zip` if `--pack-version` or `<game_dir>/retrocc/PACK_VERSION` is present;
- `<out_dir>/RetroCC-v<engine>-<game>.zip` otherwise.

| Flag | Default | Description |
| --- | --- | --- |
| `--game-dir` | *(required)* | Game directory containing `retrocc/`. |
| `--game-name` | *(required)* | Profile/package identifier (e.g. `my_game`). |
| `--dll` | auto-detect | Explicit path to built proxy DLL (e.g. `build_x86\winmm.dll`). Auto-detect searches `build_x64_<game>`, `build_x86_<game>`, `build_x64`, `build_x86` for `version.dll`, `winmm.dll`, `dinput8.dll`. |
| `--pack-version` | `retrocc/PACK_VERSION` | Override subtitle pack version string. |
| `--out-dir` | `<repo>/dist` | Output folder for the `.zip` archive. |
| `--repo` | repo root | Path to RetroCC repository root. |

### Example

```powershell
python tools/package_release.py --game-dir "C:\Games\MyGame" --game-name my_game --dll build_x86\version.dll --pack-version 1.0.0
```

---

## 8. `tools/check_isolation.py` — Layer Isolation Audit

**Purpose:** CI/developer guard that scans `src/core/` (`.hpp`, `.h`, `.cpp`) for forbidden game-specific tokens (`blood_fs`, `thief_gold`, `manhunt`, `caleb`, `garrett`, `hl2`, `half-life`) and scans `games/<game>/` (`.hpp`, `.h`, `.cpp`, `.txt`) for cross-game references.

**Dependencies:** Python stdlib only.

### Example

```powershell
python -B tools/check_isolation.py
```

---

## 9. Helper Modules (`tools/lib/`)

Internal modules imported by `tools/dict_tool.py` (not intended as standalone CLIs):
- **`tools/lib/pe_probe.py`** — parses Windows PE32/PE32+ headers (static & delay-load import tables + sibling `.dll`s), identifies proxy DLLs (`version.dll`, `winmm.dll`, `dinput8.dll`), render/audio APIs, and matches 40+ game archive extensions (`.pak`, `.wad`, `.crf`, `.pk3`, `.bsa`, `.fsb`, `.bnk`, etc.) with unpacker hints.
- **`tools/lib/tui.py`** — bilingual (RU/EN) arrow-key interactive console menu and progress bar used by `dict_tool.py` when run with no arguments or `tui`.

---

## 10. Game-Specific Offline Scripts (`scripts/<game>/`)

Per repository architecture rules, game-specific offline extraction and transcription scripts are kept under `scripts/<game>/` instead of mixing them into C++ profiles (`games/<game>/`) or generic `tools/`.

Currently present:
- **`scripts/thief_gold/index_snd_crf.py`** (`--snd-crf <path> --out-dir <path>`, stdlib only) — decodes Dark Engine's IMA ADPCM WAVs inside `RES/snd.crf` (which standard `wave` cannot decode directly), maps Thief Gold's 40+ voice folders (`garrett`, `guard1`, `hammer1`, `haunts`, …) to predefined speaker labels, hex colors, and priorities, and writes `speakers.tsv` + `subtitles.tsv`.
- **`scripts/thief_gold/transcribe_thief.py`** (`--game-dir <path> --model large-v3 [--only-movies | --only-snd]`, requires `av`, `numpy`, `faster-whisper`) — transcribes `RES/snd.crf` speech lines and `MOVIES/*.AVI` cutscenes with a Thief-specific `initial_prompt`, maps creature/SFX folders to `[CC]` labels, and filters Whisper hallucinations.

**When to use `scripts/<game>/` vs `tools/`:**
- Start with **`tools/dict_tool.py`** for all new games (it handles standard WAV/OGG/MP3/FLAC/ZIP/CRF/PK3 and any ASR backend).
- Add a script under **`scripts/<game>/`** only when a game uses a proprietary archive/codec (such as IMA ADPCM in `snd.crf`), bespoke folder-to-speaker tables, or custom cutscene batch extraction that does not belong in generic `tools/`.
