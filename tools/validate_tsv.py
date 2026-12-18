#!/usr/bin/env python3
"""Validate RetroCC subtitles.tsv format, encoding, duplicates, and optional speakers.tsv."""

import argparse
import sys
from pathlib import Path


def load_speakers(path: Path) -> set[str]:
    speakers: set[str] = {"CC"}
    for line in path.read_text(encoding="utf-8").splitlines():
        if not line or line.startswith("#") or line.startswith("speaker_id\t"):
            continue
        sp = line.split("\t")[0].strip()
        if sp:
            speakers.add(sp)
    return speakers


def validate(tsv_path: Path, speakers_path: Path | None = None) -> int:
    try:
        lines = tsv_path.read_text(encoding="utf-8").splitlines()
    except UnicodeDecodeError as exc:
        print(f"ERROR: Not valid UTF-8: {exc}")
        return 1

    if not lines:
        print("ERROR: Empty file")
        return 1

    allowed_speakers = load_speakers(speakers_path) if speakers_path else None
    seen_crc: set[str] = set()
    seen_sfx: set[str] = set()
    errors = 0

    for line_no, raw in enumerate(lines[1:], start=2):
        cols = raw.split("\t")
        if len(cols) not in (8, 9):
            print(f"Line {line_no}: expected 8 or 9 columns, got {len(cols)}")
            errors += 1
            continue

        crc, sid, sfx, speaker, dur_s, prio_s, _en, ru = cols[:8]
        fp = cols[8].strip() if len(cols) == 9 else ""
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

        try:
            if float(dur_s) <= 0.0:
                print(f"Line {line_no} ({sfx}): duration_sec must be > 0 ({dur_s})")
                errors += 1
        except ValueError:
            print(f"Line {line_no} ({sfx}): invalid duration_sec '{dur_s}'")
            errors += 1

        try:
            int(prio_s)
        except ValueError:
            print(f"Line {line_no} ({sfx}): invalid priority '{prio_s}'")
            errors += 1

        if not ru.strip():
            print(f"Line {line_no} ({sfx}): empty translation text")
            errors += 1

    print(f"Checked {len(lines) - 1} rows in {tsv_path}: {errors} error(s)")
    return 1 if errors else 0


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description="Validate RetroCC subtitles.tsv")
    ap.add_argument("subtitles", type=Path, help="Path to subtitles.tsv")
    ap.add_argument("--speakers", type=Path, default=None, help="Optional speakers.tsv to validate speaker IDs")
    args = ap.parse_args()
    sys.exit(validate(args.subtitles, args.speakers))
