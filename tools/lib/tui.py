"""Interactive TUI menu for RetroCC dict_tool (auto RU/EN locale)."""

from __future__ import annotations

import argparse
import os
import sys
from collections.abc import Callable
from pathlib import Path


def enable_vt_mode() -> bool:
    if not sys.stdout.isatty():
        return False
    if os.name != "nt":
        return True
    try:
        import ctypes

        kernel32 = ctypes.windll.kernel32  # type: ignore[attr-defined]
        handle = kernel32.GetStdHandle(-11)
        mode = ctypes.c_uint32()
        if kernel32.GetConsoleMode(handle, ctypes.byref(mode)):
            kernel32.SetConsoleMode(handle, mode.value | 0x0004)
        return True
    except Exception:
        return False


def tui_clear(vt: bool) -> None:
    if vt:
        sys.stdout.write("\x1b[2J\x1b[H")
        sys.stdout.flush()
    else:
        print("\n" + "=" * 60)


TUI_STRINGS: dict[str, dict[str, str]] = {
    "ru": {
        "title": "RetroCC Dictionary Tool",
        "main_menu": "Главное меню (стрелки или 1-5)",
        "m_probe": "Разведка игры (probe)",
        "m_build": "Собрать / обновить словарь (build)",
        "m_check": "Проверить / починить словарь (check)",
        "m_init": "Создать шаблон словаря (init)",
        "m_exit": "Выход",
        "bye": "Выход.",
        "empty_err": "  Значение не может быть пустым (Ctrl+C — отмена).",
        "nav_ok": "↑/↓ выбор, Enter — ОК",
        "nav_esc": ", Esc — назад",
        "or_num": "или",
        "choice": "Выбор",
        "pause": "\nНажмите Enter для возврата в меню...",
        "cancelled": "\nОтменено пользователем.",
        "processed": "Обработано",
        "probe_sub": "Разведка игры: укажите путь к .exe или папке игры",
        "probe_in": "Путь к игре / .exe",
        "build_sub": "Сборка / обновление словаря (путь можно перетащить мышкой)",
        "build_src": "Папка со звуками или .zip/.crf/.pk3",
        "build_out": "Папка словаря (например, ...\\retrocc\\lang\\ru)",
        "asr_title": "Шаг 3/4: выбор нейросети распознавания",
        "asr_w": "Whisper (встроенный, auto GPU/CPU)",
        "asr_none": "Без нейронки (только заготовки [TODO])",
        "asr_cmd": "Внешняя команда ({dir} для пакета или {wav})",
        "asr_url": "HTTP-сервер (/v1/audio/transcriptions)",
        "asr_cmd_sub": "Внешняя команда ASR",
        "asr_cmd_in": "Команда (с {dir} {out} или {wav})",
        "asr_url_sub": "HTTP ASR сервер",
        "w_model": "Модель Whisper",
        "w_base": "base (быстрая)",
        "w_medium": "medium (точнее)",
        "w_large": "large-v3 (макс. качество)",
        "w_params": "Параметры распознавания",
        "w_lang": "Язык озвучки",
        "speaker_in": "Спикер по умолчанию (Enter = авто по папке)",
        "chk_sub": "Проверка / автопочинка словаря",
        "chk_in": "Папка с subtitles.tsv",
        "chk_mode": "Режим проверки",
        "chk_only": "Только проверить",
        "chk_fix": "Проверить и починить (--fix: BOM/CRLF/пробелы)",
        "init_sub": "Создание шаблона словаря",
        "init_in": "Целевая папка (например, ...\\retrocc\\lang\\ru)",
    },
    "en": {
        "title": "RetroCC Dictionary Tool",
        "main_menu": "Main Menu (arrows or 1-5)",
        "m_probe": "Inspect game (probe)",
        "m_build": "Build / update dictionary (build)",
        "m_check": "Validate / fix dictionary (check)",
        "m_init": "Create starter template (init)",
        "m_exit": "Exit",
        "bye": "Bye.",
        "empty_err": "  Value cannot be empty (Ctrl+C to cancel).",
        "nav_ok": "↑/↓ move, Enter — OK",
        "nav_esc": ", Esc — back",
        "or_num": "or",
        "choice": "Choice",
        "pause": "\nPress Enter to return to menu...",
        "cancelled": "\nCancelled by user.",
        "processed": "Processed",
        "probe_sub": "Game recon: enter path to .exe or game folder",
        "probe_in": "Game / .exe path",
        "build_sub": "Build / update dictionary (drag-and-drop paths supported)",
        "build_src": "Audio folder or .zip/.crf/.pk3 archive",
        "build_out": "Dictionary folder (e.g. ...\\retrocc\\lang\\en)",
        "asr_title": "Step 3/4: select speech recognition backend",
        "asr_w": "Whisper (built-in, auto GPU/CPU)",
        "asr_none": "No ASR ([TODO] placeholders only)",
        "asr_cmd": "External command ({dir} for batch or {wav})",
        "asr_url": "HTTP server (/v1/audio/transcriptions)",
        "asr_cmd_sub": "External ASR command",
        "asr_cmd_in": "Command (with {dir} {out} or {wav})",
        "asr_url_sub": "HTTP ASR server",
        "w_model": "Whisper model",
        "w_base": "base (fast)",
        "w_medium": "medium (more accurate)",
        "w_large": "large-v3 (best quality)",
        "w_params": "Recognition settings",
        "w_lang": "Spoken audio language",
        "speaker_in": "Default speaker (Enter = infer from folder)",
        "chk_sub": "Validate / fix dictionary",
        "chk_in": "Folder containing subtitles.tsv",
        "chk_mode": "Check mode",
        "chk_only": "Validate only",
        "chk_fix": "Validate and fix (--fix: BOM/CRLF/spaces)",
        "init_sub": "Create starter template",
        "init_in": "Target folder (e.g. ...\\retrocc\\lang\\en)",
    },
}


