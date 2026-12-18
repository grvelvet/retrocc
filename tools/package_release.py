#!/usr/bin/env python3
"""Package a distributable RetroCC release zip for a game directory."""

import argparse
import zipfile
from pathlib import Path


def resolve_dll(repo_dir: Path, game_name: str, dll_arg: Path | None) -> Path:
    if dll_arg is not None:
        return dll_arg
    build_dirs = (
        repo_dir / f"build_x64_{game_name}",
        repo_dir / f"build_x86_{game_name}",
        repo_dir / "build_x64",
        repo_dir / "build_x86",
    )
    for bdir in build_dirs:
        for dll_name in ("version.dll", "winmm.dll", "dinput8.dll"):
            candidate = bdir / dll_name
            if candidate.exists():
                return candidate
    return repo_dir / f"build_x64_{game_name}" / "version.dll"


def resolve_pack_version(game_dir: Path, pack_version_arg: str | None) -> str | None:
    if pack_version_arg:
        return pack_version_arg.strip()
    pv_file = game_dir / "retrocc" / "PACK_VERSION"
    if pv_file.exists():
        val = pv_file.read_text(encoding="utf-8").strip()
        if val:
            return val
    return None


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

        for doc in ("README.md", "CHANGELOG.md", "VERSION"):
            p = repo_dir / doc
            arc = f"retrocc/{doc}"
            if p.exists() and arc not in written:
                zf.write(p, arc)
                written.add(arc)

    print(f"Created {zip_path} ({zip_path.stat().st_size} bytes)")
    return zip_path


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description="Package RetroCC release zip")
    ap.add_argument("--repo", type=Path, default=Path(__file__).resolve().parent.parent)
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--game-name", type=str, required=True)
    ap.add_argument("--dll", type=Path, default=None, help="Path to built proxy DLL (e.g. build_x86/winmm.dll)")
    ap.add_argument("--pack-version", type=str, default=None, help="Override subtitle pack version (default: retrocc/PACK_VERSION)")
    ap.add_argument("--out-dir", type=Path, default=Path(__file__).resolve().parent.parent / "dist")
    args = ap.parse_args()
    package(args.repo, args.game_dir, args.game_name, args.out_dir, args.dll, args.pack_version)
