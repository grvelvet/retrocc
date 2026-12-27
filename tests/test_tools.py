#!/usr/bin/env python3
"""Unit tests for RetroCC Python modding tools (stdlib unittest only)."""

from __future__ import annotations

import argparse
import io
import math
import struct
import sys
import tempfile
import unittest
import wave
import zipfile
from contextlib import redirect_stdout
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOOLS = ROOT / "tools"
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

import check_isolation  # noqa: E402
import dict_tool  # noqa: E402
from lib import audio_fp, packager, pe_probe, srt_align, tsv_validate  # noqa: E402


def make_sine_wav_bytes(freq_hz: float = 440.0, rate: int = 16000, duration_s: float = 0.5) -> bytes:
    n = int(rate * duration_s)
    pcm = b"".join(struct.pack("<h", int(16000 * math.sin(2.0 * math.pi * freq_hz * i / rate))) for i in range(n))
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)
    return buf.getvalue()


class TestDictToolHelpers(unittest.TestCase):
    def test_hallucination_filter_en_ru(self) -> None:
        self.assertTrue(dict_tool.is_hallucination(""))
        self.assertTrue(dict_tool.is_hallucination("a"))
        self.assertTrue(dict_tool.is_hallucination("Thanks for watching!"))
        self.assertTrue(dict_tool.is_hallucination("Please subscribe to my channel"))
        self.assertTrue(dict_tool.is_hallucination("Субтитры сделал DimaTorzok"))
        self.assertTrue(dict_tool.is_hallucination("Спасибо за просмотр!"))
        self.assertFalse(dict_tool.is_hallucination("Watch your step."))
        self.assertFalse(dict_tool.is_hallucination("Смотри под ноги."))

    def test_natural_sort_key(self) -> None:
        names = ["A_1.wav", "A_10.wav", "A_2.wav", "A_11.wav"]
        self.assertEqual(sorted(names, key=dict_tool.natural_sort_key), ["A_1.wav", "A_2.wav", "A_10.wav", "A_11.wav"])

    def test_clean_text_cell_clamps_screams_and_loops(self) -> None:
        self.assertEqual(dict_tool.clean_text_cell("NOOOOOOO!"), "NOOO!")
        self.assertEqual(dict_tool.clean_text_cell("heh heh heh heh heh heh"), "heh heh heh")
        self.assertEqual(dict_tool.clean_text_cell("Keep   moving."), "Keep moving.")


class TestAudioFp(unittest.TestCase):
    def test_silence_returns_zero(self) -> None:
        self.assertEqual(audio_fp.compute_audio_fingerprint(b"\x00" * 32000, 16000, 1, 16), 0)

    def test_sine_is_deterministic(self) -> None:
        wav = make_sine_wav_bytes(440.0)
        dec = audio_fp.decode_audio_bytes(wav, ".wav")
        self.assertIsNotNone(dec)
        fp1 = audio_fp.compute_audio_fingerprint(*dec)
        fp2 = audio_fp.compute_audio_fingerprint(*dec)
        self.assertNotEqual(fp1, 0)
        self.assertEqual(fp1, fp2)


