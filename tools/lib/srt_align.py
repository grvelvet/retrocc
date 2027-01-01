"""Align, normalize, and shift RetroCC .srt subtitle files.

Supports:
  1. Time shifting (--offset-ms), CPS-based duration normalization, and overlap removal.
  2. Duration matching from a RetroCC subtitles.tsv dictionary (--tsv).
  3. Audio/video speech-onset snapping (--media <.bik/.wav/...> via ffmpeg + energy VAD).
"""

from __future__ import annotations

import argparse
import bisect
import io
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


def _pcm_to_s16_mono_16k(pcm: bytes, sr: int, ch: int, bps: int) -> bytes:
    """Convert raw 8/16-bit PCM of any channel count & sample rate to 16-bit mono 16 kHz PCM."""
    if not pcm or sr <= 0 or ch <= 0 or bps not in (8, 16):
        return b""
    if sr == 16000 and ch == 1 and bps == 16:
        return pcm
    frame_bytes = ch * (bps // 8)
    total = len(pcm) // frame_bytes
    if total == 0:
        return b""
    try:
        import numpy as np  # type: ignore

        if bps == 16:
            arr = np.frombuffer(pcm[: total * frame_bytes], dtype=np.int16).astype(np.float32) / 32768.0
        else:
            arr = (np.frombuffer(pcm[: total * frame_bytes], dtype=np.uint8).astype(np.float32) - 128.0) / 128.0
        if ch > 1:
            arr = arr.reshape(total, ch).mean(axis=1)
        if sr != 16000:
            new_len = max(1, int(round(len(arr) * 16000.0 / float(sr))))
            x_old = np.linspace(0.0, 1.0, len(arr), endpoint=False)
            x_new = np.linspace(0.0, 1.0, new_len, endpoint=False)
            arr = np.interp(x_new, x_old, arr)
        return np.clip(arr * 32767.0, -32768.0, 32767.0).astype(np.int16).tobytes()
    except ImportError:
        if bps == 16:
            raw_s = struct.unpack_from(f"<{total * ch}h", pcm, 0)
            mono = [sum(raw_s[i * ch + c] for c in range(ch)) / float(ch) for i in range(total)]
        else:
            mono = [sum((pcm[i * ch + c] - 128) * 256.0 for c in range(ch)) / float(ch) for i in range(total)]
        new_len = total if sr == 16000 else max(1, int(round(total * 16000.0 / float(sr))))
        out: list[int] = []
        for i in range(new_len):
            pos = i * (total / float(new_len))
            idx = min(int(pos), total - 1)
            nxt = min(idx + 1, total - 1)
            frac = pos - idx
            val = mono[idx] + (mono[nxt] - mono[idx]) * frac
            out.append(max(-32768, min(32767, int(round(val)))))
        return struct.pack(f"<{len(out)}h", *out)


def _write_s16_mono_16k_wav(s16_pcm: bytes, out_wav: pathlib.Path) -> int:
    with wave.open(str(out_wav), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(16000)
        wf.writeframes(s16_pcm)
    return int(round((len(s16_pcm) // 2) * 1000.0 / 16000.0))


def wav_duration_ms(wav_path: pathlib.Path) -> int:
    try:
        with wave.open(str(wav_path), "rb") as wf:
            sr = wf.getframerate()
            return int(round(wf.getnframes() * 1000.0 / sr)) if sr > 0 else 0
    except (wave.Error, EOFError, OSError):
        return 0


def _decode_bytes_to_wav_16k(raw_bytes: bytes, ext: str, out_wav: pathlib.Path) -> int | None:
    """Decode any audio bytes (including 8-bit PCM and IMA ADPCM WAV) into 16-bit mono 16 kHz WAV.

    Returns exact decoded duration in milliseconds, or None on failure.
    """
    from .audio_fp import decode_audio_bytes

    decoded = decode_audio_bytes(raw_bytes, ext)
    if decoded is not None:
        pcm, sr, ch, bps = decoded
        s16 = _pcm_to_s16_mono_16k(pcm, sr, ch, bps)
        if s16:
            return _write_s16_mono_16k_wav(s16, out_wav)

    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        return None
    suffix = ext if ext.startswith(".") else f".{ext or 'wav'}"
    with tempfile.NamedTemporaryFile(suffix=suffix, delete=False) as src_tf:
        src_tf.write(raw_bytes)
        src_path = pathlib.Path(src_tf.name)
    try:
        cmd = [
            ffmpeg, "-y", "-loglevel", "error", "-i", str(src_path),
            "-ac", "1", "-ar", "16000", "-c:a", "pcm_s16le", str(out_wav),
        ]
        res = subprocess.run(cmd, capture_output=True)
        if res.returncode == 0 and out_wav.exists():
            dur_ms = wav_duration_ms(out_wav)
            return dur_ms if dur_ms > 0 else None
        return None
    finally:
        src_path.unlink(missing_ok=True)


def extract_wav_16k(media_path: pathlib.Path, tmp_dir: pathlib.Path) -> pathlib.Path | None:
    """Force-decode ANY media/WAV (including 8-bit PCM and IMA ADPCM) into 16-bit mono 16 kHz PCM WAV."""
    out_wav = tmp_dir / f"{media_path.stem}_16k.wav"
    ffmpeg = shutil.which("ffmpeg")
    if ffmpeg:
        cmd = [
            ffmpeg, "-y", "-loglevel", "error", "-i", str(media_path),
            "-ac", "1", "-ar", "16000", "-c:a", "pcm_s16le", str(out_wav),
        ]
        res = subprocess.run(cmd, capture_output=True)
        if res.returncode == 0 and out_wav.exists():
            return out_wav

    try:
        raw_bytes = media_path.read_bytes()
    except OSError:
        return None
    dur_ms = _decode_bytes_to_wav_16k(raw_bytes, media_path.suffix.lower() or ".wav", out_wav)
    return out_wav if dur_ms is not None and out_wav.exists() else None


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
            acc = 0.0
            for i in range(0, len(samples), ch):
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
    audio_dur_ms: int | None = None,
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

    if audio_dur_ms is not None and audio_dur_ms > 0 and out:
        for cue in out:
            if cue.end_ms > audio_dur_ms:
                cue.end_ms = audio_dur_ms
            if cue.start_ms >= cue.end_ms:
                cue.start_ms = max(0, cue.end_ms - min(300, audio_dur_ms))
        if out[-1].end_ms > audio_dur_ms:
            out[-1].end_ms = audio_dur_ms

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


def cmd_align(args: argparse.Namespace) -> int:
    target = pathlib.Path(args.target)
    tsv = pathlib.Path(args.tsv) if args.tsv else None
    media = pathlib.Path(args.media) if args.media else None

    srt_files = [target] if target.is_file() else sorted(target.rglob("*.srt"))
    if not srt_files:
        print(f"No .srt files found at: {target}")
        return 1

    tsv_durations = load_tsv_durations(tsv) if tsv and tsv.exists() else {}

    with tempfile.TemporaryDirectory() as tmp:
        tmp_dir = pathlib.Path(tmp)
        for srt_path in srt_files:
            cues = load_srt(srt_path)
            if not cues:
                print(f"skip (empty/invalid): {srt_path}")
                continue

            segments: list[tuple[int, int]] = []
            audio_dur_ms: int | None = None
            media_file = find_media_for_srt(srt_path, media)
            if media_file is not None:
                wav_path = extract_wav_16k(media_file, tmp_dir)
                if wav_path is not None:
                    decoded_ms = wav_duration_ms(wav_path)
                    if decoded_ms > 0:
                        audio_dur_ms = decoded_ms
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
                audio_dur_ms=audio_dur_ms,
            )
            if not args.dry_run:
                save_srt(srt_path, aligned)
            print(
                f"{'[dry-run] ' if args.dry_run else ''}aligned {srt_path.name}: "
                f"{len(aligned)} cues (snapped={snapped}, media={'yes' if media_file else 'no'})"
            )
    return 0


_SENT_SPLIT_RE = re.compile(r"(?<=[.!?…])\s+")
_CLAUSE_SPLIT_RE = re.compile(r"(?<=[,;—–:])\s+")


def split_text_into_chunks(text: str, max_chars: int = 90) -> list[str]:
    """Split a long monologue into readable screen-sized subtitle chunks."""
    clean = re.sub(r"\s+", " ", text).strip()
    if not clean:
        return []
    if len(clean) <= max_chars:
        return [clean]

    raw_parts = [p.strip() for p in _SENT_SPLIT_RE.split(clean) if p.strip()]
    parts: list[str] = []
    for p in raw_parts:
        if len(p) <= max_chars:
            parts.append(p)
        else:
            clauses = [c.strip() for c in _CLAUSE_SPLIT_RE.split(p) if c.strip()]
            buf = ""
            for c in clauses:
                cand = f"{buf} {c}".strip() if buf else c
                if len(cand) <= max_chars:
                    buf = cand
                else:
                    if buf:
                        parts.append(buf)
                    if len(c) <= max_chars:
                        buf = c
                    else:
                        words = c.split()
                        wbuf = ""
                        for w in words:
                            wcand = f"{wbuf} {w}".strip() if wbuf else w
                            if len(wcand) <= max_chars or not wbuf:
                                wbuf = wcand
                            else:
                                parts.append(wbuf)
                                wbuf = w
                        buf = wbuf
            if buf:
                parts.append(buf)

    merged: list[str] = []
    for p in parts:
        if merged and len(merged[-1]) < 20 and len(merged[-1]) + 1 + len(p) <= max_chars:
            merged[-1] = f"{merged[-1]} {p}"
        else:
            merged.append(p)
    return merged


def align_chunks_to_audio(
    chunks: list[str],
    dur_ms: int,
    segments: list[tuple[int, int]],
    speaker: str = "",
    gap_ms: int = 60,
    max_cue_ms: int = 8000,
) -> list[Cue]:
    """Align text chunks to real VAD speech segments (or active span proportional fallback)."""
    if not chunks or dur_ms <= 0:
        return []
    work = list(chunks)
    prefix = f"{speaker}: " if speaker and speaker.upper() != "CC" else ""

    def _line_for(i: int, chunk: str, s_ms: int, prev_end: int | None) -> str:
        if not prefix:
            return chunk
        if i == 0 or (prev_end is not None and (s_ms - prev_end) > 3000):
            return f"{prefix}{chunk}"
        return chunk

    def _build(items: list[str]) -> list[Cue]:
        n = len(items)
        if segments and len(segments) >= n:
            total_w = sum(max(1, len(c)) for c in items)
            cum = 0
            out: list[Cue] = []
            seg_start = 0
            for i, chunk in enumerate(items):
                cum += max(1, len(chunk))
                if i == n - 1:
                    seg_end = len(segments)
                else:
                    target_idx = int(round(cum / total_w * len(segments)))
                    min_end = seg_start + 1
                    max_end = len(segments) - (n - 1 - i)
                    seg_end = max(min_end, min(max_end, target_idx))
                s_ms = segments[seg_start][0]
                e_ms = min(dur_ms, segments[seg_end - 1][1])
                if out and s_ms < out[-1].end_ms + gap_ms:
                    s_ms = min(dur_ms - 100, out[-1].end_ms + gap_ms)
                if e_ms <= s_ms:
                    e_ms = min(dur_ms, s_ms + 500)
                prev_end = out[-1].end_ms if out else None
                out.append(Cue(s_ms, e_ms, [_line_for(i, chunk, s_ms, prev_end)]))
                seg_start = seg_end
            return out

        span_start = segments[0][0] if segments else 0
        span_end = min(dur_ms, segments[-1][1]) if segments else dur_ms
        if span_end - span_start < n * 250:
            span_start, span_end = 0, dur_ms

        total_span = max(n * 250, span_end - span_start - gap_ms * (n - 1))
        total_w = sum(max(1, len(c)) for c in items)
        cursor = span_start
        out = []
        for i, chunk in enumerate(items):
            share = max(200, int(round(total_span * (max(1, len(chunk)) / total_w))))
            end_ms = span_end if i == n - 1 else min(span_end, cursor + share)
            if end_ms <= cursor:
                end_ms = min(dur_ms, cursor + 300)
            prev_end = out[-1].end_ms if out else None
            out.append(Cue(cursor, end_ms, [_line_for(i, chunk, cursor, prev_end)]))
            cursor = min(dur_ms, end_ms + gap_ms)
        return out

    cues = _build(work)
    if max_cue_ms > 0:
        for _ in range(3):
            next_work: list[str] = []
            changed = False
            for chunk, cue in zip(work, cues):
                if (cue.end_ms - cue.start_ms) > max_cue_ms and len(chunk) > 20:
                    sub = split_text_into_chunks(chunk, max_chars=max(20, len(chunk) // 2 + 8))
                    if len(sub) > 1:
                        next_work.extend(sub)
                        changed = True
                        continue
                next_work.append(chunk)
            if not changed:
                break
            work = next_work
            cues = _build(work)
    return cues


def _cue_filename_for_row(crc: str, sfx: str) -> str:
    crc_l = crc.strip().lower()
    if len(crc_l) == 8 and crc_l != "00000000" and all(c in "0123456789abcdef" for c in crc_l):
        return f"0x{crc_l}.srt"
    return f"{pathlib.Path(sfx).stem}.srt"


def cmd_cues(args: argparse.Namespace) -> int:
    """Auto-generate sidecar cues/*.srt for long clips using real audio VAD or WhisperX JSON."""
    import json
    import zipfile

    lang_dir = pathlib.Path(args.lang_dir)
    audio_src = pathlib.Path(args.audio_src)
    tsv_path = lang_dir / "subtitles.tsv"
    if not tsv_path.is_file():
        print(f"ERROR: {tsv_path} not found")
        return 1
    if not audio_src.exists():
        print(f"ERROR: audio source not found: {audio_src}")
        return 1

    ts_map: dict[str, list[tuple[int, int]]] = {}
    ts_arg = getattr(args, "timestamps", None)
    if ts_arg:
        ts_path = pathlib.Path(ts_arg)
        if not ts_path.is_file():
            print(f"ERROR: timestamps JSON not found: {ts_path}")
            return 1
        raw_ts = json.loads(ts_path.read_text(encoding="utf-8"))
        for k, val in raw_ts.items():
            segs = val.get("segments", []) if isinstance(val, dict) else val
            parsed = [
                (int(round(float(s["start"]) * 1000.0)), int(round(float(s["end"]) * 1000.0)))
                for s in segs
                if isinstance(s, dict) and "start" in s and "end" in s and float(s["end"]) > float(s["start"])
            ]
            if parsed:
                ts_map[k.replace("\\", "/").lower()] = parsed

    cues_dir = lang_dir / "cues"
    cues_dir.mkdir(parents=True, exist_ok=True)

    lines = tsv_path.read_text(encoding="utf-8-sig").splitlines()

    is_zip = audio_src.is_file() and zipfile.is_zipfile(audio_src)
    zip_index: dict[str, str] = {}
    dir_index: dict[str, pathlib.Path] = {}
    zf_ctx = zipfile.ZipFile(audio_src, "r") if is_zip else None
    try:
        if zf_ctx is not None:
            for name in zf_ctx.namelist():
                if name.endswith("/"):
                    continue
                norm = name.replace("\\", "/").lower()
                zip_index[norm] = name
                zip_index.setdefault(pathlib.Path(norm).name, name)
        else:
            for p in audio_src.rglob("*"):
                if p.is_file():
                    norm = p.relative_to(audio_src).as_posix().lower()
                    dir_index[norm] = p
                    dir_index.setdefault(p.name.lower(), p)

        created = 0
        skipped = 0
        missing_audio = 0

        for raw in lines[1:]:
            if not raw.strip():
                continue
            cols = raw.split("\t")
            if len(cols) < 8:
                continue
            crc = cols[0].strip()
            sfx = cols[2].strip()
            speaker = cols[3].strip()
            if speaker.upper() == "CC":
                continue
            try:
                dur = float(cols[4])
            except ValueError:
                continue
            if dur < args.min_dur:
                continue

            out_srt = cues_dir / _cue_filename_for_row(crc, sfx)
            if out_srt.exists() and not args.overwrite:
                skipped += 1
                continue

            text = cols[7].strip() or cols[6].strip()
            chunks = split_text_into_chunks(text, max_chars=args.max_chars)
            if len(chunks) <= 1:
                skipped += 1
                continue

            key = sfx.replace("\\", "/").lower()
            dur_ms = int(round(dur * 1000.0))
            segments: list[tuple[int, int]] = ts_map.get(key, [])
            name_key = pathlib.Path(key).name
            raw_bytes: bytes | None = None
            ext = pathlib.Path(key).suffix.lower() or ".wav"
            if zf_ctx is not None:
                entry = zip_index.get(key) or zip_index.get(name_key)
                if entry:
                    raw_bytes = zf_ctx.read(entry)
            else:
                fp = dir_index.get(key) or dir_index.get(name_key)
                if fp:
                    raw_bytes = fp.read_bytes()

            if raw_bytes:
                with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
                    tmp_wav = pathlib.Path(tf.name)
                try:
                    decoded_ms = _decode_bytes_to_wav_16k(raw_bytes, ext, tmp_wav)
                    if decoded_ms is not None and decoded_ms > 0:
                        dur_ms = decoded_ms
                        if not segments:
                            segments = detect_speech_segments(tmp_wav)
                finally:
                    tmp_wav.unlink(missing_ok=True)
            elif not segments:
                missing_audio += 1

            max_cue_ms = int(round(getattr(args, "max_cue_sec", 8.0) * 1000.0))
            cues = align_chunks_to_audio(chunks, dur_ms, segments, speaker=speaker, gap_ms=args.gap_ms, max_cue_ms=max_cue_ms)
            if cues:
                save_srt(out_srt, cues)
                created += 1
    finally:
        if zf_ctx is not None:
            zf_ctx.close()

    print(f"Auto-cues done -> {cues_dir}: created={created}, skipped={skipped}, missing_audio={missing_audio}")
    return 0
