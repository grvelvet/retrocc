#!/usr/bin/env python3
"""All-in-one RetroCC modding tool for subtitles, audio, cutscenes, and releases.

Commands:
  probe <exe_or_dir>            Inspect game PE imports, render/audio APIs, archives, and movies
  init <out_dir>                Create starter speakers.tsv, subtitles.tsv, ui.tsv, docs.tsv
  build <audio_src> <out_dir>   Scan audio folder or .zip/.crf/.pk3, run Whisper/ASR, build/merge TSVs
  align <srt_or_dir>            Shift, normalize (CPS/TSV), and VAD-snap cutscene .srt timings
  fingerprint <src> [--out]     Compute 64-bit audio fingerprints (WAV/OGG/MP3/FLAC/.crf/.zip)
  check <dir_or_tsv> [--fix]    Validate TSV pack (and optionally clean BOM/CRLF/blank lines/spaces)
  package --game-dir ...        Package a distributable RetroCC release .zip
  tui                           Launch interactive TUI menu (default when run with no arguments)
"""

from __future__ import annotations

import argparse
import io
import json
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys
import sysconfig
import tempfile
import urllib.request
import uuid
import wave
import zipfile
import zlib
from collections.abc import Callable
from pathlib import Path

TOOLS_DIR = Path(__file__).resolve().parent
if str(TOOLS_DIR) not in sys.path:
    sys.path.insert(0, str(TOOLS_DIR))

from lib.audio_fp import cmd_fingerprint, compute_audio_fingerprint, decode_audio_bytes  # noqa: E402
from lib.packager import cmd_package  # noqa: E402
from lib.pe_probe import cmd_probe, is_zip_archive  # noqa: E402
from lib.srt_align import cmd_align, cmd_cues  # noqa: E402
from lib.tsv_validate import fix_dialogue_priorities, sync_cues_to_tsv, validate as validate_subtitles  # noqa: E402
from lib.tui import run_tui  # noqa: E402

AUDIO_EXTS = {".wav", ".ogg", ".mp3", ".flac", ".wma", ".aiff", ".voc"}

SUBTITLES_HEADER = "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint"
SPEAKERS_HEADER = "speaker_id\tdisplay_label\tcolor_hex"
UI_HEADER = "key\tlocalized_text"
DOCS_HEADER = "doc_id\tkind\ttitle\ttext"

HALLUCINATIONS = {
    "", ".", "..", "...", "you", "you.", "thank you", "thank you.",
    "thanks for watching", "thanks for watching.", "bye", "bye.",
    "subtitles by", "amara.org",
    "спасибо", "спасибо.", "пока", "пока.",
}

HALLUCINATION_SUBSTRINGS = (
    "thank you for watching",
    "thanks for watching",
    "please subscribe",
    "subscribe to my channel",
    "subtitles by",
    "amara.org",
    "see you in the next",
    "субтитры сделал",
    "субтитры создавал",
    "субтитры подготовил",
    "спасибо за просмотр",
    "подписывайтесь на канал",
    "продолжение следует",
    "редактор субтитров",
)


def add_nvidia_dll_dirs() -> None:
    for sp in (sysconfig.get_path("purelib"), sysconfig.get_path("platlib")):
        if not sp:
            continue
        for sub in ("nvidia/cublas/bin", "nvidia/cudnn/bin"):
            p = Path(sp) / sub
            if p.is_dir():
                if hasattr(os, "add_dll_directory"):
                    os.add_dll_directory(str(p))
                os.environ["PATH"] = str(p) + os.pathsep + os.environ.get("PATH", "")


_STRETCH_RE = re.compile(r"([A-Za-zА-Яа-яЁё])\1{3,}")
_WORD_LOOP_RE = re.compile(r"\b(\w+)(\s+\1\b){3,}", re.IGNORECASE)


def clean_text_cell(text: str) -> str:
    s = " ".join(text.replace("\t", " ").replace("\r", " ").replace("\n", " ").split())
    s = _STRETCH_RE.sub(r"\1\1\1", s)
    s = _WORD_LOOP_RE.sub(lambda m: " ".join([m.group(1)] * 3), s)
    return s


def load_glossary_terms(path: Path) -> list[str]:
    terms: list[str] = []
    seen: set[str] = set()
    for raw in path.read_text(encoding="utf-8-sig").splitlines():
        s = raw.strip()
        if not s or s.startswith("#") or s.lower().startswith("source\t") or s.lower().startswith("en\t"):
            continue
        term = s.split("\t")[0].strip()
        if term and term.lower() not in seen:
            seen.add(term.lower())
            terms.append(term)
    return terms


def is_placeholder(val: str) -> bool:
    v = val.strip()
    return not v or v == "-" or v.startswith("[TODO") or (v.startswith("[") and v.endswith("]"))


