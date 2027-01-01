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
            self.assertNotIn("high reading speed", out)
            self.assertIn("placeholder", out)
            self.assertIn("mixed informal/formal", out)

            buf_cps = io.StringIO()
            with redirect_stdout(buf_cps):
                self.assertEqual(
                    tsv_validate.validate(tsv, spk, glossary_path=glossary, max_cps=22.0, strict_qa=False), 0
                )
            self.assertIn("high reading speed", buf_cps.getvalue())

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
            self.assertIn("Long clips (>= 9.5s): 1 / 3 (33.3%), with cues: 1", buf2.getvalue())

            # Preflight pack checks: non-canonical/orphan cues, overlapping/slow/long cues,
            # unsplit substring splice, translation ratio anomaly, and speaker self-address conflict.
            pf_dir = d / "preflight"
            (pf_dir / "cues").mkdir(parents=True)
            pf_spk = pf_dir / "speakers.tsv"
            pf_spk.write_text("speaker_id\tdisplay_label\tcolor_hex\nJack\tДжек\t#7EC8E3\nDoyle\tДойл\t#82E0AA\n", encoding="utf-8")
            pf_tsv = pf_dir / "subtitles.tsv"
            pf_tsv.write_text(
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint\n"
                "aaaa0001\t0\tpart_a.wav\tDoyle\t4.00\t8\tThis is a distinct long sentence for splice testing here.\tКороткий.\t0123456789abcdef\n"
                "aaaa0002\t0\tspliced.wav\tJack\t12.00\t8\tHello there. This is a distinct long sentence for splice testing here.\tДжек, это короткая склейка.\t0123456789abcdef\n"
                "aaaa0003\t0\tbad_cue.wav\tDoyle\t10.00\t8\tBad cue file test line.\tТестовая строка с плохим файлом таймкодов.\t0123456789abcdef\n"
                "aaaa0004\t0\tmulti.wav\tDoyle\t6.50\t8\tAre you ready yet? Yes I am coming right now.\tТы уже готов? Да, сейчас иду.\t0123456789abcdef\n",
                encoding="utf-8",
            )
            (pf_dir / "cues" / "orphan_name.srt").write_text(
                "1\n00:00:00,000 --> 00:00:01,000\nTest\n", encoding="utf-8"
            )
            (pf_dir / "cues" / "0xaaaa0003.srt").write_text(
                "1\n00:00:00,000 --> 00:00:09,500\nDoyle: " + ("А" * 140) + "\n\n"
                "2\n00:00:09,000 --> 00:00:10,000\nDoyle: Перекрытие\n",
                encoding="utf-8",
            )
            pbuf = io.StringIO()
            with redirect_stdout(pbuf):
                rc = tsv_validate.validate(pf_tsv, pf_spk, strict_qa=True)
            pout = pbuf.getvalue()
            self.assertEqual(rc, 1)
            self.assertIn("non-canonical filename", pout)
            self.assertIn("orphan file", pout)
            self.assertIn("overlapping cue", pout)
            self.assertIn("too long", pout)
            self.assertIn("too slow", pout)
            self.assertIn("unsplit substring splice", pout)
            self.assertIn("translation length ratio", pout)
            self.assertIn("possible speaker conflict", pout)
            self.assertIn("possible multi-speaker clip", pout)

    def test_stage4_strict_qa_checks_and_glossary_autodiscovery(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            prof = Path(td) / "demo_game"
            lang_dir = prof / "assets" / "retrocc" / "lang" / "ru"
            (lang_dir / "cues").mkdir(parents=True)
            (lang_dir / "movies").mkdir(parents=True)

            # Profile-root glossary auto-discovery
            (prof / "glossary.tsv").write_text("source\ttarget\nmercenary\tнаёмник\n", encoding="utf-8")
            spk = lang_dir / "speakers.tsv"
            spk.write_text("speaker_id\tdisplay_label\tcolor_hex\nHero\tГерой\t#F2EDE4\n", encoding="utf-8")

            tsv = lang_dir / "subtitles.tsv"
            # Includes UTF-8 BOM, CRLF, valid/invalid layers, Whisper hallucinations, bracket annotation,
            # single-cue <=5.5s sidecar, and duplicate speaker in cues/*.srt & movies/*.srt.
            content = (
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tfingerprint\tcues_file\tlayer\tcooldown_group\r\n"
                "aaaa1001\t0\ta1.wav\tHero\t4.00\t8\tWatch out mercenary!\tОсторожно, солдат! (кашляет)\t-\t-\tdialogue\t-\r\n"
                "aaaa1002\t0\ta2.wav\tHero\t3.00\t5\tThank you for watching\tПодкаст и художественный вымысел.\t-\t-\tbark_taunt\tcombat_taunt\r\n"
                "aaaa1003\t0\ta3.wav\tHero\t4.50\t8\tShort sidecar.\tКороткий сайдкар.\t-\t-\tdialogue\t-\r\n"
                "aaaa1004\t0\ta4.wav\tHero\t10.00\t8\tFirst. Second.\tПервая фраза. Вторая фраза.\t-\t-\tradio\t-\r\n"
            )
            tsv.write_bytes(b"\xef\xbb\xbf" + content.encode("utf-8"))

            (lang_dir / "cues" / "0xaaaa1003.srt").write_text(
                "1\n00:00:00,000 --> 00:00:04,200\nГерой: Короткий сайдкар.\n", encoding="utf-8"
            )
            (lang_dir / "cues" / "0xaaaa1004.srt").write_text(
                "1\n00:00:00,000 --> 00:00:04,000\nГерой: Первая фраза.\n\n"
                "2\n00:00:04,500 --> 00:00:09,500\nГерой: Вторая фраза.\n",
                encoding="utf-8",
            )
            (lang_dir / "movies" / "intro.srt").write_text(
                "1\n00:00:00,000 --> 00:00:02,000\nГерой: Начало.\n\n"
                "2\n00:00:02,500 --> 00:00:04,500\nГерой: Скрытые субтитры предоставлены каналом.\n",
                encoding="utf-8",
            )

            buf = io.StringIO()
            with redirect_stdout(buf):
                rc = tsv_validate.validate(tsv, spk, strict_qa=True)
            out = buf.getvalue()
            self.assertEqual(rc, 1)
            self.assertIn("UTF-8 BOM detected", out)
            self.assertIn("CRLF/CR line endings detected", out)
            self.assertIn("glossary mismatch 'mercenary'", out)
            self.assertIn("bracket/paren annotation in non-CC speaker", out)
            self.assertIn("Whisper hallucination", out)
            self.assertIn("single-cue sidecar", out)
            self.assertIn("cues '0xaaaa1004.srt' #2 repeats speaker", out)
            self.assertIn("movies/intro.srt #2 repeats speaker", out)
            self.assertIn("movies/intro.srt #2 contains Whisper hallucination", out)

            # Invalid layer is a hard error even without strict_qa
            bad_layer = lang_dir / "bad_layer.tsv"
            bad_layer.write_text(
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\tlayer\n"
                "bbbb1001\t0\tb1.wav\tHero\t2.00\t8\tHi\tПривет\tbogus_layer\n",
                encoding="utf-8",
            )
            buf_bad = io.StringIO()
            with redirect_stdout(buf_bad):
                self.assertEqual(tsv_validate.validate(bad_layer, spk, strict_qa=False), 1)
            self.assertIn("invalid layer 'bogus_layer'", buf_bad.getvalue())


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
        for c in cues[1:]:
            self.assertFalse(c.lines[0].startswith("Doyle: "))
        for i in range(len(cues) - 1):
            self.assertLess(cues[i].end_ms, cues[i + 1].start_ms)

    def test_extract_wav_16k_converts_8bit_and_align_clamps_audio_dur(self) -> None:
        with tempfile.TemporaryDirectory() as td:
            d = Path(td)
            # Build an 8-bit 8kHz stereo WAV (2.0 seconds)
            sr = 8000
            frames = sr * 2
            pcm8 = bytes(
                [int(128 + 90 * math.sin(2.0 * math.pi * 440.0 * i / sr)) for i in range(frames) for _ in range(2)]
            )
            wav8 = d / "voice8.wav"
            with wave.open(str(wav8), "wb") as wf:
                wf.setnchannels(2)
                wf.setsampwidth(1)
                wf.setframerate(sr)
                wf.writeframes(pcm8)

            out_wav = srt_align.extract_wav_16k(wav8, d)
            self.assertIsNotNone(out_wav)
            assert out_wav is not None
            self.assertNotEqual(out_wav, wav8)
            with wave.open(str(out_wav), "rb") as wf:
                self.assertEqual(wf.getnchannels(), 1)
                self.assertEqual(wf.getsampwidth(), 2)
                self.assertEqual(wf.getframerate(), 16000)
            self.assertAlmostEqual(srt_align.wav_duration_ms(out_wav), 2000, delta=40)

            # align_cues hard-clamps last_cue.end_ms to audio_dur_ms
            cues = [
                srt_align.Cue(0, 1500, ["First line."]),
                srt_align.Cue(1600, 9000, ["Second line extending past audio."]),
            ]
            aligned, _ = srt_align.align_cues(
                cues, offset_ms=0, min_ms=1000, max_ms=12000, cps=0.0, gap_ms=60,
                tsv_durations={}, segments=[], snap_window_ms=2500, audio_dur_ms=2000,
            )
            self.assertLessEqual(aligned[-1].end_ms, 2000)

            # cmd_cues uses decoded PCM duration (2.0s) instead of inflated TSV duration (15.0s)
            lang_dir = d / "lang"
            lang_dir.mkdir()
            (lang_dir / "subtitles.tsv").write_text(
                "crc32_u8\tsfx_id\tsfx_define\tspeaker\tduration_sec\tpriority\ttext_en\ttext_ru\n"
                "11223344\t0\tvoice8.wav\tDoyle\t15.00\t8\t"
                "First sentence is quite long here. Second sentence is also quite long here.\t"
                "Первое достаточно длинное предложение. Второе достаточно длинное предложение.\n",
                encoding="utf-8",
            )
            with redirect_stdout(io.StringIO()):
                rc = srt_align.cmd_cues(
                    argparse.Namespace(
                        audio_src=str(d),
                        lang_dir=str(lang_dir),
                        min_dur=9.0,
                        max_chars=50,
                        max_cue_sec=8.0,
                        gap_ms=60,
                        timestamps=None,
                        overwrite=True,
                    )
                )
            self.assertEqual(rc, 0)
            gen = srt_align.load_srt(lang_dir / "cues" / "0x11223344.srt")
            self.assertGreaterEqual(len(gen), 2)
            self.assertLessEqual(gen[-1].end_ms, 2050)
            self.assertTrue(gen[0].lines[0].startswith("Doyle: "))
            self.assertFalse(gen[1].lines[0].startswith("Doyle: "))

    def test_cue_filename_prefers_crc(self) -> None:
        self.assertEqual(srt_align._cue_filename_for_row("696a4c7d", "lab/scene_A_1.wav"), "0x696a4c7d.srt")
        self.assertEqual(srt_align._cue_filename_for_row("1234abcd", "arch/unique_1.wav"), "0x1234abcd.srt")
        self.assertEqual(srt_align._cue_filename_for_row("00000000", "arch/unique_1.wav"), "unique_1.srt")
        self.assertEqual(srt_align._cue_filename_for_row("-", "arch/unique_1.wav"), "unique_1.srt")

    def test_align_chunks_splits_over_max_cue_ms(self) -> None:
        text = "First sentence lasts a while. Second sentence also takes time. Third sentence finishes."
        cues = srt_align.align_chunks_to_audio([text], dur_ms=15000, segments=[], speaker="Guard", max_cue_ms=8000)
        self.assertGreaterEqual(len(cues), 2)
        for c in cues:
            self.assertLessEqual(c.end_ms - c.start_ms, 8000)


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
