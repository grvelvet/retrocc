"""Validate RetroCC subtitles.tsv format, encoding, duplicates, speakers, and QA checks."""

from __future__ import annotations

import re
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
_INLINE_SPEAKER_RE = re.compile(r"\s+[—–-]\s+[A-Z][a-z]+:\s*")
_SRT_TIME_RE = re.compile(r"^\d{2}:\d{2}:\d{2}[,.]\d{3}\s*-->\s*\d{2}:\d{2}:\d{2}[,.]\d{3}")
_SRT_PREFIX_RE = re.compile(r"^([A-Za-z][A-Za-z0-9_]{0,31}):\s*")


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
        cues_col = cols[9].strip() if len(cols) >= 10 else ""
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
    max_cps: float = 22.0,
    long_sec: float = 10.0,
    strict_qa: bool = False,
) -> int:
    try:
        lines = tsv_path.read_text(encoding="utf-8").splitlines()
    except UnicodeDecodeError as exc:
        print(f"ERROR: Not valid UTF-8: {exc}")
        return 1

    if not lines:
        print("ERROR: Empty file")
        return 1

    allowed_speakers = load_speakers(speakers_path) if speakers_path else None
    speaker_tokens = _load_speaker_tokens(speakers_path) if speakers_path else None
    glossary = load_glossary(glossary_path) if glossary_path else []
    seen_crc: set[str] = set()
    seen_sfx: set[str] = set()
    group_pronouns: dict[str, tuple[bool, bool, int]] = {}
    group_prios: dict[str, list[tuple[int, str, int]]] = {}
    long_total = 0
    long_with_cues = 0
    errors = 0
    warnings = 0

    for line_no, raw in enumerate(lines[1:], start=2):
        cols = raw.split("\t")
        if len(cols) not in (8, 9, 10):
            print(f"Line {line_no}: expected 8, 9, or 10 columns, got {len(cols)}")
            errors += 1
            continue

        crc, sid, sfx, speaker, dur_s, prio_s, en, ru = cols[:8]
        fp = cols[8].strip() if len(cols) >= 9 else ""
        cues_col = cols[9].strip() if len(cols) >= 10 else ""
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
            if ru_s.startswith("[TODO"):
                print(f"WARN Line {line_no} ({sfx}): placeholder '{ru_s}'")
                warnings += 1
            elif ru_s.lower() == "[sfx]" and speaker.strip() != "CC":
                print(f"WARN Line {line_no} ({sfx}): '[SFX]' assigned to speaker '{speaker}' instead of CC")
                warnings += 1

            cues_file = _find_sidecar_cues(tsv_path, crc_l, sfx, cues_col)
            has_cues = cues_file is not None
            if cues_file is not None and dur > 0.0:
                max_end_ms = _srt_max_end_ms(cues_file)
                dur_ms = int(round(dur * 1000.0))
                if max_end_ms > dur_ms + 500:
                    print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' ends at {max_end_ms/1000:.2f}s (> audio {dur:.2f}s)")
                    warnings += 1
                elif dur_ms >= 3000 and 0 < max_end_ms < int(dur_ms * 0.6):
                    print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' ends early at {max_end_ms/1000:.2f}s (< 60% of audio {dur:.2f}s)")
                    warnings += 1
                inline_sw = _srt_inline_speaker_switches(cues_file)
                if inline_sw:
                    print(f"WARN Line {line_no} ({sfx}): cues '{cues_file.name}' has {inline_sw} inline speaker switch(es) ('— Speaker:')")
                    warnings += 1
                joined = _srt_joined_text(cues_file, speaker_tokens)
                if joined and re.sub(r"\s+", " ", ru_s) != joined:
                    print(f"WARN Line {line_no} ({sfx}): text_ru differs from cues '{cues_file.name}' (run --sync-cues)")
                    warnings += 1
            if dur >= long_sec and speaker.strip() != "CC":
                long_total += 1
                if has_cues:
                    long_with_cues += 1
                else:
                    print(f"WARN Line {line_no} ({sfx}): long clip ({dur:.2f}s >= {long_sec:.1f}s) without sidecar cues/*.srt")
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