def is_hallucination(text: str) -> bool:
    t = clean_text_cell(text).lower()
    if t in HALLUCINATIONS:
        return True
    if any(sub in t for sub in HALLUCINATION_SUBSTRINGS):
        return True
    if len(t) <= 1:
        return True
    return False


def pcm_to_s16_16k(pcm: bytes, sr: int, channels: int, bps: int) -> bytes:
    if not pcm or sr <= 0 or channels <= 0 or bps not in (8, 16):
        return b""
    if sr == 16000 and channels == 1 and bps == 16:
        return pcm
    try:
        import av  # type: ignore
        import numpy as np  # type: ignore

        dtype = np.int16 if bps == 16 else np.uint8
        arr = np.frombuffer(pcm, dtype=dtype)
        frames = len(arr) // channels
        if frames == 0:
            return b""
        # PyAV packed audio expects shape (1, samples * channels)
        packed = arr[: frames * channels].reshape(1, frames * channels)
        layout = "mono" if channels == 1 else ("stereo" if channels == 2 else f"{channels}c")
        frame = av.AudioFrame.from_ndarray(packed, format="s16" if bps == 16 else "u8", layout=layout)
        frame.sample_rate = sr
        resampler = av.AudioResampler(format="s16", layout="mono", rate=16000)
        chunks = [bytes(rf.planes[0]) for rf in resampler.resample(frame)]
        chunks.extend(bytes(rf.planes[0]) for rf in resampler.resample(None))
        return b"".join(chunks)
    except Exception:
        pass

    try:
        import numpy as np  # type: ignore

        if bps == 16:
            arr = np.frombuffer(pcm, dtype=np.int16).astype(np.float32) / 32768.0
        else:
            arr = (np.frombuffer(pcm, dtype=np.uint8).astype(np.float32) - 128.0) / 128.0
        if channels > 1:
            frames = len(arr) // channels
            arr = arr[: frames * channels].reshape(frames, channels).mean(axis=1)
        if len(arr) == 0:
            return b""
        if sr != 16000:
            new_len = max(1, int(round(len(arr) * 16000.0 / float(sr))))
            x_old = np.linspace(0.0, 1.0, len(arr), endpoint=False)
            x_new = np.linspace(0.0, 1.0, new_len, endpoint=False)
            arr = np.interp(x_new, x_old, arr)
        return np.clip(arr * 32767.0, -32768.0, 32767.0).astype(np.int16).tobytes()
    except ImportError:
        frame_bytes = channels * (bps // 8)
        total = len(pcm) // frame_bytes
        if total == 0:
            return b""
        if bps == 16:
            raw_s = struct.unpack_from(f"<{total * channels}h", pcm, 0)
            mono = [sum(raw_s[i * channels + c] for c in range(channels)) / float(channels) for i in range(total)]
        else:
            mono = [sum((pcm[i * channels + c] - 128) * 256.0 for c in range(channels)) / float(channels) for i in range(total)]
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


def pcm_to_float16k(pcm: bytes, sr: int, channels: int, bps: int):
    import numpy as np  # type: ignore

    s16 = pcm_to_s16_16k(pcm, sr, channels, bps)
    return np.frombuffer(s16, dtype=np.int16).astype(np.float32) / 32768.0


def s16_to_wav_bytes(s16_pcm: bytes, sr: int = 16000) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(sr)
        w.writeframes(s16_pcm)
    return buf.getvalue()


class ToolError(RuntimeError):
    pass


def split_cmd_tokens(cmd_tmpl: str) -> list[str]:
    if os.name == "nt":
        return [p[1:-1] if len(p) >= 2 and p[0] == p[-1] == '"' else p for p in shlex.split(cmd_tmpl, posix=False)]
    return shlex.split(cmd_tmpl, posix=True)


def transcribe_via_cmd(cmd_tmpl: str, s16_16k: bytes) -> str:
    wav_bytes = s16_to_wav_bytes(s16_16k, 16000)
    with tempfile.NamedTemporaryFile(suffix=".wav", delete=False) as tf:
        tf.write(wav_bytes)
        wav_path = tf.name
    try:
        raw_parts = split_cmd_tokens(cmd_tmpl)
        if "{wav}" in cmd_tmpl:
            parts = [p.replace("{wav}", wav_path) for p in raw_parts]
        else:
            parts = raw_parts + [wav_path]
        try:
            res = subprocess.run(parts, capture_output=True, text=True, encoding="utf-8", errors="replace")
        except FileNotFoundError as exc:
            raise ToolError(f"ASR command not found: {parts[0]} ({exc})") from exc
        except OSError as exc:
            raise ToolError(f"Failed to run ASR command '{parts[0]}': {exc}") from exc
        if res.returncode != 0:
            print(f"[asr-cmd error rc={res.returncode}] {res.stderr.strip()}")
            return ""
        return res.stdout.strip()
    finally:
        try:
            os.unlink(wav_path)
        except OSError:
            pass


def transcribe_via_batch_cmd(cmd_tmpl: str, items: list[tuple[str, bytes]]) -> dict[str, str]:
    if not items:
        return {}
    with tempfile.TemporaryDirectory(prefix="retrocc_asr_batch_") as td:
        tmp_dir = Path(td)
        out_file = tmp_dir / "_asr_results.tsv"
        manifest_lines: list[str] = []
        fname_to_key: dict[str, str] = {}
        for idx, (key, s16_16k) in enumerate(items):
            fname = f"{idx:06d}.wav"
            (tmp_dir / fname).write_bytes(s16_to_wav_bytes(s16_16k, 16000))
            manifest_lines.append(f"{fname}\t{key}")
            fname_to_key[fname.lower()] = key
            fname_to_key[Path(fname).stem.lower()] = key
            fname_to_key[key.lower()] = key
        (tmp_dir / "manifest.tsv").write_text("\n".join(manifest_lines) + "\n", encoding="utf-8")

        raw_parts = split_cmd_tokens(cmd_tmpl)
        parts = [p.replace("{dir}", str(tmp_dir)).replace("{out}", str(out_file)) for p in raw_parts]
        if "{dir}" not in cmd_tmpl:
            parts.append(str(tmp_dir))
        try:
            res = subprocess.run(parts, capture_output=True, text=True, encoding="utf-8", errors="replace")
        except FileNotFoundError as exc:
            raise ToolError(f"ASR command not found: {parts[0]} ({exc})") from exc
        except OSError as exc:
            raise ToolError(f"Failed to run ASR command '{parts[0]}': {exc}") from exc
        if res.returncode != 0:
            print(f"[asr-batch-cmd error rc={res.returncode}] {res.stderr.strip()}")
            return {}
        raw_out = out_file.read_text(encoding="utf-8-sig") if out_file.exists() else res.stdout
        results: dict[str, str] = {}
        for line in raw_out.splitlines():
            if "\t" not in line:
                continue
            ident, txt = line.split("\t", 1)
            mapped = fname_to_key.get(ident.strip().lower())
            if mapped:
                results[mapped] = txt.strip()
        return results


def transcribe_via_url(url: str, s16_16k: bytes, lang: str, model: str, prompt: str) -> str:
    wav_bytes = s16_to_wav_bytes(s16_16k, 16000)
    boundary = f"----RetroCC{uuid.uuid4().hex}"
    fields: list[tuple[str, str]] = [("language", lang)]
    if model:
        fields.append(("model", model))
    if prompt:
        fields.append(("prompt", prompt))
    body = bytearray()
    for name, val in fields:
        body.extend(f"--{boundary}\r\nContent-Disposition: form-data; name=\"{name}\"\r\n\r\n{val}\r\n".encode("utf-8"))
    body.extend(
        f"--{boundary}\r\nContent-Disposition: form-data; name=\"file\"; filename=\"audio.wav\"\r\nContent-Type: audio/wav\r\n\r\n".encode("utf-8")
    )
    body.extend(wav_bytes)
    body.extend(f"\r\n--{boundary}--\r\n".encode("utf-8"))

    req = urllib.request.Request(
        url,
        data=bytes(body),
        headers={"Content-Type": f"multipart/form-data; boundary={boundary}"},
        method="POST",
    )
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            raw = resp.read().decode("utf-8", errors="replace").strip()
    except Exception as exc:
        print(f"[asr-url error] {exc}")
        return ""
    if raw.startswith("{"):
        try:
            obj = json.loads(raw)
            if isinstance(obj, dict):
                return str(obj.get("text", "")).strip()
        except json.JSONDecodeError:
            pass
    return raw


def load_whisper(model_name: str, device_pref: str, batch_size: int = 1):
    add_nvidia_dll_dirs()
    try:
        from faster_whisper import WhisperModel  # type: ignore
    except ModuleNotFoundError as exc:
        raise ToolError(
            f"Missing Python package '{exc.name}' for built-in Whisper. "
            "Install 'pip install faster-whisper', or pass --asr none / --asr \"<external>\""
        ) from exc

    candidates = (
        [(device_pref, "float16" if device_pref == "cuda" else "int8")]
        if device_pref != "auto"
        else [("cuda", "float16"), ("cuda", "int8_float16"), ("cpu", "int8")]
    )
    last_err: Exception | None = None
    for dev, comp in candidates:
        try:
            print(f"Loading Whisper '{model_name}' on {dev} ({comp})...")
            m = WhisperModel(model_name, device=dev, compute_type=comp)
            pipe = None
            if batch_size > 1:
                try:
                    from faster_whisper import BatchedInferencePipeline  # type: ignore

                    pipe = BatchedInferencePipeline(model=m)
                except Exception:
                    pipe = None
            return m, pipe
        except Exception as exc:
            last_err = exc
    raise ToolError(f"Failed to load Whisper model '{model_name}': {last_err}")


def natural_sort_key(text: str) -> list[int | str]:
    """Sort key that orders embedded numbers numerically (A_2 before A_10)."""
    return [int(tok) if tok.isdigit() else tok.lower() for tok in re.split(r"(\d+)", text)]


def iter_audio_sources(src: Path):
    if not src.exists():
        raise ToolError(f"Audio source does not exist: {src}")
    if is_zip_archive(src):
        try:
            with zipfile.ZipFile(src, "r") as zf:
                for info in sorted(zf.infolist(), key=lambda i: natural_sort_key(i.filename)):
                    if info.is_dir():
                        continue
                    ext = Path(info.filename).suffix.lower()
                    if ext in AUDIO_EXTS:
                        yield info.filename.replace("\\", "/"), zf.read(info.filename), ext
            return
        except zipfile.BadZipFile as exc:
            raise ToolError(f"Corrupted archive '{src}': {exc}") from exc

    if src.is_dir():
        files = sorted(
            (p for p in src.rglob("*") if p.is_file() and p.suffix.lower() in AUDIO_EXTS),
            key=lambda p: natural_sort_key(p.relative_to(src).as_posix()),
        )
        for p in files:
            rel = p.relative_to(src).as_posix()
            yield rel, p.read_bytes(), p.suffix.lower()
        return

    raise ToolError(f"Audio source must be a directory or .zip/.crf/.pk3 archive: {src}")


def infer_speaker(rel_path: str, default_speaker: str) -> str:
    parts = Path(rel_path).parts
    if len(parts) >= 2:
        folder = clean_text_cell(parts[0]).replace(" ", "_")
        if folder:
            return folder
    return default_speaker


def load_existing_subtitles(path: Path) -> list[list[str]]:
    if not path.exists():
        return []
    lines = path.read_text(encoding="utf-8-sig").splitlines()
    rows: list[list[str]] = []
    for raw in lines[1:]:
        if not raw.strip():
            continue
        cols = raw.split("\t")
        while len(cols) < 9:
            cols.append("")
        rows.append(cols[:9])
    return rows


def merge_rows(existing: list[list[str]], generated: list[list[str]]) -> tuple[list[list[str]], int, int]:
    by_sfx: dict[str, int] = {}
    by_crc: dict[str, int] = {}
    merged = [list(r) for r in existing]
    for idx, cols in enumerate(merged):
        sfx = cols[2].strip().lower()
        crc = cols[0].strip().lower()
        if sfx:
            by_sfx[sfx] = idx
        if crc and crc not in ("-", "0", "00000000"):
            by_crc[crc] = idx

    added = 0
    updated = 0
    for gen in generated:
        sfx = gen[2].strip().lower()
        crc = gen[0].strip().lower()
        idx = by_sfx.get(sfx) if sfx else None
        if idx is None and crc and crc not in ("-", "0", "00000000"):
            idx = by_crc.get(crc)

        if idx is None:
            new_idx = len(merged)
            merged.append(list(gen))
            if sfx:
                by_sfx[sfx] = new_idx
            if crc and crc not in ("-", "0", "00000000"):
                by_crc[crc] = new_idx
            added += 1
            continue

        cur = merged[idx]
        changed = False
        for tech_col in (0, 4, 8):  # crc32_u8, duration_sec, fingerprint
            if gen[tech_col] and cur[tech_col] != gen[tech_col]:
                cur[tech_col] = gen[tech_col]
                changed = True
        if is_placeholder(cur[3]) and not is_placeholder(gen[3]):
            cur[3] = gen[3]
            changed = True
        if is_placeholder(cur[6]) and not is_placeholder(gen[6]):
            cur[6] = gen[6]
            changed = True
        if is_placeholder(cur[7]) and not is_placeholder(gen[7]):
            cur[7] = gen[7]
            changed = True
        if changed:
            updated += 1

    return merged, added, updated


def ensure_speakers(path: Path, speakers: set[str]) -> None:
    existing_ids: set[str] = {"CC"}
    lines: list[str] = []
    if path.exists():
        lines = path.read_text(encoding="utf-8-sig").splitlines()
        for raw in lines[1:]:
            if raw.strip() and not raw.startswith("#"):
                existing_ids.add(raw.split("\t")[0].strip())
    else:
        lines = [SPEAKERS_HEADER]

    added = 0
    for sp in sorted(speakers):
        if sp not in existing_ids:
            lines.append(f"{sp}\t{sp}\t#F2EDE4")
            existing_ids.add(sp)
            added += 1
    if not path.exists() or added > 0:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def cmd_init(args: argparse.Namespace) -> int:
    out = Path(args.out_dir)
    out.mkdir(parents=True, exist_ok=True)
    templates = {
        "speakers.tsv": SPEAKERS_HEADER + "\nNPC\tVoice\t#AED6F1\n",
        "subtitles.tsv": SUBTITLES_HEADER + "\n00000000\t0\texample_line\tNPC\t2.50\t8\tSample line.\tПример реплики.\t0000000000000000\n",
        "ui.tsv": UI_HEADER + "\n",
        "docs.tsv": DOCS_HEADER + "\n",
    }
    for name, body in templates.items():
        p = out / name
        if p.exists():
            print(f"[skip] {p} already exists")
        else:
            p.write_text(body, encoding="utf-8")
            print(f"[ok] created {p}")
    return 0


def count_audio_sources(src: Path) -> int:
    if is_zip_archive(src):
        try:
            with zipfile.ZipFile(src, "r") as zf:
                return sum(
                    1 for info in zf.infolist()
                    if not info.is_dir() and Path(info.filename).suffix.lower() in AUDIO_EXTS
                )
        except zipfile.BadZipFile as exc:
            raise ToolError(f"Corrupted archive '{src}': {exc}") from exc
    if src.is_dir():
        return sum(1 for p in src.rglob("*") if p.is_file() and p.suffix.lower() in AUDIO_EXTS)
    return 0


def cmd_build(args: argparse.Namespace, on_progress: Callable[[int, int, int, int, str], None] | None = None) -> int:
    src = Path(args.audio_src)
    out = Path(args.out_dir)
    out.mkdir(parents=True, exist_ok=True)

    sub_path = out / "subtitles.tsv"
    spk_path = out / "speakers.tsv"
    glossary_arg = getattr(args, "glossary", None)
    if glossary_arg:
        gp = Path(glossary_arg)
        if gp.is_file():
            terms = load_glossary_terms(gp)
            if terms:
                existing_p = (args.prompt or "").strip()
                add_terms = ", ".join(t for t in terms if t.lower() not in existing_p.lower())
                if add_terms:
                    args.prompt = f"{existing_p}, {add_terms}".strip(", ") if existing_p else add_terms
    existing = load_existing_subtitles(sub_path)
    retranscribe = getattr(args, "retranscribe", False)
    done_sfx: set[str] = set()
    done_crc: set[str] = set()
    if not retranscribe:
        for row in existing:
            if not is_placeholder(row[6]):
                if row[2].strip():
                    done_sfx.add(row[2].strip().lower())
                c = row[0].strip().lower()
                if c and c not in ("-", "0", "00000000"):
                    done_crc.add(c)

    use_external_asr = bool(args.asr_cmd or args.asr_url or args.asr_batch_cmd)
    model, batched_pipe = None, None
    whisper_loaded = False
    expected_total = count_audio_sources(src) if on_progress else 0
    generated: list[list[str]] = []
    batch_items: list[tuple[int, str, bytes]] = []
    speakers_seen: set[str] = set()
    total = 0
    decode_failed = 0
    sfx_count = 0
    skipped_existing = 0
    recognized = 0

    for rel_path, raw, ext in iter_audio_sources(src):
        total += 1
        decoded = decode_audio_bytes(raw, ext)
        if decoded is None:
            print(f"[skip] cannot decode {rel_path}")
            decode_failed += 1
            continue
        pcm, sr, ch, bps = decoded
        frame_bytes = ch * (bps // 8)
        dur = float(len(pcm) // frame_bytes) / float(sr) if (sr > 0 and frame_bytes > 0) else 0.0
        if dur <= 0.0:
            decode_failed += 1
            continue
        crc_hex = f"{zlib.crc32(pcm) & 0xFFFFFFFF:08x}"
        fp = compute_audio_fingerprint(pcm, sr, ch, bps)
        fp_hex = f"{fp:016x}"
        sfx_define = rel_path
        speaker = args.speaker or infer_speaker(rel_path, "NPC")
        priority = "1" if dur < args.min_speech_sec else "5"

        text_en = f"[TODO:{Path(rel_path).stem}]"
        if dur < args.min_speech_sec:
            speaker = "CC"
            text_en = "[SFX]"
            sfx_count += 1
        elif not retranscribe and (sfx_define.lower() in done_sfx or crc_hex in done_crc):
            skipped_existing += 1
        elif not args.no_whisper:
            if args.asr_batch_cmd:
                batch_items.append((len(generated), sfx_define, pcm_to_s16_16k(pcm, sr, ch, bps)))
            else:
                raw_text = ""
                if args.asr_cmd:
                    raw_text = transcribe_via_cmd(args.asr_cmd, pcm_to_s16_16k(pcm, sr, ch, bps))
                elif args.asr_url:
                    raw_text = transcribe_via_url(args.asr_url, pcm_to_s16_16k(pcm, sr, ch, bps), args.lang, args.model, args.prompt)
                else:
                    if not whisper_loaded:
                        model, batched_pipe = load_whisper(args.model, args.device, args.batch_size)
                        whisper_loaded = True
                    audio16k = pcm_to_float16k(pcm, sr, ch, bps)
                    if batched_pipe is not None:
                        segs, _ = batched_pipe.transcribe(
                            audio16k,
                            language=args.lang,
                            initial_prompt=args.prompt or None,
                            vad_filter=True,
                            batch_size=args.batch_size,
                        )
                    else:
                        segs, _ = model.transcribe(
                            audio16k,
                            language=args.lang,
                            initial_prompt=args.prompt or None,
                            vad_filter=True,
                            beam_size=5,
                        )
                    raw_text = " ".join(s.text.strip() for s in segs if s.text.strip())
                joined = clean_text_cell(raw_text)
                if joined and not is_hallucination(joined):
                    text_en = joined
                    recognized += 1

        if speaker != "CC":
            speakers_seen.add(speaker)
        generated.append([crc_hex, "0", sfx_define, speaker, f"{dur:.2f}", priority, text_en, text_en, fp_hex])
        if on_progress:
            on_progress(total, expected_total, recognized, sfx_count, rel_path)
        elif total % 50 == 0:
            print(f"  processed {total} files (recognized={recognized})...")

    if args.asr_batch_cmd and batch_items:
        print(f"Running batch ASR on {len(batch_items)} clips...")
        batch_out = transcribe_via_batch_cmd(args.asr_batch_cmd, [(k, b) for _, k, b in batch_items])
        for row_idx, key, _ in batch_items:
            joined = clean_text_cell(batch_out.get(key, ""))
            if joined and not is_hallucination(joined):
                generated[row_idx][6] = joined
                generated[row_idx][7] = joined
                recognized += 1

    merged, added, updated = merge_rows(existing, generated)

    if sub_path.exists():
        shutil.copy2(sub_path, sub_path.with_suffix(".tsv.bak"))
    lines = [SUBTITLES_HEADER] + ["\t".join(r) for r in merged]
    sub_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    ensure_speakers(spk_path, speakers_seen)
    if on_progress and total > 0:
        print()
    todo_count = max(0, len(generated) - sfx_count - recognized - skipped_existing)
    print(
        f"Build summary -> {sub_path}:\n"
        f"  scanned={total} | decoded={len(generated)} | decode_failed={decode_failed}\n"
        f"  recognized={recognized} | skipped_existing={skipped_existing} | sfx={sfx_count} | todo={todo_count}\n"
        f"  tsv_total={len(merged)} (added={added}, updated={updated})"
    )
    return validate_subtitles(sub_path, spk_path)


def cmd_check(args: argparse.Namespace) -> int:
    target = Path(args.dir)
    if target.is_file():
        sub_path = target
        d = target.parent
    else:
        d = target
        sub_path = d / "subtitles.tsv"
    spk_override = getattr(args, "speakers", None)
    spk_path = Path(spk_override) if spk_override else (d / "speakers.tsv")
    if not sub_path.exists():
        print(f"ERROR: {sub_path} not found", file=sys.stderr)
        return 1
    if args.fix:
        targets = (sub_path, spk_path, d / "ui.tsv", d / "docs.tsv") if target.is_dir() else (sub_path,)
        for p in targets:
            if not p.exists():
                continue
            text = p.read_text(encoding="utf-8-sig").replace("\r\n", "\n").replace("\r", "\n")
            fixed = [line.rstrip(" ") for line in text.splitlines() if line.strip()]
            p.write_text("\n".join(fixed) + "\n", encoding="utf-8")
            print(f"[fixed] {p}")
    if getattr(args, "fix_priorities", False):
        bumped = fix_dialogue_priorities(sub_path)
        print(f"[fixed] {sub_path}: bumped {bumped} dialogue priority(s) to 7")
    if getattr(args, "sync_cues", False):
        synced = sync_cues_to_tsv(sub_path, spk_path if spk_path.exists() else None)
        print(f"[fixed] {sub_path}: synced {synced} row(s) from cues/*.srt")
    glossary_path = Path(args.glossary) if getattr(args, "glossary", None) else None
    return validate_subtitles(
        sub_path,
        spk_path if spk_path.exists() else None,
        glossary_path=glossary_path,
        audio_src=getattr(args, "audio_src", None),
        max_cps=getattr(args, "max_cps", 0.0),
        long_sec=getattr(args, "long_sec", 9.5),
        strict_qa=bool(getattr(args, "strict_qa", False)),
    )


def resolve_asr_options(args: argparse.Namespace) -> None:
    asr = getattr(args, "asr", "").strip()
    if not asr:
        return
    low = asr.lower()
    if low in ("none", "off", "no"):
        args.no_whisper = True
    elif low.startswith(("http://", "https://")):
        args.asr_url = asr
    elif "{dir}" in asr:
        args.asr_batch_cmd = asr
    else:
        args.asr_cmd = asr


def main() -> int:
    ap = argparse.ArgumentParser(description="RetroCC all-in-one dictionary tool for modders.")
    sub = ap.add_subparsers(dest="cmd", required=True)

    p_init = sub.add_parser("init", help="Create starter TSV files in <out_dir>")
    p_init.add_argument("out_dir")

    p_build = sub.add_parser(
        "build",
        help="Parse audio + run Whisper/ASR -> build/merge subtitles.tsv",
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "Examples:\n"
            "  python tools/dict_tool.py build D:\\Sounds E:\\Game\\retrocc\\lang\\ru\n"
            "  python tools/dict_tool.py build D:\\Sounds E:\\Game\\retrocc\\lang\\ru --model medium --asr none\n"
            "  python tools/dict_tool.py build D:\\Sounds E:\\Game\\retrocc\\lang\\ru --asr http://127.0.0.1:8000/v1/audio/transcriptions"
        ),
    )
    p_build.add_argument("audio_src", help="Folder with audio files or .zip/.crf/.pk3 archive")
    p_build.add_argument("out_dir", help="Target lang/<lang> directory")
    p_build.add_argument("--model", default="base", help="Whisper model (tiny/base/small/medium/large-v3)")
    p_build.add_argument("--lang", default="en", help="Spoken audio language code")
    p_build.add_argument("--speaker", default="", help="Override inferred speaker_id")
    p_build.add_argument(
        "--asr",
        default="",
        help="ASR backend: 'none' (skip), http(s)://... (API), '... {dir} ...' (batch CLI), or '... {wav} ...' (CLI)",
    )

    adv = p_build.add_argument_group("advanced")
    adv.add_argument("--device", default="auto", choices=("auto", "cuda", "cpu"), help="Whisper compute device")
    adv.add_argument("--batch-size", type=int, default=1, help="Whisper batch size (>1 uses BatchedInferencePipeline)")
    adv.add_argument("--prompt", default="", help="Optional Whisper initial_prompt (character names, terms)")
    adv.add_argument("--glossary", type=Path, default=None, help="Optional glossary.tsv to append terms into initial_prompt")
    adv.add_argument("--min-speech-sec", type=float, default=0.45, help="Clips shorter than this become [SFX]")
    adv.add_argument("--retranscribe", action="store_true", help="Re-run ASR even for entries already in subtitles.tsv")

    # Backward-compatible hidden aliases
    p_build.add_argument("--asr-cmd", default="", help=argparse.SUPPRESS)
    p_build.add_argument("--asr-batch-cmd", default="", help=argparse.SUPPRESS)
    p_build.add_argument("--asr-url", default="", help=argparse.SUPPRESS)
    p_build.add_argument("--no-whisper", action="store_true", help=argparse.SUPPRESS)

    p_chk = sub.add_parser("check", help="Validate (and optionally --fix) TSV files in <dir> or a subtitles.tsv file")
    p_chk.add_argument("dir", help="Language directory or path to subtitles.tsv")
    p_chk.add_argument("--speakers", type=Path, default=None, help="Optional speakers.tsv to validate speaker IDs")
    p_chk.add_argument("--glossary", type=Path, default=None, help="Optional 2-col TSV glossary (en_term<TAB>expected_ru)")
    p_chk.add_argument("--max-cps", type=float, default=0.0, help="Warn if reading speed exceeds CPS (0 disables, default: 0)")
    p_chk.add_argument("--long-sec", type=float, default=9.5, help="Warn if clip >= N sec has no cues/*.srt (default: 9.5)")
    p_chk.add_argument("--audio-src", type=Path, default=None, help="Optional WAV folder or .zip/.pak archive to check real cue durations")
    p_chk.add_argument("--strict-qa", action="store_true", help="Exit non-zero on QA warnings as well as errors")
    p_chk.add_argument("--fix-priorities", action="store_true", help="Bump priority 3..5 -> 7 inside dialogue groups with priority >= 7")
    p_chk.add_argument("--sync-cues", action="store_true", help="Update text_ru in subtitles.tsv from sidecar cues/*.srt")
    p_chk.add_argument("--fix", action="store_true", help="Strip BOM, normalize LF, drop blank lines, trim trailing spaces")

    p_cues = sub.add_parser("cues", help="Auto-generate sidecar cues/*.srt for long clips using real audio VAD or WhisperX JSON")
    p_cues.add_argument("audio_src", help="Folder with audio files or .zip/.pak/.crf/.pk3 archive")
    p_cues.add_argument("lang_dir", help="Target lang/<lang> directory containing subtitles.tsv")
    p_cues.add_argument("--min-dur", type=float, default=9.0, help="Minimum clip duration in seconds (default: 9.0)")
    p_cues.add_argument("--max-chars", type=int, default=90, help="Target max characters per cue chunk (default: 90)")
    p_cues.add_argument("--max-cue-sec", type=float, default=8.0, help="Max duration per generated cue in seconds (default: 8.0)")
    p_cues.add_argument("--gap-ms", type=int, default=60, help="Minimum gap between cues in ms (default: 60)")
    p_cues.add_argument("--timestamps", type=Path, default=None, help="Optional WhisperX JSON with real [start,end,text] segments")
    p_cues.add_argument("--overwrite", action="store_true", help="Overwrite existing cues/*.srt files")

    p_probe = sub.add_parser("probe", help="Inspect game .exe/.dll imports, render/audio APIs, archives")
    p_probe.add_argument("target", help="Path to game .exe or game directory")

    p_align = sub.add_parser("align", help="Align, shift, normalize (CPS/TSV), and VAD-snap .srt files")
    p_align.add_argument("target", type=Path, help=".srt file or directory containing .srt files")
    p_align.add_argument("--offset-ms", type=int, default=0, help="Constant shift in ms (e.g. 500 or -300)")
    p_align.add_argument("--min-ms", type=int, default=1200, help="Minimum cue duration in ms (default: 1200)")
    p_align.add_argument("--max-ms", type=int, default=12000, help="Maximum cue duration in ms (default: 12000)")
    p_align.add_argument("--cps", type=float, default=16.0, help="Reading speed in chars/sec (0 to disable, default: 16)")
    p_align.add_argument("--gap-ms", type=int, default=60, help="Minimum gap between cues in ms (default: 60)")
    p_align.add_argument("--tsv", type=Path, default=None, help="Optional subtitles.tsv for duration lookup")
    p_align.add_argument("--media", type=Path, default=None, help="Optional video/audio file or folder for VAD snap")
    p_align.add_argument("--snap-window-ms", type=int, default=2500, help="Max speech-onset snap distance in ms (default: 2500)")
    p_align.add_argument("--dry-run", action="store_true", help="Report changes without modifying files")

    p_fp = sub.add_parser("fingerprint", help="Compute 64-bit perceptual audio fingerprints (WAV/OGG/MP3/FLAC/.crf/.zip)")
    p_fp.add_argument("input", type=Path, help="Audio file, directory, or .crf/.zip archive")
    p_fp.add_argument("--out", type=Path, default=None, help="Optional output fingerprints.tsv path")

    p_pkg = sub.add_parser("package", help="Package a distributable RetroCC release .zip")
    p_pkg.add_argument("--repo", type=Path, default=TOOLS_DIR.parent, help="Path to RetroCC repo root")
    p_pkg.add_argument("--game-dir", type=Path, required=True, help="Game directory containing retrocc/")
    p_pkg.add_argument("--game-name", type=str, required=True, help="Profile/package identifier")
    p_pkg.add_argument("--dll", type=Path, default=None, help="Path to built proxy DLL (e.g. build_x86/winmm.dll)")
    p_pkg.add_argument("--pack-version", type=str, default=None, help="Override subtitle pack version (default: retrocc/PACK_VERSION)")
    p_pkg.add_argument("--out-dir", type=Path, default=TOOLS_DIR.parent / "dist", help="Output folder for .zip")

    sub.add_parser("tui", help="Launch interactive TUI menu (also default when run with no arguments)")

    def _launch_tui() -> int:
        return run_tui(
            on_probe=cmd_probe,
            on_build=cmd_build,
            on_check=cmd_check,
            on_init=cmd_init,
            on_align=cmd_align,
            on_fingerprint=cmd_fingerprint,
            on_package=cmd_package,
            on_resolve_asr=resolve_asr_options,
            repo_root=TOOLS_DIR.parent,
            error_cls=ToolError,
        )

    if len(sys.argv) == 1:
        return _launch_tui()

    args = ap.parse_args()
    try:
        if args.cmd == "tui":
            return _launch_tui()
        if args.cmd == "init":
            return cmd_init(args)
        if args.cmd == "build":
            resolve_asr_options(args)
            return cmd_build(args)
        if args.cmd == "probe":
            return cmd_probe(args)
        if args.cmd == "align":
            return cmd_align(args)
        if args.cmd == "cues":
            return cmd_cues(args)
        if args.cmd == "fingerprint":
            return cmd_fingerprint(args)
        if args.cmd == "package":
            return cmd_package(args)
        return cmd_check(args)
    except ToolError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