class TestTsvValidate(unittest.TestCase):
    def test_valid_and_invalid_tsv(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            spk = d / "speakers.tsv"
            spk.write_text("speaker_id\tdisplay_label\tcolor_hex\nHero\tHero\t#F2EDE4\n", encoding="utf-8")

            good = d / "good.tsv"
            good.write_text(
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint\n"
                "1234abcd\t1\tVO_1\tHero\t1.50\t8\tHello.\tПривет.\t0123456789abcdef\n"
                "0\t-\tSFX_1\tCC\t0.80\t1\t\t[Door]\t-\n",
                encoding="utf-8",
            )
            with redirect_stdout(io.StringIO()):
                self.assertEqual(tsv_validate.validate(good, spk), 0)

            bad = d / "bad.tsv"
            bad.write_text(
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\n"
                "NOTHEX!!\t1\tVO_1\tGhost\t-1\tabc\tHi\t\n",
                encoding="utf-8",
            )
            with redirect_stdout(io.StringIO()):
                self.assertEqual(tsv_validate.validate(bad, spk), 1)

    def test_qa_warnings_and_strict_mode(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            spk = d / "speakers.tsv"
            spk.write_text("speaker_id\tdisplay_label\tcolor_hex\nMerc\tMerc\t#F2EDE4\n", encoding="utf-8")
            glossary = d / "glossary.tsv"
            glossary.write_text("source\ttarget\ntrigens\tтрайген\n", encoding="utf-8")
            tsv = d / "subtitles.tsv"
            tsv.write_text(
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint\n"
                "1234abcd\t0\tgrp_A_1.wav\tMerc\t12.00\t4\tWatch out for trigens!\tТы видишь тритонов?\t0123456789abcdef\n"
                "2234abcd\t0\tgrp_A_2.wav\tMerc\t1.00\t4\tWhat?\tВы уверены, что это правда?\t0123456789abcdef\n"
                "3234abcd\t0\tgrp_A_3.wav\tMerc\t1.00\t4\tHi\t[TODO:grp_A_3]\t0123456789abcdef\n",
                encoding="utf-8",
            )
            buf = io.StringIO()
            with redirect_stdout(buf):
                self.assertEqual(tsv_validate.validate(tsv, spk, glossary_path=glossary, strict_qa=False), 0)
            out = buf.getvalue()
            self.assertIn("long clip", out)
            self.assertIn("glossary mismatch", out)
            self.assertIn("high reading speed", out)
            self.assertIn("placeholder", out)
            self.assertIn("mixed informal/formal", out)

            with redirect_stdout(io.StringIO()):
                self.assertEqual(tsv_validate.validate(tsv, spk, glossary_path=glossary, strict_qa=True), 1)

            (d / "cues").mkdir()
            (d / "cues" / "grp_A_1.srt").write_text("1\n00:00:00,000 --> 00:00:11,500\nLine\n", encoding="utf-8")
            buf2 = io.StringIO()
            with redirect_stdout(buf2):
                tsv_validate.validate(tsv, spk, glossary_path=glossary)
            self.assertNotIn("long clip", buf2.getvalue())

            # Detect cues/*.srt ending past audio duration and dialogue focus priority risk
            tsv2 = d / "focus_and_cue.tsv"
            tsv2.write_text(
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint\n"
                "1234abcd\t0\tdlg_A_1.wav\tMerc\t5.00\t8\tOrder!\tПриказ!\t0123456789abcdef\n"
                "2234abcd\t0\tdlg_A_2.wav\tMerc\t1.00\t4\tYes, sir.\tДа, сэр.\t0123456789abcdef\n",
                encoding="utf-8",
            )
            (d / "cues" / "dlg_A_1.srt").write_text("1\n00:00:00,000 --> 00:00:07,500\nJack: Приказ! — Doyle: Понял.\n", encoding="utf-8")
            buf3 = io.StringIO()
            with redirect_stdout(buf3):
                tsv_validate.validate(tsv2, spk)
            out3 = buf3.getvalue()
            self.assertIn("ends at 7.50s", out3)
            self.assertIn("may be blocked by dialogue focus", out3)
            self.assertIn("inline speaker switch", out3)

            self.assertEqual(tsv_validate.fix_dialogue_priorities(tsv2), 1)
            buf4 = io.StringIO()
            with redirect_stdout(buf4):
                tsv_validate.validate(tsv2, spk)
            self.assertNotIn("may be blocked by dialogue focus", buf4.getvalue())
            self.assertIn("text_ru differs from cues", out3)

            # 0x<crc32>.srt must take precedence over legacy <stem>.srt and sync cleanly into text_ru
            (d / "cues" / "0x1234abcd.srt").write_text(
                "1\n00:00:00,000 --> 00:00:04,500\nMerc: Новый текст.\n", encoding="utf-8"
            )
            self.assertEqual(tsv_validate.sync_cues_to_tsv(tsv2, spk), 1)
            buf5 = io.StringIO()
            with redirect_stdout(buf5):
                tsv_validate.validate(tsv2, spk)
            out5 = buf5.getvalue()
            self.assertNotIn("text_ru differs from cues", out5)
            self.assertNotIn("inline speaker switch", out5)
            self.assertIn("Новый текст.", tsv2.read_text(encoding="utf-8"))
            self.assertIn("Long clips (>= 10.0s): 1 / 3 (33.3%), with cues: 1", buf2.getvalue())


class TestSrtAlign(unittest.TestCase):
    def test_offset_and_overlap_removal(self) -> None:
        cues = [
            srt_align.Cue(0, 5000, ["First line that is fairly long."]),
            srt_align.Cue(2000, 3000, ["Second line."]),
        ]
        aligned, snapped = srt_align.align_cues(
            cues, offset_ms=500, min_ms=1000, max_ms=12000, cps=16.0, gap_ms=60,
            tsv_durations={}, segments=[], snap_window_ms=2500,
        )
        self.assertEqual(snapped, 0)
        self.assertEqual(aligned[0].start_ms, 500)
        self.assertEqual(aligned[1].start_ms, 2500)
        self.assertLessEqual(aligned[0].end_ms, aligned[1].start_ms - 60)

    def test_split_and_align_chunks_for_auto_cues(self) -> None:
        text = "First sentence is here. Second sentence is longer and provides more context. Third one ends it."
        chunks = srt_align.split_text_into_chunks(text, max_chars=55)
        self.assertGreaterEqual(len(chunks), 2)
        cues = srt_align.align_chunks_to_audio(
            chunks, dur_ms=12000, segments=[(200, 3500), (4000, 8200), (8600, 11800)], speaker="Doyle",
        )
        self.assertEqual(len(cues), len(chunks))
        self.assertTrue(cues[0].lines[0].startswith("Doyle: "))
        for i in range(len(cues) - 1):
            self.assertLess(cues[i].end_ms, cues[i + 1].start_ms)

    def test_cue_filename_prefers_crc(self) -> None:
        self.assertEqual(srt_align._cue_filename_for_row("696a4c7d", "lab/scene_A_1.wav"), "0x696a4c7d.srt")
        self.assertEqual(srt_align._cue_filename_for_row("1234abcd", "arch/unique_1.wav"), "0x1234abcd.srt")
        self.assertEqual(srt_align._cue_filename_for_row("00000000", "arch/unique_1.wav"), "unique_1.srt")
        self.assertEqual(srt_align._cue_filename_for_row("-", "arch/unique_1.wav"), "unique_1.srt")


class TestPackager(unittest.TestCase):
    def test_ambiguous_x64_and_x86_raises(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            repo = Path(td)
            (repo / "build_x64").mkdir()
            (repo / "build_x86").mkdir()
            (repo / "build_x64" / "version.dll").write_bytes(b"64")
            (repo / "build_x86" / "version.dll").write_bytes(b"32")
            with self.assertRaises(ValueError):
                packager.resolve_dll(repo, "my_game", None)

    def test_explicit_dll_and_pack_version(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            repo = Path(td)
            (repo / "VERSION").write_text("1.3.0\n", encoding="utf-8")
            dll = repo / "winmm.dll"
            dll.write_bytes(b"MZ")
            game = repo / "game"
            (game / "retrocc").mkdir(parents=True)
            (game / "retrocc" / "PACK_VERSION").write_text("2.1.0\n", encoding="utf-8")
            (game / "retrocc" / "debug.log").write_text("skip", encoding="utf-8")
            out = repo / "dist"
            with redirect_stdout(io.StringIO()):
                zp = packager.package(repo, game, "demo", out, dll, None)
            self.assertEqual(zp.name, "demo-v2.1.0_RetroCC-v1.3.0.zip")
            with zipfile.ZipFile(zp) as zf:
                names = set(zf.namelist())
            self.assertIn("winmm.dll", names)
            self.assertIn("retrocc/PACK_VERSION", names)
            self.assertIn("retrocc/README.txt", names)
            self.assertNotIn("retrocc/README.md", names)
            self.assertNotIn("retrocc/CHANGELOG.md", names)
            self.assertNotIn("retrocc/debug.log", names)
            with zipfile.ZipFile(zp) as zf:
                readme = zf.read("retrocc/README.txt").decode("utf-8")
            self.assertIn("RetroCC - Demo", readme)
            self.assertIn("Pack Version : 2.1.0", readme)
            self.assertIn("Engine       : RetroCC v1.3.0", readme)
            self.assertIn("1. Copy winmm.dll", readme)


class TestPeProbe(unittest.TestCase):
    def test_probe_hint_uses_stem_without_dll_suffix(self) -> None:
        exe = ROOT / "build_x64" / "retrocc_core_tests.exe"
        if not exe.exists():
            self.skipTest("build_x64/retrocc_core_tests.exe not built")
        buf = io.StringIO()
        with redirect_stdout(buf):
            rc = pe_probe.cmd_probe(argparse.Namespace(target=str(exe)))
        self.assertEqual(rc, 0)
        out = buf.getvalue()
        self.assertIn("PROXY version", out)
        self.assertNotIn("version_dll", out)

    def test_is_zip_archive(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            zp = Path(td) / "data.pak"
            with zipfile.ZipFile(zp, "w") as zf:
                zf.writestr("a.txt", "ok")
            self.assertTrue(pe_probe.is_zip_archive(zp))
            raw = Path(td) / "raw.pak"
            raw.write_bytes(b"PACK\x00\x00\x00\x00")
            self.assertFalse(pe_probe.is_zip_archive(raw))

    def test_asi_only_reported_under_mss_dir(self) -> None:
        src_exe = ROOT / "build_x64" / "retrocc_core_tests.exe"
        if not src_exe.exists():
            self.skipTest("build_x64/retrocc_core_tests.exe not built")
        with tempfile.TemporaryDirectory() as td:
            game = Path(td)
            (game / "game.exe").write_bytes(src_exe.read_bytes())
            (game / "WidescreenFix.asi").write_bytes(b"MZ")
            buf = io.StringIO()
            with redirect_stdout(buf):
                pe_probe.cmd_probe(argparse.Namespace(target=str(game)))
            self.assertNotIn(".asi", buf.getvalue())

            (game / "mss").mkdir()
            (game / "mss" / "mp3dec.asi").write_bytes(b"MZ")
            buf2 = io.StringIO()
            with redirect_stdout(buf2):
                pe_probe.cmd_probe(argparse.Namespace(target=str(game)))
            self.assertIn(".asi(1)", buf2.getvalue())

    def test_font_discovery_and_ttf_cmap(self) -> None:
        src_exe = ROOT / "build_x64" / "retrocc_core_tests.exe"
        if not src_exe.exists():
            self.skipTest("build_x64/retrocc_core_tests.exe not built")
        # Minimal TTF with a format-4 Unicode cmap covering Latin (0x0041..0x007A) and Cyrillic (0x0410..0x044F).
        end_counts = struct.pack(">HHH", 0x007A, 0x044F, 0xFFFF)
        start_counts = struct.pack(">HHH", 0x0041, 0x0410, 0xFFFF)
        subtable = struct.pack(">HHHHHHH", 4, 16 + len(end_counts) + len(start_counts), 0, 6, 4, 1, 2) + end_counts + b"\x00\x00" + start_counts
        cmap = struct.pack(">HH", 0, 1) + struct.pack(">HHI", 3, 1, 12) + subtable
        ttf = struct.pack(">IHHHH", 0x00010000, 1, 16, 0, 0) + b"cmap" + struct.pack(">III", 0, 28, len(cmap)) + cmap

        with tempfile.TemporaryDirectory() as td:
            game = Path(td)
            (game / "game.exe").write_bytes(src_exe.read_bytes())
            (game / "fonts").mkdir()
            (game / "fonts" / "game.ttf").write_bytes(ttf)
            (game / "fonts" / "ui.fnt").write_bytes(b"BMF")
            # Fonts inside retrocc/ should be skipped.
            (game / "retrocc" / "fonts").mkdir(parents=True)
            (game / "retrocc" / "fonts" / "mine.ttf").write_bytes(ttf)
            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = pe_probe.cmd_probe(argparse.Namespace(target=str(game)))
            self.assertEqual(rc, 0)
            out = buf.getvalue()
            self.assertIn("fonts/game.ttf [Latin/Cyrillic]", out)
            self.assertNotIn("mine.ttf", out)
            self.assertIn("bitmap: .fnt(1)", out)


class TestCheckIsolation(unittest.TestCase):
    def test_dynamic_discovery_catches_leak(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            r = Path(td)
            (r / "games" / "quake2").mkdir(parents=True)
            (r / "games" / "_template").mkdir(parents=True)
            (r / "src" / "core").mkdir(parents=True)
            (r / "src" / "core" / "bad.cpp").write_text("// quake2 hack\n", encoding="utf-8")
            names = check_isolation.discover_game_names(r)
            self.assertEqual(names, ["quake2"])
            errs = check_isolation.check_core(r, names)
            self.assertEqual(len(errs), 1)
            self.assertIn("quake2", errs[0])


if __name__ == "__main__":
    unittest.main()
