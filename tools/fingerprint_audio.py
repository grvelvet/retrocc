#!/usr/bin/env python3
"""Generate RetroCC 64-bit perceptual audio fingerprints for WAV/OGG/MP3/CRF files.

Matches core/src/fingerprint.cpp bit-for-bit on raw PCM.
Supports WAV natively (stdlib wave) and OGG/MP3/FLAC/etc. via PyAV (`av`) if installed.
"""

from __future__ import annotations

import argparse
import math
import struct
import sys
import wave
import zipfile
from pathlib import Path

TARGET_RATE = 8000
NUM_FRAMES = 16
BAND_FREQS = (250.0, 500.0, 1000.0, 1800.0, 3000.0)


def goertzel_power(frame: list[float], freq_hz: float) -> float:
    n = len(frame)
    if n < 4:
        return 0.0
    omega = 2.0 * math.pi * freq_hz / float(TARGET_RATE)
    coeff = 2.0 * math.cos(omega)
    denom = float(n - 1)
    s1 = 0.0
    s2 = 0.0
    for i, x in enumerate(frame):
        w = 0.5 * (1.0 - math.cos(2.0 * math.pi * float(i) / denom))
        s0 = x * w + coeff * s1 - s2
        s2 = s1
        s1 = s0
    return max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2)


