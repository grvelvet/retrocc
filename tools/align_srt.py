#!/usr/bin/env python3
"""Align, normalize, and shift RetroCC .srt subtitle files.

Supports:
  1. Time shifting (--offset-ms), CPS-based duration normalization, and overlap removal.
  2. Duration matching from a RetroCC subtitles.tsv dictionary (--tsv).
  3. Audio/video speech-onset snapping (--media <.bik/.wav/...> via ffmpeg + energy VAD).
"""

from __future__ import annotations

import argparse
import bisect
import math
import pathlib
import re
import shutil
import struct
import subprocess
import tempfile
import wave
from dataclasses import dataclass


TIME_RE = re.compile(
    r"^\s*(\d{2}):(\d{2}):(\d{2})[,.](\d{3})\s*-->\s*(\d{2}):(\d{2}):(\d{2})[,.](\d{3})\s*$"
)


@dataclass
class Cue:
    start_ms: int
    end_ms: int
    lines: list[str]


def parse_ms(hh: str, mm: str, ss: str, ms: str) -> int:
    return ((int(hh) * 60 + int(mm)) * 60 + int(ss)) * 1000 + int(ms)


def format_ms(total_ms: int) -> str:
    total_ms = max(0, total_ms)
    ms = total_ms % 1000
    s = (total_ms // 1000) % 60
    m = (total_ms // 60000) % 60
    h = total_ms // 3600000
    return f"{h:02d}:{m:02d}:{s:02d},{ms:03d}"


def load_srt(path: pathlib.Path) -> list[Cue]:
    raw = path.read_text(encoding="utf-8-sig", errors="replace").splitlines()
    cues: list[Cue] = []
    block: list[str] = []

    def flush() -> None:
        if len(block) < 2:
            block.clear()
            return
        t_idx = 0
        m = TIME_RE.match(block[0])
        if not m and len(block) >= 3:
            t_idx = 1
            m = TIME_RE.match(block[1])
        if m:
            start = parse_ms(*m.groups()[:4])
            end = parse_ms(*m.groups()[4:])
            lines = [ln for ln in block[t_idx + 1 :] if ln.strip()]
            if lines and end > start:
                cues.append(Cue(start, end, lines))
        block.clear()

    for line in raw:
        if not line.strip():
            flush()
        else:
            block.append(line.rstrip("\r"))
    flush()
    return cues


def save_srt(path: pathlib.Path, cues: list[Cue]) -> None:
    out: list[str] = []
    for idx, cue in enumerate(cues, 1):
        out.append(str(idx))
        out.append(f"{format_ms(cue.start_ms)} --> {format_ms(cue.end_ms)}")
        out.extend(cue.lines)
        out.append("")
    path.write_text("\n".join(out), encoding="utf-8")


def normalize_text(text: str) -> str:
    text = re.sub(r"^\[[^\]]+\]\s*", "", text.strip())
    text = re.sub(r"^[^:\d]{1,30}:\s*", "", text)
    return re.sub(r"\s+", " ", text).strip().lower()


def load_tsv_durations(tsv_path: pathlib.Path) -> dict[str, int]:
    durations: dict[str, int] = {}
    lines = tsv_path.read_text(encoding="utf-8-sig", errors="replace").splitlines()
    for line in lines[1:]:
        cols = line.split("\t")
        if len(cols) < 8:
            continue
        try:
            dur_ms = int(round(float(cols[4]) * 1000.0))
        except ValueError:
            continue
        if dur_ms <= 0:
            continue
        for col in (cols[6], cols[7]):
            key = normalize_text(col)
            if key and key not in durations:
                durations[key] = dur_ms
    return durations


def extract_wav_16k(media_path: pathlib.Path, tmp_dir: pathlib.Path) -> pathlib.Path | None:
    if media_path.suffix.lower() == ".wav":
        return media_path
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return None
    out_wav = tmp_dir / f"{media_path.stem}.wav"
    cmd = [
        ffmpeg,
        "-y",
        "-loglevel",
        "error",
        "-i",
        str(media_path),
        "-ac",
        "1",
        "-ar",
        "16000",
        "-sample_fmt",
        "s16",
        str(out_wav),
    ]
    res = subprocess.run(cmd, capture_output=True)
    return out_wav if res.returncode == 0 and out_wav.exists() else None


def detect_speech_segments(wav_path: pathlib.Path, frame_ms: int = 20) -> list[tuple[int, int]]:
    with wave.open(str(wav_path), "rb") as wf:
        sr = wf.getframerate()
        ch = wf.getnchannels()
        sw = wf.getsampwidth()
        if sr <= 0 or sw != 2:
            return []
        frame_samples = max(1, (sr * frame_ms) // 1000)
        energies: list[float] = []
        while True:
            raw = wf.readframes(frame_samples)
            if not raw:
                break
            count = len(raw) // (2 * ch)
            if count == 0:
                break
            samples = struct.unpack(f"<{count * ch}h", raw[: count * 2 * ch])
            step = ch
            acc = 0.0
            for i in range(0, len(samples), step):
                s = samples[i]
                acc += s * s
            energies.append(math.sqrt(acc / count))

    if not energies:
        return []
    sorted_e = sorted(energies)
    noise_floor = sorted_e[max(0, int(len(sorted_e) * 0.2))]
    peak_e = sorted_e[max(0, int(len(sorted_e) * 0.95))]
    threshold = max(noise_floor * 2.5, peak_e * 0.12, 120.0)

    active = [e >= threshold for e in energies]
    # Bridge short pauses (< 250 ms) inside a spoken sentence.
    bridge = max(1, 250 // frame_ms)
    i = 0
    while i < len(active):
        if active[i]:
            j = i + 1
            while j < len(active) and not active[j] and (j - i) <= bridge:
                j += 1
            if j < len(active) and active[j]:
                for k in range(i + 1, j):
                    active[k] = True
            i = j
        else:
            i += 1

    segments: list[tuple[int, int]] = []
    start_idx: int | None = None
    for idx, on in enumerate(active):
        if on and start_idx is None:
            start_idx = idx
        elif not on and start_idx is not None:
            s_ms = start_idx * frame_ms
            e_ms = idx * frame_ms
            if e_ms - s_ms >= 180:
                segments.append((s_ms, e_ms))
            start_idx = None
    if start_idx is not None:
        s_ms = start_idx * frame_ms
        e_ms = len(active) * frame_ms
        if e_ms - s_ms >= 180:
            segments.append((s_ms, e_ms))
    return segments


def snap_cues_to_speech(
    cues: list[Cue], segments: list[tuple[int, int]], window_ms: int
) -> int:
    if not segments:
        return 0
    starts = [seg[0] for seg in segments]
    snapped = 0
    min_next_start = 0

    for cue in cues:
        lo = bisect.bisect_left(starts, max(min_next_start, cue.start_ms - window_ms))
        hi = bisect.bisect_right(starts, cue.start_ms + window_ms)
        best_idx = -1
        best_dist = window_ms + 1
        for idx in range(lo, hi):
            dist = abs(segments[idx][0] - cue.start_ms)
            if dist < best_dist:
                best_dist = dist
                best_idx = idx
        if best_idx >= 0:
            seg_s, seg_e = segments[best_idx]
            orig_dur = cue.end_ms - cue.start_ms
            cue.start_ms = seg_s
            cue.end_ms = max(seg_s + min(orig_dur, seg_e - seg_s + 400), seg_e)
            snapped += 1
        min_next_start = cue.start_ms + 200
    return snapped


def align_cues(
    cues: list[Cue],
    offset_ms: int,
    min_ms: int,
    max_ms: int,
    cps: float,
    gap_ms: int,
    tsv_durations: dict[str, int],
    segments: list[tuple[int, int]],
    snap_window_ms: int,
) -> tuple[list[Cue], int]:
    out = [Cue(max(0, c.start_ms + offset_ms), max(1, c.end_ms + offset_ms), list(c.lines)) for c in cues]

    snapped = 0
    if segments:
        snapped = snap_cues_to_speech(out, segments, snap_window_ms)

    for i, cue in enumerate(out):
        text_joined = " ".join(cue.lines)
        norm = normalize_text(text_joined)
        target_dur = cue.end_ms - cue.start_ms

        if norm in tsv_durations:
            target_dur = max(target_dur, tsv_durations[norm])
        elif cps > 0.0:
            char_count = len(re.sub(r"\s+", "", text_joined))
            cps_ms = int(round((char_count / cps) * 1000.0)) + 500
            target_dur = max(target_dur, cps_ms)

        target_dur = max(min_ms, min(max_ms, target_dur))
        cue.end_ms = cue.start_ms + target_dur

        if i + 1 < len(out):
            max_end = out[i + 1].start_ms - gap_ms
            if max_end > cue.start_ms + 300 and cue.end_ms > max_end:
                cue.end_ms = max_end

    return out, snapped


def find_media_for_srt(srt_path: pathlib.Path, media_root: pathlib.Path | None) -> pathlib.Path | None:
    if media_root is None:
        return None
    if media_root.is_file():
        return media_root
    stem = srt_path.stem.lower()
    for ext in (".bik", ".wav", ".mp4", ".avi", ".ogg", ".wmv"):
        for cand in media_root.rglob(f"*{ext}"):
            if cand.stem.lower() == stem:
                return cand
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description="Align, shift, and normalize RetroCC .srt files.")
    ap.add_argument("target", type=pathlib.Path, help=".srt file or directory containing .srt files")
    ap.add_argument("--offset-ms", type=int, default=0, help="Constant shift in ms (e.g. 500 or -300)")
    ap.add_argument("--min-ms", type=int, default=1200, help="Minimum cue duration in ms (default: 1200)")
    ap.add_argument("--max-ms", type=int, default=12000, help="Maximum cue duration in ms (default: 12000)")
    ap.add_argument("--cps", type=float, default=16.0, help="Reading speed in chars/sec (0 to disable, default: 16)")
    ap.add_argument("--gap-ms", type=int, default=60, help="Minimum gap between cues in ms (default: 60)")
    ap.add_argument("--tsv", type=pathlib.Path, default=None, help="Optional subtitles.tsv for duration lookup")
    ap.add_argument("--media", type=pathlib.Path, default=None, help="Optional video/audio file or folder for VAD snap")
    ap.add_argument("--snap-window-ms", type=int, default=2500, help="Max speech-onset snap distance in ms (default: 2500)")
    ap.add_argument("--dry-run", action="store_true", help="Report changes without modifying files")
    args = ap.parse_args()

    srt_files = [args.target] if args.target.is_file() else sorted(args.target.rglob("*.srt"))
    if not srt_files:
        print(f"No .srt files found at: {args.target}")
        return 1

    tsv_durations = load_tsv_durations(args.tsv) if args.tsv and args.tsv.exists() else {}

    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = pathlib.Path(tmp)
        for srt_path in srt_files:
            cues = load_srt(srt_path)
            if not cues:
                print(f"skip (empty/invalid): {srt_path}")
                continue

            segments: list[tuple[int, int]] = []
            media_file = find_media_for_srt(srt_path, args.media)
            if media_file is not None:
                wav_path = extract_wav_16k(media_file, tmp_dir)
                if wav_path is not None:
                    segments = detect_speech_segments(wav_path)
                else:
                    print(f"warn: ffmpeg unavailable or decode failed for {media_file}")

            aligned, snapped = align_cues(
                cues,
                offset_ms=args.offset_ms,
                min_ms=args.min_ms,
                max_ms=args.max_ms,
                cps=args.cps,
                gap_ms=args.gap_ms,
                tsv_durations=tsv_durations,
                segments=segments,
                snap_window_ms=args.snap_window_ms,
            )
            if not args.dry_run:
                save_srt(srt_path, aligned)
            print(
                f"{'[dry-run] ' if args.dry_run else ''}aligned {srt_path.name}: "
                f"{len(aligned)} cues (snapped={snapped}, media={'yes' if media_file else 'no'})"
            )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
