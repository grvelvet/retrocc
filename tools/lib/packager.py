"""Package a distributable RetroCC release zip for a game directory."""

from __future__ import annotations

import argparse
import sys
import zipfile
from pathlib import Path


def resolve_dll(repo_dir: Path, game_name: str, dll_arg: Path | None) -> Path:
    if dll_arg is not None:
        return dll_arg
    dll_names = ("version.dll", "winmm.dll", "dinput8.dll")
    x64_hits: list[Path] = []
    x86_hits: list[Path] = []
    for bdir in (repo_dir / "build_x64", repo_dir / "build_x64" / "Release"):
        for dll_name in dll_names:
            cand = bdir / dll_name
            if cand.exists():
                x64_hits.append(cand)
    for bdir in (repo_dir / "build_x86", repo_dir / "build_x86" / "Release"):
        for dll_name in dll_names:
            cand = bdir / dll_name
            if cand.exists():
                x86_hits.append(cand)
    if x64_hits and x86_hits:
        raise ValueError(
            "Both build_x64 and build_x86 contain proxy DLLs; pass --dll explicitly to avoid packing the wrong bitness."
        )
    all_hits = x64_hits or x86_hits
    if len(all_hits) > 1:
        raise ValueError(
            f"Multiple proxy DLLs found ({', '.join(str(p) for p in all_hits)}); pass --dll explicitly."
        )
    if all_hits:
        return all_hits[0]
    return repo_dir / "build_x64" / "version.dll"


def resolve_pack_version(game_dir: Path, pack_version_arg: str | None) -> str | None:
    if pack_version_arg:
        return pack_version_arg.strip()
    pv_file = game_dir / "retrocc" / "PACK_VERSION"
    if pv_file.exists():
        val = pv_file.read_text(encoding="utf-8").strip()
        if val:
            return val
    return None


def _format_game_title(game_name: str) -> str:
    cleaned = game_name.replace("_", " ").replace("-", " ").strip()
    if cleaned.islower():
        return cleaned.title()
    return cleaned


def render_pack_readme(
    game_name: str,
    engine_version: str,
    dll_name: str,
    pack_version: str | None = None,
) -> str:
    display = _format_game_title(game_name)
    title = f"RetroCC - {display}"
    rule = "-" * len(title)
    meta = []
    if pack_version:
        meta.append(f"Pack Version : {pack_version}")
    meta.append(f"Engine       : RetroCC v{engine_version}")
    meta.append(f"Proxy DLL    : {dll_name}")
    meta_block = "\n".join(meta)
    return (
        f"{title}\n"
        f"{rule}\n"
        f"{meta_block}\n\n"
        f"Subtitle overlay for {display} without modifying original game files.\n\n"
        "INSTALL\n"
        f"  1. Copy {dll_name} and the retrocc/ folder next to the game .exe.\n"
        "  2. Launch the game.\n\n"
        "CONTROLS\n"
        "  F8   Open settings (language, theme, font scale, audio log)\n"
        "  F10  Hot-reload config, profile, and subtitle files\n\n"
        "UNINSTALL\n"
        f"  Delete {dll_name}, the retrocc/ folder, and retrocc.log.\n\n"
        "LINKS\n"
        "  https://github.com/grvelvet/retrocc\n"
    )


def package(
    repo_dir: Path,
    game_dir: Path,
    game_name: str,
    out_dir: Path,
    dll_arg: Path | None = None,
    pack_version_arg: str | None = None,
) -> Path:
    engine_version = (repo_dir / "VERSION").read_text(encoding="utf-8").strip()
    pack_version = resolve_pack_version(game_dir, pack_version_arg)
    dll_path = resolve_dll(repo_dir, game_name, dll_arg)
    if not dll_path.exists():
        raise FileNotFoundError(f"Missing built DLL: {dll_path}")

    out_dir.mkdir(parents=True, exist_ok=True)
    if pack_version:
        zip_name = f"{game_name}-v{pack_version}_RetroCC-v{engine_version}.zip"
    else:
        zip_name = f"RetroCC-v{engine_version}-{game_name}.zip"
    zip_path = out_dir / zip_name

    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        written: set[str] = set()
        zf.write(dll_path, dll_path.name)
        written.add(dll_path.name)

        retrocc_dir = game_dir / "retrocc"
        if retrocc_dir.exists():
            for f in sorted(retrocc_dir.rglob("*")):
                if f.is_file() and f.suffix.lower() != ".log":
                    rel = f.relative_to(game_dir).as_posix()
                    zf.write(f, rel)
                    written.add(rel)

        readme_arc = "retrocc/README.txt"
        if readme_arc not in written:
            zf.writestr(readme_arc, render_pack_readme(game_name, engine_version, dll_path.name, pack_version))
            written.add(readme_arc)

    print(f"Created {zip_path} ({zip_path.stat().st_size} bytes)")
    return zip_path


def cmd_package(args: argparse.Namespace) -> int:
    repo = Path(args.repo)
    game_dir = Path(args.game_dir)
    out_dir = Path(args.out_dir)
    dll = Path(args.dll) if args.dll else None
    try:
        package(repo, game_dir, args.game_name, out_dir, dll, args.pack_version)
        return 0
    except (FileNotFoundError, ValueError) as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 1
