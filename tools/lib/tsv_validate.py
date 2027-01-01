"""Validate RetroCC subtitles.tsv format, encoding, duplicates, speakers, and QA checks."""

from __future__ import annotations

import io
import re
import wave
import zipfile
from pathlib import Path

_INFORMAL_RU_RE = re.compile(
    r"\b(?:ты|тебя|тебе|тобой|твой|твоя|твоё|твое|твои|твоих|твоим|твоими|твоей|твою|твоего|твоему)\b",
    re.IGNORECASE,
)
_FORMAL_RU_RE = re.compile(
    r"\b(?:вы|вас|вам|вами|ваш|ваша|ваше|ваши|ваших|вашим|вашими|вашей|вашу|вашего|вашему)\b",
    re.IGNORECASE,
)
_GROUP_PREFIX_RE = re.compile(r"^(.*?)_\d+(?:_[a-zA-Z]+)?$")


def load_speakers(path: Path) -> set[str]:
    speakers: set[str] = {"CC"}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#") or line.startswith("speaker_id\t"):
            continue
        sp = line.split("\t")[0].strip()
        if sp:
            speakers.add(sp)
    return speakers


def load_glossary(path: Path) -> list[tuple[re.Pattern[str], str, str]]:
    """Load 2-column TSV glossary: source_en_term<TAB>expected_ru_substring_or_stem."""
    entries: list[tuple[re.Pattern[str], str, str]] = []
    for line in path.read_text(encoding="utf-8-sig").splitlines():
        s = line.strip()
        if not s or s.startswith("#") or s.lower().startswith("source\t") or s.lower().startswith("en\t"):
            continue
        parts = s.split("\t")
        if len(parts) < 2:
            continue
        src = parts[0].strip()
        tgt = parts[1].strip()
        if not src or not tgt:
            continue
        pat = re.compile(r"\b" + re.escape(src) + r"\b", re.IGNORECASE)
        entries.append((pat, src, tgt))
    return entries


_SRT_END_RE = re.compile(r"-->\s*(\d{2}):(\d{2}):(\d{2})[,.](\d{3})")
_SRT_RANGE_RE = re.compile(
    r"^(\d{2}):(\d{2}):(\d{2})[,.](\d{3})\s*-->\s*(\d{2}):(\d{2}):(\d{2})[,.](\d{3})$"
)
_CANON_CRC_SRT_RE = re.compile(r"^0x[0-9a-f]{8}\.srt$")
_INLINE_SPEAKER_RE = re.compile(r"\s+[—–-]\s+[A-Z][a-z]+:\s*")
_SRT_TIME_RE = re.compile(r"^\d{2}:\d{2}:\d{2}[,.]\d{3}\s*-->\s*\d{2}:\d{2}:\d{2}[,.]\d{3}")
_SRT_PREFIX_RE = re.compile(r"^([A-Za-zА-Яа-яЁё][A-Za-zА-Яа-яЁё0-9_ .-]{0,40}):\s*")
_NORM_WORDS_RE = re.compile(r"[^\w\s]+", re.UNICODE)
_Q_AND_REPLY_RE = re.compile(r"\?\s+\S")
_BRACKET_ANNOT_RE = re.compile(r"\[[^\]\n]+\]|\([^)\n]+\)")

VALID_LAYERS = frozenset({
    "dialogue",
    "radio",
    "bark_tactical",
    "bark_taunt",
    "effort",
    "ambient",
    "sfx",
})

WHISPER_HALLUCINATION_PHRASES = (
    "подкаст",
    "художественный вымысел",
    "скрытые субтитры предоставлены",
    "субтитры делал",
    "субтитры сделал",
    "субтитры создавал",
    "субтитры подготовил",
    "субтитры добавил",
    "редактор субтитров",
    "спасибо за просмотр",
    "подписывайтесь на канал",
    "продолжение следует",
    "перевод и озвучка",
    "вымышленные персонажи",
    "любые совпадения случайны",
    "thank you for watching",
    "thanks for watching",
    "please subscribe",
    "subscribe to my channel",
    "subtitles by",
    "amara.org",
    "see you in the next",
    "closed captions provided by",
    "captioned by",
    "transcribed by",
    "all rights reserved",
)


def _find_hallucination(text: str) -> str | None:
    low = text.lower()
    for phrase in WHISPER_HALLUCINATION_PHRASES:
        if phrase in low:
            return phrase
    return None