def compute_audio_fingerprint(pcm: bytes, sample_rate: int, channels: int, bits_per_sample: int) -> int:
    if not pcm or sample_rate < 4000 or sample_rate > 192000 or channels <= 0 or channels > 8 or bits_per_sample not in (8, 16):
        return 0
    bytes_per_sample = bits_per_sample // 8
    frame_bytes = channels * bytes_per_sample
    total_frames = len(pcm) // frame_bytes
    if total_frames == 0:
        return 0

    scan_frames = min(total_frames, sample_rate * 4)
    mono: list[float] = [0.0] * scan_frames
    peak = 0.0

    if bits_per_sample == 16:
        samples = struct.unpack_from(f"<{scan_frames * channels}h", pcm, 0)
        for i in range(scan_frames):
            s = sum(samples[i * channels + c] for c in range(channels)) / (32768.0 * channels)
            mono[i] = s
            a = abs(s)
            if a > peak:
                peak = a
    else:
        for i in range(scan_frames):
            base = i * channels
            s = sum((pcm[base + c] - 128) / 128.0 for c in range(channels)) / channels
            mono[i] = s
            a = abs(s)
            if a > peak:
                peak = a

    if peak < 1e-4:
        return 0

    lead_thresh = peak * 0.05
    start_idx = 0
    while start_idx < scan_frames and abs(mono[start_idx]) < lead_thresh:
        start_idx += 1
    if start_idx >= scan_frames:
        return 0

    trail_thresh = peak * 0.02
    end_idx = scan_frames
    while end_idx > start_idx + 1 and abs(mono[end_idx - 1]) < trail_thresh:
        end_idx -= 1

    active_in = end_idx - start_idx
    active_ms_approx = (active_in * 1000.0) / float(sample_rate)

    step = float(sample_rate) / float(TARGET_RATE)
    out_len = min(TARGET_RATE, int(active_in / step))
    if out_len < 64:
        return 0

    inv_peak = 1.0 / peak
    resampled = [0.0] * out_len
    for i in range(out_len):
        src = i * step
        idx = start_idx + int(src)
        frac = src - math.floor(src)
        a = mono[min(idx, scan_frames - 1)]
        b = mono[min(idx + 1, scan_frames - 1)]
        resampled[i] = (a + (b - a) * frac) * inv_peak

    frame_len = min(256, out_len)
    span_avail = out_len - frame_len
    hop = max(1, span_avail // (NUM_FRAMES - 1)) if span_avail > 0 else 0

    energies: list[list[float]] = []
    band_totals = [0.0] * len(BAND_FREQS)
    for t in range(NUM_FRAMES):
        off = min(t * hop, span_avail)
        frame = resampled[off : off + frame_len]
        row = []
        for b_idx, freq in enumerate(BAND_FREQS):
            e = goertzel_power(frame, freq)
            row.append(e)
            band_totals[b_idx] += e
        energies.append(row)

    fp = 0
    bit = 0
    for t in range(1, NUM_FRAMES):
        for b_idx in range(len(BAND_FREQS) - 1):
            d_cur = energies[t][b_idx] - energies[t][b_idx + 1]
            d_prev = energies[t - 1][b_idx] - energies[t - 1][b_idx + 1]
            if d_cur > d_prev:
                fp |= 1 << bit
            bit += 1

    half = out_len // 2
    rms1 = sum(x * x for x in resampled[:half])
    rms2 = sum(x * x for x in resampled[half:])
    if active_ms_approx >= 250.0:
        fp |= 1 << 60
    if active_ms_approx >= 600.0:
        fp |= 1 << 61
    if rms2 > rms1:
        fp |= 1 << 62
    if (band_totals[3] + band_totals[4]) > (band_totals[0] + band_totals[1]):
        fp |= 1 << 63

    return fp if fp != 0 else 1


def decode_audio_bytes(raw: bytes, ext: str) -> tuple[bytes, int, int, int] | None:
    if ext.lower() == ".wav":
        import io
        try:
            with wave.open(io.BytesIO(raw), "rb") as w:
                ch = w.getnchannels()
                bps = w.getsampwidth() * 8
                sr = w.getframerate()
                pcm = w.readframes(w.getnframes())
                if bps in (8, 16):
                    return pcm, sr, ch, bps
        except wave.Error:
            pass
    try:
        import av  # type: ignore
        import io
        container = av.open(io.BytesIO(raw))
        stream = next((s for s in container.streams if s.type == "audio"), None)
        if stream is None:
            return None
        resampler = av.AudioResampler(format="s16", layout="mono", rate=stream.rate or 22050)
        chunks: list[bytes] = []
        sr = stream.rate or 22050
        for frame in container.decode(stream):
            for rf in resampler.resample(frame):
                chunks.append(bytes(rf.planes[0]))
        return b"".join(chunks), sr, 1, 16
    except Exception:
        return None


def main() -> int:
    ap = argparse.ArgumentParser(description="Compute RetroCC 64-bit audio fingerprints")
    ap.add_argument("input", type=Path, help="Audio file, directory, or .crf/.zip archive")
    ap.add_argument("--out", type=Path, default=None, help="Optional output fingerprints.tsv path")
    args = ap.parse_args()

    entries: list[tuple[str, int]] = []
    if args.input.is_file() and args.input.suffix.lower() in (".crf", ".zip"):
        with zipfile.ZipFile(args.input) as z:
            for name in sorted(z.namelist()):
                p = Path(name)
                if p.suffix.lower() in (".wav", ".ogg", ".mp3", ".flac"):
                    dec = decode_audio_bytes(z.read(name), p.suffix)
                    if dec:
                        fp = compute_audio_fingerprint(*dec)
                        if fp:
                            entries.append((str(p.with_suffix("")).replace("\\", "/"), fp))
    elif args.input.is_dir():
        for p in sorted(args.input.rglob("*")):
            if p.is_file() and p.suffix.lower() in (".wav", ".ogg", ".mp3", ".flac"):
                dec = decode_audio_bytes(p.read_bytes(), p.suffix)
                if dec:
                    fp = compute_audio_fingerprint(*dec)
                    if fp:
                        rel = p.relative_to(args.input).with_suffix("")
                        entries.append((str(rel).replace("\\", "/"), fp))
    elif args.input.is_file():
        dec = decode_audio_bytes(args.input.read_bytes(), args.input.suffix)
        if not dec:
            print(f"ERROR: Cannot decode {args.input}", file=sys.stderr)
            return 1
        fp = compute_audio_fingerprint(*dec)
        print(f"{args.input.stem}\t{fp:016x}")
        return 0
    else:
        print(f"ERROR: Not found: {args.input}", file=sys.stderr)
        return 1

    if args.out:
        lines = ["sfx_define\tfingerprint"] + [f"{k}\t{fp:016x}" for k, fp in entries]
        args.out.write_text("\n".join(lines) + "\n", encoding="utf-8")
        print(f"Wrote {len(entries)} fingerprints to {args.out}")
    else:
        for k, fp in entries[:20]:
            print(f"{k}\t{fp:016x}")
        if len(entries) > 20:
            print(f"... ({len(entries)} total)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
