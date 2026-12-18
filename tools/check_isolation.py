#!/usr/bin/env python3
"""Verify layer isolation between core/, games/_template/, and per-game profiles."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

FORBIDDEN_IN_CORE = re.compile(
    r"\b(blood_fs|thief_gold|manhunt|caleb|garrett|hl2|half[-_ ]?life)\b",
    re.IGNORECASE,
)

GAME_NAMES = ["blood_fs", "thief_gold", "manhunt"]


def check_core() -> list[str]:
    errors: list[str] = []
    for path in sorted((ROOT / "src/core").rglob("*")):
        if path.suffix not in (".hpp", ".h", ".cpp"):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for lineno, line in enumerate(text.splitlines(), 1):
            if m := FORBIDDEN_IN_CORE.search(line):
                errors.append(
                    f"[core] {path.relative_to(ROOT)}:{lineno}: forbidden token '{m.group(0)}'"
                )
    return errors


def check_games() -> list[str]:
    errors: list[str] = []
    games_dir = ROOT / "games"
    for game_dir in sorted(games_dir.iterdir()):
        if not game_dir.is_dir():
            continue
        own = game_dir.name
        others = [g for g in GAME_NAMES if g != own]
        if not others:
            continue
        pat = re.compile(r"\b(" + "|".join(re.escape(g) for g in others) + r")\b", re.IGNORECASE)
        for path in sorted(game_dir.rglob("*")):
            if path.suffix not in (".hpp", ".h", ".cpp", ".txt"):
                continue
            text = path.read_text(encoding="utf-8", errors="replace")
            for lineno, line in enumerate(text.splitlines(), 1):
                if m := pat.search(line):
                    errors.append(
                        f"[games/{own}] {path.relative_to(ROOT)}:{lineno}: cross-game reference '{m.group(0)}'"
                    )
    return errors


def main() -> int:
    errors = check_core() + check_games()
    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1
    print("Isolation check passed: core/ and games/ have zero cross-game leakage.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