def _resolve_header_cols(header_line: str) -> dict[str, int | None]:
    cols = [c.strip().lower() for c in header_line.split("\t")]
    res: dict[str, int | None] = {
        "fingerprint": None,
        "cues_file": None,
        "layer": None,
        "cooldown_group": None,
    }
    for idx, name in enumerate(cols):
        if name == "fingerprint":
            res["fingerprint"] = idx
        elif name in ("cues_file", "cues"):
            res["cues_file"] = idx
        elif name == "layer":
            res["layer"] = idx
        elif name == "cooldown_group":
            res["cooldown_group"] = idx
    claimed = {v for v in res.values() if v is not None}
    if res["fingerprint"] is None and 8 not in claimed:
        res["fingerprint"] = 8
    if res["cues_file"] is None and 9 not in claimed:
        res["cues_file"] = 9
    return res


def _discover_glossary(tsv_path: Path) -> Path | None:
    """Auto-discover glossary.tsv walking up to the game profile root."""
    candidates = [tsv_path.parent, *list(tsv_path.parents)[:5]]
    for folder in candidates:
        cand = folder / "glossary.tsv"
        if cand.is_file():
            return cand
        if (folder / ".git").exists():
            break
    return None


def _check_bom_crlf(path: Path, label: str) -> list[str]:
    issues: list[str] = []
    try:
        raw = path.read_bytes()
    except OSError:
        return issues
    if raw.startswith(b"\xef\xbb\xbf"):
        issues.append(f"{label}: UTF-8 BOM detected (run --fix)")
    if b"\r" in raw:
        issues.append(f"{label}: CRLF/CR line endings detected (run --fix)")
    return issues


def _load_speaker_tokens(path: Path | None) -> set[str]:
    tokens: set[str] = {"CC", "Voice", "Голос", "Announcer", "Диктор"}
    if not path or not path.is_file():
        return tokens
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#") or line.startswith("speaker_id\t"):
            continue
        parts = line.split("\t")
        if parts[0].strip():
            tokens.add(parts[0].strip())
        if len(parts) >= 2 and parts[1].strip():
            tokens.add(parts[1].strip())
    return tokens


def _srt_joined_text(path: Path, speaker_tokens: set[str] | None = None) -> str:
    try:
        raw_lines = path.read_text(encoding="utf-8-sig", errors="replace").splitlines()
    except OSError:
        return ""
    out: list[str] = []
    for raw in raw_lines:
        ln = raw.strip()
        if not ln or ln.isdigit() or _SRT_TIME_RE.match(ln):
            continue
        if ":" in ln:
            prefix, rest = ln.split(":", 1)
            prefix_s = prefix.strip()
            if (speaker_tokens and prefix_s in speaker_tokens) or (
                not speaker_tokens and _SRT_PREFIX_RE.match(ln)
            ):
                ln = rest.strip()
        if ln:
            out.append(ln)
    return re.sub(r"\s+", " ", " ".join(out)).strip()


def sync_cues_to_tsv(tsv_path: Path, speakers_path: Path | None = None) -> int:
    """Update text_ru in subtitles.tsv from sidecar cues/*.srt so .srt is the single source of truth."""
    lines = tsv_path.read_text(encoding="utf-8-sig").splitlines()
    if len(lines) <= 1:
        return 0
    hdr = _resolve_header_cols(lines[0])
    cues_idx = hdr["cues_file"]
    speaker_tokens = _load_speaker_tokens(speakers_path) if speakers_path else None
    rows: list[list[str]] = []
    updated = 0
    for raw in lines[1:]:
        if not raw.strip():
            continue
        cols = raw.split("\t")
        rows.append(cols)
        if len(cols) < 8:
            continue
        crc_l = cols[0].strip().lower()
        sfx = cols[2].strip()
        cues_col = cols[cues_idx].strip() if (cues_idx is not None and len(cols) > cues_idx) else ""
        if cues_col == "-":
            cues_col = ""
        cues_file = _find_sidecar_cues(tsv_path, crc_l, sfx, cues_col)
        if cues_file is None:
            continue
        joined = _srt_joined_text(cues_file, speaker_tokens)
        if joined and cols[7].strip() != joined:
            cols[7] = joined
            updated += 1
    if updated:
        tsv_path.write_text("\n".join([lines[0]] + ["\t".join(r) for r in rows]) + "\n", encoding="utf-8")
    return updated


