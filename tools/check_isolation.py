#!/usr/bin/env python3
"""Verify layer isolation between src/core/, games/_template/, and per-game profiles."""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

LEGACY_FORBIDDEN_IN_CORE = ("caleb", "garrett", "hl2", "half[-_ ]?life")


def discover_game_names(root: Path = ROOT) -> list[str]:
    games_dir = root / "games"
    if not games_dir.is_dir():
        return []
    return sorted(
        d.name for d in games_dir.iterdir() if d.is_dir() and not d.name.startswith("_")
    )


def build_core_pattern(game_names: list[str]) -> re.Pattern[str]:
    tokens = [re.escape(g) for g in game_names] + list(LEGACY_FORBIDDEN_IN_CORE)
    return re.compile(r"\b(" + "|".join(tokens) + r")\b", re.IGNORECASE)


def check_core(root: Path = ROOT, game_names: list[str] | None = None) -> list[str]:
    errors: list[str] = []
    names = discover_game_names(root) if game_names is None else game_names
    pat = build_core_pattern(names)
    core_dir = root / "src/core"
    if not core_dir.is_dir():
        return errors
    for path in sorted(core_dir.rglob("*")):
        if path.suffix not in (".hpp", ".h", ".cpp"):
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        for lineno, line in enumerate(text.splitlines(), 1):
            if m := pat.search(line):
                errors.append(
                    f"[core] {path.relative_to(root)}:{lineno}: forbidden token '{m.group(0)}'"
                )
    return errors


def check_games(root: Path = ROOT, game_names: list[str] | None = None) -> list[str]:
    errors: list[str] = []
    games_dir = root / "games"
    if not games_dir.is_dir():
        return errors
    names = discover_game_names(root) if game_names is None else game_names
    for game_dir in sorted(games_dir.iterdir()):
        if not game_dir.is_dir():
            continue
        own = game_dir.name
        others = [g for g in names if g != own]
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
                        f"[games/{own}] {path.relative_to(root)}:{lineno}: cross-game reference '{m.group(0)}'"
                    )
    return errors


def main() -> int:
    game_names = discover_game_names(ROOT)
    errors = check_core(ROOT, game_names) + check_games(ROOT, game_names)
    if errors:
        for err in errors:
            print(err, file=sys.stderr)
        return 1
    print(f"Isolation check passed: core/ and games/ ({len(game_names)} profile(s)) have zero cross-game leakage.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
