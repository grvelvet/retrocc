# RetroCC Technical Reference

*Language / Язык: **English** | [Русский](../ru/REFERENCE.md)*

← [README](../../README.md) · [Games](GAMES.md) · [Quickstart](QUICKSTART.md) · [Porting](PORTING.md) · [Tools](TOOLS.md) · [Theming](THEMING.md) · **Reference**

Compact lookup for runtime file layout, dictionary schemas, TTL math, priority tiers, cooldowns, and supported glyph ranges. For step-by-step porting instructions, see [PORTING.md](PORTING.md).

## Contents
- [1. Runtime Directory Layout (`<game_dir>/retrocc/`)](#1-runtime-directory-layout-game_dirretrocc)
- [2. Dictionary Formats (`lang/<lang>/`)](#2-dictionary-formats-langlang)
- [3. Reading Time (TTL), Priorities, Cooldowns & `[CC]`](#3-reading-time-ttl-priorities-cooldowns--cc)
- [4. Glyph Ranges (`kGlyphRanges`) & Translating to Other Languages](#4-glyph-ranges-kglyphranges--translating-to-other-languages)
- [5. `[Profile]` Manifest Keys (`generic_profile.cpp`)](#5-profile-manifest-keys-generic_profilecpp)

---

## 1. Runtime Directory Layout (`<game_dir>/retrocc/`)

```text
<game_dir>/retrocc/
├── PACK_VERSION           # Optional subtitle pack version (shown in F8, retrocc.log, release zip)
├── profile.ini            # Optional game profile (layered before config.ini; preset.ini fallback)
├── config.ini             # User configuration (auto-created on first launch)
└── lang/<lang>/           # e.g. en, ru, pl (switchable in-game via F8)
    ├── subtitles.tsv      # Voice lines & [CC] (8–12 columns)
    ├── fingerprints.tsv   # Optional sidecar 64-bit audio fingerprints
    ├── speakers.tsv       # Speaker display names & hex colors
    ├── ui.tsv             # Localized HUD messages (optional)
    ├── docs.tsv           # Document/note overlay cards (optional)
    ├── cues/*.srt         # Optional multi-cue sidecar .srt for long audio lines
    └── movies/*.srt       # Cutscene subtitles (supports movies/<subdir>/<name>.srt)
```

Logs are written to `<game_dir>/retrocc.log`.

---

## 2. Dictionary Formats (`lang/<lang>/`)

> **Line-1 Header Rule:** `subtitles.tsv`, `fingerprints.tsv`, `ui.tsv`, and `docs.tsv` **always skip line 1** as a header. `speakers.tsv` skips empty lines, `#` comments, and `speaker_id\t`. All TSV parsers read **single lines** — literal `\n` sequences are not unescaped; long lines wrap automatically to the banner width. Use UTF-8 and real `Tab` characters.

- **`subtitles.tsv` (8–12 tab columns):**
  `crc32_u8 \t sfx_id \t sfx_define \t speaker \t duration_sec \t priority \t text_en \t text_ru [\t fingerprint [\t cues_file [\t layer [\t cooldown_group]]]]`
  - `crc32_u8`: 8 lowercase hex digits (IEEE CRC-32 of decoded PCM), or `-`/`0` when matched via `sfx_id`/`sfx_define`.
  - `text_en`: source/fallback text; `text_ru`: **target localized text** for whatever language folder is active (despite the legacy column header).
  - `fingerprint`: optional 16 hex digits (64-bit Goertzel perceptual fingerprint, Hamming `<= 8` bits).
  - `cues_file`: optional sidecar `.srt` path (relative to `lang/<lang>/` or `lang/<lang>/cues/`). When omitted, `Dictionary::load()` checks `cues/0x<crc32>.srt` / `cues/<crc32>.srt` first, then `cues/<sfx_define_stem>.srt`, logging loaded counts plus `WARN` for orphan or non-canonical filenames. Played sequentially in gameplay mode (empty cue speakers inherit the TSV row's speaker; invalid/empty `.srt` falls back to `text_ru`/`text_en`).
  - `layer`: optional `SubtitleLayer` (`dialogue | radio | bark_tactical | bark_taunt | effort | ambient | sfx`, or `-` to infer from `speaker`/`priority`). `enable_enemies` and the `2500 ms` per-speaker cooldown bind to `{bark_tactical, bark_taunt, effort}`.
  - `cooldown_group`: optional semantic throttle key (or `-`) for grouping variations via `group_seen_`.
- **`fingerprints.tsv` (optional, 2 tab columns):** `key_crc_or_define \t hex64_fp`
- **`speakers.tsv` (optional, 3 tab columns):** `speaker_id \t display_label \t #RRGGBB`
- **`ui.tsv` (optional, 2 tab columns):** `key \t localized_text`
- **`docs.tsv` (optional, 4 tab columns):** `doc_id \t kind \t title \t text` (`kind` is a free-form category label such as `note`, `book`, or `letter`).
- **Cutscene `.srt` (`movies/<stem>.srt` or `movies/<parent>/<stem>.srt`):** `Speaker:` prefixes map `CC:` → `CC`, `Voice:`/`Голос:` → `NPC`, `Announcer:`/`Диктор:` → `Announcer`, and any ID/label in `speakers.tsv`; lines without a recognized prefix have an empty speaker (`""`, no tag).

---

## 3. Reading Time (TTL), Priorities, Cooldowns & `[CC]`

- **TTL formula (`src/core/subs/dictionary.cpp`):**
  $$\text{TTL} = \text{clamp}(\max(\text{duration\_sec} \times 1000 + \text{tail\_ms},\; \text{utf8\_chars} \times 50),\; 1500,\; 30000)\text{ ms}$$
  Defaults: `tail_ms = 1200` (`[Subtitles]`), fade-in = `130 ms`, fade-out = `320 ms`, HUD pickup toasts = `2600 ms` (up to `3` lines, `350 ms` frame-repeat guard).
- **Queue, auto-paging & eviction (`SubtitleManager`):** up to `max_lines` dialogue lines (default `5`, range `1` .. `10` in `[Appearance]`, shared across `entries_` and `cue_tracks_`; visible bark lines capped at `2`); optional `max_wrapped_lines` (`0` = unlimited, `1` .. `20`) caps total visual wrapped rows with balanced line breaks, truncating the newest replica with `…` if it alone exceeds the cap. Long multi-sentence non-`CC` lines without a `.srt` (`duration_ms > 8000` or exceeding the wrap budget) auto-page sequentially inside `cue_tracks_`. Backends that emit `AudioEvent`/`MediaEvent` `Pause`, `Resume`, or `Position` (`playback_ms >= 0`) drive `PlaybackClock` directly. Separate top `[CC]` cues use their own 4-line bucket so they do not evict dialogue. When full, replaces the lowest-priority line if `victim->priority <= incoming.priority`. When distinct `source_id` handles are present, new lines from the same speaker do not prematurely fade each other.
- **Distance culling & fade (`[Audio]`):** `max_distance` and `distance_fade` apply only to non-relative audio below dialogue/radio focus (`!is_dialogue_focus_layer && priority < 7`). When `distance_fade = 1`, alpha linearly fades from `1.0` at `0.5 * max_distance` down to `0.35` at `max_distance`.
- **Dialogue focus:** while any non-fading `dialogue`/`radio`/`priority >= 7` entry or sidecar cue track is within its real speech duration (`speech_end`, excluding `tail_ms`), incoming lower non-`CC`/`sfx` lines (including `priority == 6` tactical barks) are skipped; adding a new focus line softly fades existing lower `entries_` and `cue_tracks_` (`320 ms`). Under `log_unmatched_crc = 1`, `retrocc.log` records `cue: start|stop|auto-page` and `sub: dropped (focus) ... rem=<ms>`.
- **Cooldowns:**

  | Tier | Cooldown |
  | --- | --- |
  | `priority >= 8` | `2000 ms` per CRC/ID |
  | `priority == 5..7` | `6000 ms` per identical line |
  | `priority == 4` (ambient/looping NPC) | `30000 ms` per identical line |
  | `priority == 3` / `Announcer` | `10000 ms` per identical line |
  | `priority <= 2` / `CC` | `3500 ms` per identical text (+ `2500 ms` per-speaker limit at `priority == 2`) |

- **`[CC]` cues:** use `speaker = CC`, `priority = 1`, empty `text_en`, and a short bracketed cue `[Door creaks]` in column 8 (`text_ru`). Directional arrows (`enable_directional`, `◄` `U+25C4` / `►` `U+25BA`) are supported in `kGlyphRanges` but remain hidden from `F8` while 3D panning varies across older engines.

---

## 4. Glyph Ranges (`kGlyphRanges`) & Translating to Other Languages

Defined in `src/core/ui/overlay_ui.cpp`:
- Basic Latin & Latin-1 Supplement (`0x0020–0x00FF`)
- Latin Extended-A (`0x0100–0x017F` — Polish, Czech, Hungarian, Baltic, etc.)
- Cyrillic & Cyrillic Supplement (`0x0400–0x052F`)
- Typographic punctuation (`0x2010–0x203A`), `№` (`0x2116`), and directional arrows `►` (`0x25BA`) / `◄` (`0x25C4`)

*(East Asian CJK/Hangul and RTL scripts require extending `kGlyphRanges` and supplying an appropriate `.ttf` font via `custom_font`.)*

**Translating to a third language (e.g. `pl`, `de`, `es`):** create `<game_dir>/retrocc/lang/<code>/`, write the target translation in column 8 (`text_ru`), and select `<code>` in `F8` (or `lang = <code>` in `config.ini`).

---

## 5. `[Profile]` Manifest Keys (`generic_profile.cpp`)

All 8 keys read by Zero-C++ profiles from `<game_dir>/retrocc/profile.ini` (legacy `preset.ini` fallback):

| Key | Default | Description |
| --- | --- | --- |
| `name` | CMake target name | Profile identifier logged at startup. |
| `target_exe` | *(empty = `*`)* | Exact `.exe` filename (e.g. `game.exe`) to skip launchers, or `*` for any process. |
| `hooks` | *(empty = all)* | Comma/space-separated subset of compiled CMake `HOOKS` (`openal`, `dsound`, `miles`, `crysound`, `xaudio2`, `waveout`, `media`). |
| `movie_ext` | `.ogv` | Cutscene file extension watched by `MovieSubsSensor`. |
| `movie_dir` | `movie` | Case-insensitive folder token matched in cutscene paths (empty = any folder). |
| `movie_ignore` | *(empty)* | Comma/space-separated lowercase filename stem prefixes to ignore (e.g. `menu_bg_`). |
| `movie_before_open` | `1` | `1` = emit `MediaEvent::Open` before `CreateFile` returns, `0` = after. |
| `movie_track_close` | `0` | `1` = hook `CloseHandle` to emit `MediaEvent::Close` on close. |

Visual/subtitle keys for `profile.ini` and `config.ini` are listed in [THEMING.md](THEMING.md).