def _srt_inline_speaker_switches(path: Path) -> int:
    try:
        text = path.read_text(encoding="utf-8-sig", errors="replace")
    except OSError:
        return 0
    return sum(1 for ln in text.splitlines() if _INLINE_SPEAKER_RE.search(ln))


def fix_dialogue_priorities(tsv_path: Path) -> int:
    """Bump priority 3..5 -> 7 for non-CC rows inside dialogue groups containing priority >= 7."""
    lines = tsv_path.read_text(encoding="utf-8-sig").splitlines()
    if len(lines) <= 1:
        return 0
    rows: list[list[str]] = []
    group_has_story: dict[str, bool] = {}
    for raw in lines[1:]:
        if not raw.strip():
            continue
        cols = raw.split("\t")
        rows.append(cols)
        if len(cols) >= 6 and cols[3].strip().upper() != "CC":
            grp = _dialogue_group(cols[2])
            if grp:
                try:
                    if int(cols[5]) >= 7:
                        group_has_story[grp] = True
                except ValueError:
                    pass
    bumped = 0
    for cols in rows:
        if len(cols) >= 6 and cols[3].strip().upper() != "CC":
            grp = _dialogue_group(cols[2])
            if grp and group_has_story.get(grp):
                try:
                    if 3 <= int(cols[5]) <= 5:
                        cols[5] = "7"
                        bumped += 1
                except ValueError:
                    pass
    if bumped:
        tsv_path.write_text("\n".join([lines[0]] + ["\t".join(r) for r in rows]) + "\n", encoding="utf-8")
    return bumped


def _load_speaker_map(path: Path | None) -> dict[str, set[str]]:
    """Map speaker_id -> lowercase {speaker_id, display_label}."""
    out: dict[str, set[str]] = {}
    if not path or not path.is_file():
        return out
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#") or line.startswith("speaker_id\t"):
            continue
        parts = line.split("\t")
        sid = parts[0].strip()
        if not sid:
            continue
        names = {sid.lower()}
        if len(parts) >= 2 and parts[1].strip():
            names.add(parts[1].strip().lower())
        out[sid] = names
    return out


def _norm_en_text(s: str) -> str:
    return re.sub(r"\s+", " ", _NORM_WORDS_RE.sub(" ", s.lower())).strip()


def _to_ms(h: str, m: str, s: str, ms: str) -> int:
    return ((int(h) * 60 + int(m)) * 60 + int(s)) * 1000 + int(ms)


def _parse_srt_blocks(
    path: Path, speaker_tokens: set[str] | None
) -> tuple[list[tuple[int, int, str, str]], list[str]]:
    """Return ([(start_ms, end_ms, speaker_prefix, body_without_speaker)], issues)."""
    try:
        raw = path.read_text(encoding="utf-8-sig", errors="replace").replace("\r\n", "\n").replace("\r", "\n")
    except OSError as exc:
        return [], [f"cannot read '{path.name}': {exc}"]
    blocks: list[tuple[int, int, str, str]] = []
    issues: list[str] = []
    for chunk in re.split(r"\n{2,}", raw.strip()):
        lines = [ln.strip() for ln in chunk.splitlines() if ln.strip()]
        if not lines:
            continue
        time_idx = 1 if (len(lines) >= 2 and lines[0].isdigit()) else 0
        m = _SRT_RANGE_RE.match(lines[time_idx]) if time_idx < len(lines) else None
        if not m:
            issues.append(f"malformed timecode in '{path.name}': {lines[0][:40]!r}")
            continue
        s_ms = _to_ms(*m.groups()[:4])
        e_ms = _to_ms(*m.groups()[4:])
        if e_ms <= s_ms:
            issues.append(f"invalid range {s_ms}..{e_ms}ms in '{path.name}'")
        if blocks:
            prev_s, prev_e, _, _ = blocks[-1]
            if s_ms < prev_s:
                issues.append(f"non-monotonic cue start {s_ms}ms < {prev_s}ms in '{path.name}'")
            elif s_ms < prev_e:
                issues.append(f"overlapping cue {s_ms}ms < prev end {prev_e}ms in '{path.name}'")
        text_parts: list[str] = []
        cue_spk = ""
        for tln in lines[time_idx + 1 :]:
            if ":" in tln:
                pref, rest = tln.split(":", 1)
                pref_s = pref.strip()
                if (speaker_tokens and pref_s in speaker_tokens) or (
                    not speaker_tokens and _SRT_PREFIX_RE.match(tln)
                ):
                    if not cue_spk:
                        cue_spk = pref_s
                    tln = rest.strip()
            if tln:
                text_parts.append(tln)
        body = re.sub(r"\s+", " ", " ".join(text_parts)).strip()
        blocks.append((s_ms, e_ms, cue_spk, body))
    if not blocks:
        issues.append(f"empty or unparseable cues file '{path.name}'")
    return blocks, issues