def detect_ui_lang() -> str:
    for var in ("RETROCC_LANG", "LC_ALL", "LANG"):
        val = os.environ.get(var, "").strip().lower()
        if val.startswith("ru"):
            return "ru"
        if val.startswith("en"):
            return "en"
    if os.name == "nt":
        try:
            import ctypes

            lang_id = ctypes.windll.kernel32.GetUserDefaultUILanguage()  # type: ignore[attr-defined]
            if (lang_id & 0x3FF) == 0x19:
                return "ru"
            return "en"
        except Exception:
            pass
    try:
        import locale

        loc = (locale.getlocale()[0] or "").lower()
        if loc.startswith("ru") or "russian" in loc:
            return "ru"
    except Exception:
        pass
    return "en"


def tui_header(vt: bool, lang: str, subtitle: str) -> None:
    tui_clear(vt)
    title = TUI_STRINGS[lang]["title"]
    if vt:
        print(f"\x1b[1;36m=== {title} ===\x1b[0m")
        print(f"\x1b[2m{subtitle}\x1b[0m\n")
    else:
        print(f"=== {title} ===")
        print(f"{subtitle}\n")


def tui_prompt(lang: str, label: str, default: str = "", required: bool = False) -> str | None:
    while True:
        suffix = f" [{default}]" if default else ""
        try:
            raw = input(f"{label}{suffix}: ").strip()
        except EOFError:
            return default if default else None
        if len(raw) >= 2 and ((raw[0] == '"' and raw[-1] == '"') or (raw[0] == "'" and raw[-1] == "'")):
            raw = raw[1:-1].strip()
        if raw:
            return raw
        if default:
            return default
        if not required:
            return ""
        print(TUI_STRINGS[lang]["empty_err"])


def tui_select(vt: bool, lang: str, title: str, options: list[str], allow_esc: bool = True) -> int | None:
    s = TUI_STRINGS[lang]
    if os.name == "nt" and sys.stdin.isatty():
        import msvcrt

        idx = 0
        while True:
            tui_header(vt, lang, title)
            for i, opt in enumerate(options):
                if i == idx:
                    print(f"  \x1b[1;32m> {i + 1}. {opt}\x1b[0m" if vt else f"  > {i + 1}. {opt}")
                else:
                    print(f"    {i + 1}. {opt}")
            hint = s["nav_ok"] + (s["nav_esc"] if allow_esc else "")
            print(f"\n  \x1b[2m{hint} ({s['or_num']} 1-{len(options)})\x1b[0m" if vt else f"\n  {hint} ({s['or_num']} 1-{len(options)})")

            ch = msvcrt.getwch()
            if ch in ("\r", "\n"):
                return idx
            if allow_esc and ch == "\x1b":
                return None
            if ch in ("\x00", "\xe0"):
                code = msvcrt.getwch()
                if code == "H":
                    idx = (idx - 1) % len(options)
                elif code == "P":
                    idx = (idx + 1) % len(options)
            elif "1" <= ch <= "9":
                num = int(ch) - 1
                if 0 <= num < len(options):
                    return num
    else:
        tui_header(vt, lang, title)
        for i, opt in enumerate(options):
            print(f"  {i + 1}. {opt}")
        raw = tui_prompt(lang, s["choice"], "1")
        if raw is None:
            return None
        try:
            num = int(raw) - 1
            if 0 <= num < len(options):
                return num
        except ValueError:
            pass
        return 0