def _check_srt_qa(
    blocks: list[tuple[int, int, str, str]],
    label: str,
    *,
    speaker_map: dict[str, set[str]] | None = None,
) -> list[str]:
    """Check consecutive duplicate speaker prefixes and Whisper hallucinations in parsed SRT blocks."""
    warns: list[str] = []

    def _canon_spk(tok: str) -> str:
        low = tok.strip().lower()
        if not low:
            return ""
        if speaker_map:
            for sid, aliases in speaker_map.items():
                if low in aliases:
                    return sid.lower()
        return low

    prev_spk = ""
    prev_end = -1
    for bi, (bs, be, spk, body) in enumerate(blocks, start=1):
        c_spk = _canon_spk(spk)
        if c_spk and c_spk != "cc" and c_spk == prev_spk and prev_end >= 0 and (bs - prev_end) <= 3000:
            warns.append(f"{label} #{bi} repeats speaker '{spk}' on consecutive cue")
        if c_spk == "cc":
            prev_spk = ""
        elif c_spk:
            prev_spk = c_spk
        prev_end = be

        if phrase := _find_hallucination(body):
            warns.append(f"{label} #{bi} contains Whisper hallucination '{phrase}'")
    return warns


def _load_wav_durations_ms(audio_src: Path | None) -> dict[str, int]:
    """Read WAV header durations (ms) from a directory or .zip/.pak archive without decoding PCM."""
    durs: dict[str, int] = {}
    if not audio_src or not audio_src.exists():
        return durs

    def _wav_ms(raw: bytes) -> int:
        try:
            with wave.open(io.BytesIO(raw), "rb") as wf:
                fr = wf.getframerate()
                return int(round(wf.getnframes() * 1000.0 / fr)) if fr > 0 else 0
        except (wave.Error, EOFError, OSError):
            return 0

    if audio_src.is_file() and zipfile.is_zipfile(audio_src):
        with zipfile.ZipFile(audio_src, "r") as zf:
            for name in zf.namelist():
                if name.lower().endswith(".wav"):
                    ms = _wav_ms(zf.read(name))
                    if ms > 0:
                        norm = name.replace("\\", "/").lower()
                        durs[norm] = ms
                        durs.setdefault(Path(norm).name, ms)
    elif audio_src.is_dir():
        for p in audio_src.rglob("*.wav"):
            ms = _wav_ms(p.read_bytes())
            if ms > 0:
                norm = p.relative_to(audio_src).as_posix().lower()
                durs[norm] = ms
                durs.setdefault(p.name.lower(), ms)
    return durs


def _srt_max_end_ms(path: Path) -> int:
    max_ms = 0
    try:
        text = path.read_text(encoding="utf-8-sig", errors="replace")
    except OSError:
        return 0
    for hh, mm, ss, ms in _SRT_END_RE.findall(text):
        end_ms = ((int(hh) * 60 + int(mm)) * 60 + int(ss)) * 1000 + int(ms)
        if end_ms > max_ms:
            max_ms = end_ms
    return max_ms


def _find_sidecar_cues(tsv_path: Path, crc_l: str, sfx: str, cues_col: str) -> Path | None:
    lang_dir = tsv_path.parent
    cues_dir = lang_dir / "cues"
    if cues_col:
        p = Path(cues_col)
        if (lang_dir / p).is_file():
            return lang_dir / p
        if (cues_dir / p).is_file():
            return cues_dir / p
    if not cues_dir.is_dir():
        return None
    if crc_l and crc_l not in ("-", "0", "00000000"):
        for cand in (cues_dir / f"0x{crc_l}.srt", cues_dir / f"{crc_l}.srt"):
            if cand.is_file():
                return cand
    stem = Path(sfx).stem if sfx else ""
    if stem and (cues_dir / f"{stem}.srt").is_file():
        return cues_dir / f"{stem}.srt"
    return None


def _dialogue_group(sfx: str) -> str:
    stem = Path(sfx).stem
    m = _GROUP_PREFIX_RE.match(stem)
    if not m:
        return ""
    parent = Path(sfx).parent.as_posix()
    prefix = m.group(1)
    return f"{parent}/{prefix}" if parent and parent != "." else prefix


def validate(
    tsv_path: Path,
    speakers_path: Path | None = None,
    *,
    glossary_path: Path | None = None,
    audio_src: Path | None = None,
    max_cps: float = 0.0,
    long_sec: float = 9.5,
    max_cue_chars: int = 135,
    max_cue_sec: float = 9.0,
    strict_qa: bool = False,
) -> int:
    try:
        raw_bytes = tsv_path.read_bytes()
        text_raw = raw_bytes.decode("utf-8")
    except UnicodeDecodeError as exc:
        print(f"ERROR: Not valid UTF-8: {exc}")
        return 1
    except OSError as exc:
        print(f"ERROR: Cannot read {tsv_path}: {exc}")
        return 1

    warnings = 0
    for issue in _check_bom_crlf(tsv_path, tsv_path.name):
        print(f"WARN {issue}")
        warnings += 1
    if text_raw.startswith("\ufeff"):
        text_raw = text_raw[1:]
    lines = text_raw.splitlines()

    if not lines:
        print("ERROR: Empty file")
        return 1

    hdr_cols = _resolve_header_cols(lines[0])
    hdr_len = len(lines[0].split("\t"))
    max_expected_cols = max(10, hdr_len)
    fp_idx = hdr_cols["fingerprint"]
    cues_idx = hdr_cols["cues_file"]
    layer_idx = hdr_cols["layer"]

    if speakers_path and speakers_path.is_file():
        for issue in _check_bom_crlf(speakers_path, speakers_path.name):
            print(f"WARN {issue}")
            warnings += 1

    if glossary_path is None:
        glossary_path = _discover_glossary(tsv_path)

    allowed_speakers = load_speakers(speakers_path) if speakers_path else None
    speaker_tokens = _load_speaker_tokens(speakers_path) if speakers_path else None
    speaker_map = _load_speaker_map(speakers_path)
    all_speaker_names = sorted(
        {n for names in speaker_map.values() for n in names if len(n) >= 3 and n != "cc"},
        key=len,
        reverse=True,
    )
    speaker_name_res = [(n, re.compile(r"\b" + re.escape(n) + r"\b", re.IGNORECASE)) for n in all_speaker_names]
    wav_durs = _load_wav_durations_ms(audio_src)
    glossary = load_glossary(glossary_path) if glossary_path else []
    seen_crc: set[str] = set()
    seen_sfx: set[str] = set()
    referenced_cues: set[str] = set()
    group_pronouns: dict[str, tuple[bool, bool, int]] = {}
    group_prios: dict[str, list[tuple[int, str, int]]] = {}
    splice_rows: list[tuple[int, str, str, bool]] = []  # (line_no, sfx, norm_en, has_cues)
    long_total = 0
    long_with_cues = 0
    errors = 0

    for line_no, raw in enumerate(lines[1:], start=2):
        cols = raw.split("\t")
        if len(cols) < 8 or len(cols) > max_expected_cols:
            print(f"Line {line_no}: expected 8..{max_expected_cols} columns, got {len(cols)}")
            errors += 1
            continue

        crc, sid, sfx, speaker, dur_s, prio_s, en, ru = cols[:8]
        fp = cols[fp_idx].strip() if (fp_idx is not None and len(cols) > fp_idx) else ""
        cues_col = cols[cues_idx].strip() if (cues_idx is not None and len(cols) > cues_idx) else ""
        if cues_col == "-":
            cues_col = ""
        layer_val = cols[layer_idx].strip().lower() if (layer_idx is not None and len(cols) > layer_idx) else ""
        if layer_val and layer_val != "-" and layer_val not in VALID_LAYERS:
            print(f"Line {line_no} ({sfx}): invalid layer '{layer_val}' (expected one of {sorted(VALID_LAYERS)})")
            errors += 1
        if fp and fp.lower() not in ("-", "0", "0000000000000000"):
            fp_l = fp[2:].lower() if fp.lower().startswith("0x") else fp.lower()
            if len(fp_l) != 16 or any(c not in "0123456789abcdef" for c in fp_l):
                print(f"Line {line_no} ({sfx}): invalid fingerprint '{fp}'")
                errors += 1
        crc_l = crc.lower()
        if crc_l in ("-", "0", "00000000"):
            if not sfx.strip() and not sid.strip():
                print(f"Line {line_no}: empty crc32_u8 requires sfx_id or sfx_define")
                errors += 1
        else:
            if len(crc_l) != 8 or any(c not in "0123456789abcdef" for c in crc_l):
                print(f"Line {line_no} ({sfx}): invalid crc32_u8 '{crc}'")
                errors += 1
            if crc_l in seen_crc:
                print(f"Line {line_no} ({sfx}): duplicate crc32_u8 '{crc}'")
                errors += 1
            seen_crc.add(crc_l)

        if sfx in seen_sfx:
            print(f"Line {line_no}: duplicate sfx_define '{sfx}'")
            errors += 1
        seen_sfx.add(sfx)

        if not speaker.strip():
            print(f"Line {line_no} ({sfx}): empty speaker")
            errors += 1
        elif allowed_speakers is not None and speaker not in allowed_speakers:
            print(f"Line {line_no} ({sfx}): unknown speaker '{speaker}' (not in {speakers_path.name})")
            errors += 1

        dur = 0.0
        try:
            dur = float(dur_s)
            if dur <= 0.0:
                print(f"Line {line_no} ({sfx}): duration_sec must be > 0 ({dur_s})")
                errors += 1
        except ValueError:
            print(f"Line {line_no} ({sfx}): invalid duration_sec '{dur_s}'")
            errors += 1

        prio_val: int | None = None
        try:
            prio_val = int(prio_s)
        except ValueError:
            print(f"Line {line_no} ({sfx}): invalid priority '{prio_s}'")
            errors += 1

        ru_s = ru.strip()
        if not ru_s:
            print(f"Line {line_no} ({sfx}): empty translation text")
            errors += 1
        else:
            is_todo = ru_s.startswith("[TODO")
            is_sfx_placeholder = ru_s.lower() == "[sfx]" and speaker.strip() != "CC"
            if is_todo:
                print(f"WARN Line {line_no} ({sfx}): placeholder '{ru_s}'")
                warnings += 1
            elif is_sfx_placeholder:
                print(f"WARN Line {line_no} ({sfx}): '[SFX]' assigned to speaker '{speaker}' instead of CC")
                warnings += 1

            for field_name, field_txt in (("text_en", en), ("text_ru", ru_s)):
                if phrase := _find_hallucination(field_txt):
                    print(f"WARN Line {line_no} ({sfx}): {field_name} contains Whisper hallucination '{phrase}'")
                    warnings += 1

            if speaker.strip() != "CC" and layer_val != "sfx" and not is_todo and not is_sfx_placeholder:
                if _BRACKET_ANNOT_RE.search(ru_s):
                    print(f"WARN Line {line_no} ({sfx}): bracket/paren annotation in non-CC speaker '{speaker}'")
                    warnings += 1

            cues_file = _find_sidecar_cues(tsv_path, crc_l, sfx, cues_col)
            has_cues = cues_file is not None
            sfx_low = sfx.replace("\\", "/").lower()
            real_dur_ms = wav_durs.get(sfx_low) or wav_durs.get(Path(sfx_low).name) or int(round(dur * 1000.0))
            if cues_file is not None:
                referenced_cues.add(cues_file.name.lower())
                for issue in _check_bom_crlf(cues_file, f"cues/{cues_file.name}"):
                    print(f"WARN Line {line_no} ({sfx}): {issue}")
                    warnings += 1
                blocks, srt_issues = _parse_srt_blocks(cues_file, speaker_tokens)
                for iss in srt_issues:
                    print(f"WARN Line {line_no} ({sfx}): {iss}")
                    warnings += 1
                for qa_w in _check_srt_qa(blocks, f"cues '{cues_file.name}'", speaker_map=speaker_map):
                    print(f"WARN Line {line_no} ({sfx}): {qa_w}")
                    warnings += 1
                max_end_ms = max((e for _, e, _, _ in blocks), default=0)
                if real_dur_ms > 0:
                    if max_end_ms > real_dur_ms + 500:
                        print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' ends at {max_end_ms/1000:.2f}s (> audio {real_dur_ms/1000:.2f}s)")
                        warnings += 1
                    elif real_dur_ms >= 3000 and 0 < max_end_ms < int(real_dur_ms * 0.6):
                        print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' ends early at {max_end_ms/1000:.2f}s (< 60% of audio {real_dur_ms/1000:.2f}s)")
                        warnings += 1
                if len(blocks) == 1 and real_dur_ms > 0 and real_dur_ms <= 5500:
                    cue_speakers = {spk.lower() for _, _, spk, _ in blocks if spk}
                    if len(cue_speakers) <= 1:
                        print(f"WARN Line {line_no} ({sfx}): single-cue sidecar '{cues_file.name}' ({real_dur_ms/1000:.2f}s <= 5.5s) with 1 speaker")
                        warnings += 1
                for bi, (bs, be, _, body) in enumerate(blocks, start=1):
                    if len(body) > max_cue_chars:
                        print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' #{bi} too long ({len(body)} > {max_cue_chars} chars)")
                        warnings += 1
                    if max_cue_sec > 0.0 and (be - bs) > int(round(max_cue_sec * 1000.0)):
                        print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' #{bi} too slow ({(be-bs)/1000:.2f}s > {max_cue_sec:.1f}s)")
                        warnings += 1
                inline_sw = _srt_inline_speaker_switches(cues_file)
                if inline_sw:
                    print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' has {inline_sw} inline speaker switch(es) ('— Speaker:')")
                    warnings += 1
                joined = _srt_joined_text(cues_file, speaker_tokens)
                if joined and re.sub(r"\s+", " ", ru_s) != joined:
                    print(f"WARN Line {line_no} ({sfx}): text_ru differs from cues '{cues_file.name}' (run --sync-cues)")
                    warnings += 1
            if speaker.strip() != "CC":
                is_long_dur = dur >= long_sec
                if is_long_dur:
                    long_total += 1
                    if has_cues:
                        long_with_cues += 1
                    else:
                        print(f"WARN Line {line_no} ({sfx}): long clip ({dur:.2f}s >= {long_sec:.1f}s) without sidecar cues/*.srt")
                        warnings += 1
                elif not has_cues and len(ru_s) >= max_cue_chars and not ru_s.startswith("["):
                    print(f"WARN Line {line_no} ({sfx}): long text ({len(ru_s)} >= {max_cue_chars} chars) without sidecar cues/*.srt")
                    warnings += 1

                en_s = en.strip()
                if len(en_s) > 50 and not ru_s.startswith("["):
                    ratio = len(ru_s) / len(en_s)
                    if ratio < 0.45 or ratio > 2.2:
                        print(f"WARN Line {line_no} ({sfx}): translation length ratio {ratio:.2f} (ru={len(ru_s)}, en={len(en_s)})")
                        warnings += 1

                own_names = speaker_map.get(speaker.strip(), {speaker.strip().lower()})
                for nm in own_names:
                    if len(nm) >= 3 and re.match(r"^" + re.escape(nm) + r"[,!]", ru_s, re.IGNORECASE):
                        print(f"WARN Line {line_no} ({sfx}): possible speaker conflict ('{nm},' addressed by speaker={speaker})")
                        warnings += 1
                        break
                    if len(nm) >= 3 and en_s and re.match(r"^" + re.escape(nm) + r"[,!]", en_s, re.IGNORECASE):
                        print(f"WARN Line {line_no} ({sfx}): possible speaker conflict (EN '{nm},' addressed by speaker={speaker})")
                        warnings += 1
                        break

                norm_en = _norm_en_text(en_s)
                if len(norm_en) >= 20:
                    splice_rows.append((line_no, sfx, norm_en, has_cues))

                if not has_cues and dur >= 5.5:
                    combined = f"{en_s} {ru_s}"
                    mentioned = {n for n, pat in speaker_name_res if pat.search(combined)}
                    # Collapse aliases of the same speaker_id so "Jack" + "Джек" counts as 1 name.
                    mentioned_ids = {
                        sid for sid, names in speaker_map.items() if names & mentioned
                    }
                    if _Q_AND_REPLY_RE.search(en_s) or len(mentioned_ids) >= 2:
                        print(f"WARN Line {line_no} ({sfx}): possible multi-speaker clip ({dur:.2f}s) without cues/*.srt")
                        warnings += 1
            if max_cps > 0.0 and dur >= 0.5 and not has_cues and speaker.strip() != "CC" and not ru_s.startswith("["):
                cps = len(ru_s) / dur
                if cps > max_cps:
                    print(f"WARN Line {line_no} ({sfx}): high reading speed {cps:.1f} CPS (> {max_cps:.1f})")
                    warnings += 1

            if glossary and en.strip():
                ru_low = ru_s.lower()
                for pat, src_term, tgt_term in glossary:
                    if pat.search(en) and tgt_term.lower() not in ru_low:
                        print(f"WARN Line {line_no} ({sfx}): glossary mismatch '{src_term}' -> expected '{tgt_term}'")
                        warnings += 1

            grp = _dialogue_group(sfx)
            if grp and speaker.strip() != "CC":
                has_inf = bool(_INFORMAL_RU_RE.search(ru_s))
                has_frm = bool(_FORMAL_RU_RE.search(ru_s))
                if has_inf or has_frm:
                    prev_inf, prev_frm, first_line = group_pronouns.get(grp, (False, False, line_no))
                    group_pronouns[grp] = (prev_inf or has_inf, prev_frm or has_frm, first_line)
                if prio_val is not None:
                    group_prios.setdefault(grp, []).append((line_no, sfx, prio_val))

    cues_dir = tsv_path.parent / "cues"
    if cues_dir.is_dir():
        for fp in sorted(cues_dir.iterdir()):
            if not fp.is_file() or fp.suffix.lower() != ".srt":
                continue
            if not _CANON_CRC_SRT_RE.match(fp.name):
                print(f"WARN cues/{fp.name}: non-canonical filename (expected 0x<8 lowercase hex>.srt)")
                warnings += 1
            if fp.name.lower() not in referenced_cues:
                print(f"WARN cues/{fp.name}: orphan file (no matching row in {tsv_path.name})")
                warnings += 1

    movies_dir = tsv_path.parent / "movies"
    if movies_dir.is_dir():
        for fp in sorted(movies_dir.rglob("*.srt")):
            if not fp.is_file():
                continue
            rel = fp.relative_to(tsv_path.parent).as_posix()
            for issue in _check_bom_crlf(fp, rel):
                print(f"WARN {issue}")
                warnings += 1
            m_blocks, m_issues = _parse_srt_blocks(fp, speaker_tokens)
            for iss in m_issues:
                print(f"WARN {rel}: {iss}")
                warnings += 1
            for qa_w in _check_srt_qa(m_blocks, rel, speaker_map=speaker_map):
                print(f"WARN {qa_w}")
                warnings += 1

    # Substring splice check: if row A's normalized text_en contains a strictly shorter row B (>= 20 chars) without .srt.
    by_len = sorted(splice_rows, key=lambda x: len(x[2]))
    for i, (ln_a, sfx_a, txt_a, has_cues_a) in enumerate(by_len):
        if has_cues_a:
            continue
        for ln_b, sfx_b, txt_b, _ in by_len[:i]:
            if len(txt_b) >= len(txt_a):
                break
            if txt_b != txt_a and txt_b in txt_a:
                print(f"WARN Line {ln_a} ({sfx_a}): unsplit substring splice containing line {ln_b} ({sfx_b})")
                warnings += 1
                break

    for grp, (has_inf, has_frm, first_line) in sorted(group_pronouns.items()):
        if has_inf and has_frm:
            print(f"WARN Group '{grp}' (from line {first_line}): mixed informal/formal pronouns (ты/вы)")
            warnings += 1

    for grp, items in sorted(group_prios.items()):
        if any(p >= 7 for _, _, p in items):
            for ln, sfx, p in items:
                if 3 <= p <= 5:
                    print(f"WARN Line {ln} ({sfx}): priority {p} may be blocked by dialogue focus (group '{grp}' has priority >= 7)")
                    warnings += 1

    total_rows = len(lines) - 1
    if long_total:
        pct = (long_total / total_rows * 100.0) if total_rows else 0.0
        print(f"Long clips (>= {long_sec:.1f}s): {long_total} / {total_rows} ({pct:.1f}%), with cues: {long_with_cues}")
    print(f"Checked {total_rows} rows in {tsv_path}: {errors} error(s), {warnings} warning(s)")
    if errors:
        return 1
    if strict_qa and warnings:
        return 1
    return 0