def tui_pause(lang: str) -> None:
    try:
        input(TUI_STRINGS[lang]["pause"])
    except EOFError:
        pass


def make_tui_progress(lang: str) -> Callable[[int, int, int, int, str], None]:
    label = TUI_STRINGS[lang]["processed"]

    def _cb(done: int, total: int, recognized: int, sfx: int, rel_path: str) -> None:
        if total > 0:
            pct = int(done * 100 / total)
            filled = int(done * 20 / total)
            bar = "#" * filled + "-" * (20 - filled)
            name = Path(rel_path).name[:24]
            sys.stdout.write(f"\r  [{bar}] {done}/{total} ({pct}%) | ok={recognized} | sfx={sfx} | {name:<24}")
        else:
            sys.stdout.write(f"\r  {label}: {done} | ok={recognized} | sfx={sfx}")
        sys.stdout.flush()

    return _cb


def run_tui(
    *,
    on_probe: Callable[[argparse.Namespace], int],
    on_build: Callable[[argparse.Namespace, Callable[[int, int, int, int, str], None] | None], int],
    on_check: Callable[[argparse.Namespace], int],
    on_init: Callable[[argparse.Namespace], int],
    on_resolve_asr: Callable[[argparse.Namespace], None],
    error_cls: type[Exception],
) -> int:
    vt = enable_vt_mode()
    lang = detect_ui_lang()
    s = TUI_STRINGS[lang]
    menu_items = [s["m_probe"], s["m_build"], s["m_check"], s["m_init"], s["m_exit"]]
    while True:
        choice = tui_select(vt, lang, s["main_menu"], menu_items, allow_esc=False)
        if choice is None or choice == 4:
            print(f"\n{s['bye']}")
            return 0
        try:
            if choice == 0:
                tui_header(vt, lang, s["probe_sub"])
                target = tui_prompt(lang, s["probe_in"], required=True)
                if target:
                    print()
                    on_probe(argparse.Namespace(target=target))
            elif choice == 1:
                tui_header(vt, lang, s["build_sub"])
                audio_src = tui_prompt(lang, s["build_src"], required=True)
                out_dir = tui_prompt(lang, s["build_out"], required=True)
                asr_choice = tui_select(vt, lang, s["asr_title"], [s["asr_w"], s["asr_none"], s["asr_cmd"], s["asr_url"]])
                if asr_choice is None or not audio_src or not out_dir:
                    continue
                asr_val = ""
                model_val = "base"
                lang_val = "en"
                if asr_choice == 1:
                    asr_val = "none"
                elif asr_choice == 2:
                    tui_header(vt, lang, s["asr_cmd_sub"])
                    asr_val = tui_prompt(lang, s["asr_cmd_in"], required=True) or ""
                elif asr_choice == 3:
                    tui_header(vt, lang, s["asr_url_sub"])
                    asr_val = tui_prompt(lang, "URL", "http://127.0.0.1:8000/v1/audio/transcriptions") or ""
                else:
                    m_idx = tui_select(vt, lang, s["w_model"], [s["w_base"], "small", s["w_medium"], s["w_large"]])
                    if m_idx is None:
                        continue
                    model_val = ("base", "small", "medium", "large-v3")[m_idx]
                    tui_header(vt, lang, s["w_params"])
                    lang_val = tui_prompt(lang, s["w_lang"], "en") or "en"
                speaker_val = tui_prompt(lang, s["speaker_in"], "") or ""
                ns = argparse.Namespace(
                    audio_src=audio_src,
                    out_dir=out_dir,
                    model=model_val,
                    lang=lang_val,
                    speaker=speaker_val,
                    asr=asr_val,
                    device="auto",
                    batch_size=1,
                    prompt="",
                    min_speech_sec=0.45,
                    asr_cmd="",
                    asr_batch_cmd="",
                    asr_url="",
                    no_whisper=False,
                )
                on_resolve_asr(ns)
                print()
                on_build(ns, make_tui_progress(lang))
                print()
            elif choice == 2:
                tui_header(vt, lang, s["chk_sub"])
                d = tui_prompt(lang, s["chk_in"], required=True)
                fix_idx = tui_select(vt, lang, s["chk_mode"], [s["chk_only"], s["chk_fix"]])
                if d and fix_idx is not None:
                    print()
                    on_check(argparse.Namespace(dir=d, fix=(fix_idx == 1)))
            elif choice == 3:
                tui_header(vt, lang, s["init_sub"])
                d = tui_prompt(lang, s["init_in"], required=True)
                if d:
                    print()
                    on_init(argparse.Namespace(out_dir=d))
        except error_cls as exc:
            print(f"\nERROR: {exc}")
        except KeyboardInterrupt:
            print(s["cancelled"])
        tui_pause(lang)
