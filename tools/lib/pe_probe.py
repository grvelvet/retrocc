"""PE binary & game directory recon for RetroCC dict_tool."""

from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

ARCHIVE_EXTS = {".zip", ".crf", ".pk3", ".pk4", ".iwd", ".gro", ".hpk", ".kpf"}

ARCHIVE_HINTS: dict[str, str] = {
    ".zip": "ZIP (dict_tool build reads directly)",
    ".pk3": "id Tech 3 ZIP (dict_tool build reads directly)",
    ".pk4": "id Tech 4 ZIP (dict_tool build reads directly)",
    ".crf": "Dark Engine ZIP (dict_tool build reads directly)",
    ".iwd": "CoD ZIP (dict_tool build reads directly)",
    ".gro": "Serious Engine ZIP (dict_tool build reads directly)",
    ".hpk": "KEX ZIP (dict_tool build reads directly)",
    ".kpf": "KEX ZIP (dict_tool build reads directly)",
    ".wad": "id Tech / GoldSrc (SLADE / Wally)",
    ".pak": "id Tech 1/2 / GoldSrc / CryEngine (PakScape / QuickBMS)",
    ".gcf": "Source Engine (GCFScape)",
    ".vpk": "Source Engine (GCFScape)",
    ".uax": "Unreal Engine 1/2 audio (umodel / Dragon UnPACKer)",
    ".umx": "Unreal Engine 1/2 music (umodel / Dragon UnPACKer)",
    ".upk": "Unreal Engine 3 (umodel)",
    ".xxx": "Unreal Engine 3 (umodel)",
    ".pcc": "Unreal Engine 3 / Mass Effect (umodel / ME3Explorer)",
    ".rez": "Lithtech (WinRez / LithRez / QuickBMS)",
    ".arch00": "Lithtech Jupiter / F.E.A.R. (QuickBMS)",
    ".arch01": "Lithtech Jupiter / F.E.A.R. (QuickBMS)",
    ".grp": "Build Engine (SLADE / Dragon UnPACKer)",
    ".rff": "Blood / Build Engine (RFF Extractor / Dragon UnPACKer)",
    ".bsa": "Gamebryo / Creation (BAE / BSA Browser)",
    ".ba2": "Creation Engine (BAE / BSA Browser)",
    ".img": "RenderWare GTA (IMG Tool / Alci's IMG Editor)",
    ".ras": "Remedy / Max Payne (RasMaker / QuickBMS)",
    ".mpm": "Remedy / Max Payne 2 (RasMaker / QuickBMS)",
    ".afs": "CRI / RenderWare (AFS Explorer / QuickBMS)",
    ".bif": "Infinity / Aurora / Odyssey (Near Infinity / KOTOR Tool)",
    ".erf": "Aurora / Odyssey (KOTOR Tool / QuickBMS)",
    ".hak": "Aurora / NWN (nwnexplorer / QuickBMS)",
    ".db0": "X-Ray / S.T.A.L.K.E.R. (Universal Extractor / QuickBMS)",
    ".xdb0": "X-Ray / S.T.A.L.K.E.R. (Universal Extractor / QuickBMS)",
    ".mpq": "Blizzard (Ladik's MPQ Editor)",
    ".big": "EA / Westwood C&C (FinalBIG / OS Big Editor)",
    ".mix": "Westwood (XCC Mixer)",
    ".forge": "Ubisoft Anvil (ForgeTool / QuickBMS)",
    ".bf": "Ubisoft Jade (BFExtractor / QuickBMS)",
    ".fsb": "FMOD audio bank (vgmstream / fsb_aud_extr)",
    ".fev": "FMOD events (vgmstream)",
    ".bnk": "Wwise audio bank (vgmstream / ww2ogg)",
    ".wem": "Wwise audio (vgmstream / ww2ogg)",
    ".pck": "Wwise package (vgmstream / QuickBMS)",
    ".xwb": "XACT wave bank (vgmstream / unxwb)",
    ".xsb": "XACT sound bank (vgmstream)",
    ".rib": "Miles Sound System (vgmstream / RAD Video Tools)",
    ".asi": "Miles Sound System (vgmstream)",
    ".adx": "CRI ADX audio (vgmstream)",
    ".aix": "CRI AIX audio (vgmstream)",
    ".vag": "PlayStation VAG audio (vgmstream)",
    ".xa": "PS1/PC XA audio (vgmstream)",
}


def is_zip_archive(src: Path) -> bool:
    if not src.is_file():
        return False
    if src.suffix.lower() in ARCHIVE_EXTS:
        return True
    try:
        with src.open("rb") as f:
            return f.read(4) == b"PK\x03\x04"
    except OSError:
        return False


def parse_pe_info(path: Path) -> tuple[str, set[str]] | None:
    try:
        data = path.read_bytes()
    except OSError:
        return None
    if len(data) < 0x40 or data[:2] != b"MZ":
        return None
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if pe_off + 24 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
        return None
    machine, num_sections, _, _, _, opt_size, _ = struct.unpack_from("<HHIIIHH", data, pe_off + 4)
    arch = {0x014C: "x86", 0x8664: "x64"}.get(machine, f"0x{machine:04x}")
    opt_off = pe_off + 24
    if opt_off + opt_size > len(data) or opt_size < 2:
        return arch, set()
    magic = struct.unpack_from("<H", data, opt_off)[0]
    if magic == 0x10B:
        num_rva_off, dd_off = opt_off + 92, opt_off + 96
    elif magic == 0x20B:
        num_rva_off, dd_off = opt_off + 108, opt_off + 112
    else:
        return arch, set()

    sections: list[tuple[int, int, int]] = []
    sec_off = opt_off + opt_size
    for _ in range(num_sections):
        if sec_off + 40 > len(data):
            break
        vsize, va, rsize, rptr = struct.unpack_from("<IIII", data, sec_off + 8)
        sections.append((va, max(vsize, rsize), rptr))
        sec_off += 40

    def rva_to_off(rva: int) -> int | None:
        for va, span, rptr in sections:
            if va <= rva < va + span:
                off = rptr + (rva - va)
                return off if off < len(data) else None
        return None

    def read_cstr(rva: int) -> str:
        off = rva_to_off(rva)
        if off is None:
            return ""
        end = data.find(b"\x00", off, min(len(data), off + 256))
        if end == -1:
            return ""
        return data[off:end].decode("ascii", errors="ignore").lower()

    imports: set[str] = set()
    num_rva = struct.unpack_from("<I", data, num_rva_off)[0] if num_rva_off + 4 <= len(data) else 0
    if num_rva > 1 and dd_off + 16 <= len(data):
        imp_rva, _ = struct.unpack_from("<II", data, dd_off + 8)
        off = rva_to_off(imp_rva)
        while off is not None and off + 20 <= len(data):
            orig_thunk, _, _, name_rva, first_thunk = struct.unpack_from("<IIIII", data, off)
            if orig_thunk == 0 and name_rva == 0 and first_thunk == 0:
                break
            if name_rva:
                name = read_cstr(name_rva)
                if name:
                    imports.add(name)
            off += 20
    if num_rva > 13 and dd_off + 14 * 8 <= len(data):
        del_rva, _ = struct.unpack_from("<II", data, dd_off + 13 * 8)
        off = rva_to_off(del_rva)
        while off is not None and off + 32 <= len(data):
            attrs, dll_rva, *_rest = struct.unpack_from("<IIIIIIII", data, off)
            if attrs == 0 and dll_rva == 0:
                break
            if (attrs & 1) and dll_rva:
                name = read_cstr(dll_rva)
                if name:
                    imports.add(name)
            off += 32
    return arch, imports


def inspect_ttf_coverage(path: Path) -> list[str]:
    """Return covered script tags ('Latin', 'Latin-Ext', 'Cyrillic') from a TTF/OTF Unicode cmap."""
    try:
        if path.stat().st_size > 32 * 1024 * 1024:
            return []
        data = path.read_bytes()
    except OSError:
        return []
    if len(data) < 12:
        return []
    num_tables = struct.unpack_from(">H", data, 4)[0]
    cmap_off = 0
    for i in range(num_tables):
        rec = 12 + i * 16
        if rec + 16 > len(data):
            return []
        if data[rec:rec + 4] == b"cmap":
            cmap_off = struct.unpack_from(">I", data, rec + 8)[0]
            break
    if not cmap_off or cmap_off + 4 > len(data):
        return []
    num_enc = struct.unpack_from(">H", data, cmap_off + 2)[0]
    ranges: list[tuple[int, int]] = []
    for i in range(num_enc):
        rec = cmap_off + 4 + i * 8
        if rec + 8 > len(data):
            break
        plat, enc, sub_rel = struct.unpack_from(">HHI", data, rec)
        if not ((plat == 3 and enc in (1, 10)) or plat == 0):
            continue
        sub = cmap_off + sub_rel
        if sub + 4 > len(data):
            continue
        fmt = struct.unpack_from(">H", data, sub)[0]
        if fmt == 4 and sub + 16 <= len(data):
            seg_x2 = struct.unpack_from(">H", data, sub + 6)[0]
            seg_cnt = seg_x2 // 2
            end_base = sub + 14
            start_base = end_base + seg_x2 + 2
            if start_base + seg_x2 > len(data):
                continue
            for s in range(seg_cnt):
                ec = struct.unpack_from(">H", data, end_base + s * 2)[0]
                sc = struct.unpack_from(">H", data, start_base + s * 2)[0]
                if sc <= ec and sc != 0xFFFF:
                    ranges.append((sc, ec))
        elif fmt == 12 and sub + 16 <= len(data):
            num_groups = struct.unpack_from(">I", data, sub + 12)[0]
            grp_base = sub + 16
            if grp_base + num_groups * 12 > len(data):
                continue
            for g in range(num_groups):
                sc, ec, _ = struct.unpack_from(">III", data, grp_base + g * 12)
                if sc <= ec:
                    ranges.append((sc, ec))
    if not ranges:
        return []

    def has_span(lo: int, hi: int) -> bool:
        return any(sc <= hi and ec >= lo for sc, ec in ranges)

    tags: list[str] = []
    if has_span(0x0041, 0x007A):
        tags.append("Latin")
    if has_span(0x0100, 0x017F):
        tags.append("Latin-Ext")
    if has_span(0x0410, 0x044F):
        tags.append("Cyrillic")
    return tags


def cmd_probe(args: argparse.Namespace) -> int:
    target = Path(args.target)
    all_exes: list[Path] = []
    if target.is_dir():
        all_exes = sorted(target.glob("*.exe"), key=lambda p: p.stat().st_size, reverse=True)
        if not all_exes:
            print(f"ERROR: No .exe found in {target}", file=sys.stderr)
            return 1
        exe = all_exes[0]
        game_dir = target
    elif target.is_file():
        exe = target
        game_dir = target.parent
    else:
        print(f"ERROR: Not found: {target}", file=sys.stderr)
        return 1

    exe_info = parse_pe_info(exe)
    if exe_info is None:
        print(f"ERROR: Not a valid PE binary: {exe}", file=sys.stderr)
        return 1
    arch, exe_imports = exe_info

    proxy_names = ("version.dll", "winmm.dll", "dinput8.dll")
    all_imports = set(exe_imports)
    local_dlls: set[str] = set()
    dll_dirs = [game_dir]
    for sub in ("bin", "system", "win32", "x64", "x86", "engine"):
        cand = game_dir / sub
        if cand.is_dir():
            dll_dirs.append(cand)
    for d in dll_dirs:
        for dll in sorted(d.glob("*.dll")):
            low = dll.name.lower()
            # Skip potential RetroCC proxy DLLs already sitting in the game folder so we don't report our own auto backends.
            if low in proxy_names:
                continue
            local_dlls.add(low)
            try:
                if dll.stat().st_size > 20 * 1024 * 1024:
                    continue
            except OSError:
                continue
            info = parse_pe_info(dll)
            if info:
                all_imports |= info[1]
    all_signals = all_imports | local_dlls

    proxy_hits = [p for p in proxy_names if p in exe_imports]
    proxy_transitive = [p for p in proxy_names if p in all_imports and p not in proxy_hits]
    render_map = [
        ("d3d11.dll", "DX11"), ("dxgi.dll", "DX11"), ("d3d9.dll", "DX9"),
        ("d3d8.dll", "DX8"), ("opengl32.dll", "OpenGL"), ("vulkan-1.dll", "Vulkan"),
    ]
    renders = sorted({label for dll, label in render_map if dll in all_signals})
    audio_map = [
        ("dsound.dll", "DirectSoundSensor"),
        ("openal32.dll", "OpenALSensor"), ("soft_oal.dll", "OpenALSensor"), ("wrap_oal.dll", "OpenALSensor"),
        ("xaudio2_9.dll", "XAudio2Sensor"), ("xaudio2_8.dll", "XAudio2Sensor"),
        ("xaudio2_7.dll", "XAudio2Sensor"), ("xaudio2_9redist.dll", "XAudio2Sensor"),
        ("mss32.dll", "MilesSensor (mss32.dll)"),
        ("fmod.dll", "Custom (FMOD)"), ("fmodex.dll", "Custom (FMOD)"), ("fmodstudio.dll", "Custom (FMOD)"),
        ("bass.dll", "Custom (BASS)"),
    ]
    sensors = []
    for dll, label in audio_map:
        if dll in all_signals and label not in sensors:
            sensors.append(label)
    if not sensors and "winmm.dll" in all_signals:
        sensors.append("winmm (waveOut/PlaySound - check DirectSound/custom)")

    archive_exts = set(ARCHIVE_HINTS.keys())
    movie_exts = {".bik", ".avi", ".ogv", ".smk", ".mp4", ".wmv"}
    vector_font_exts = {".ttf", ".otf"}
    bitmap_font_exts = {".fnt", ".fon"}
    archives: dict[str, int] = {}
    movies: dict[str, int] = {}
    vector_fonts: list[tuple[str, list[str]]] = []
    bitmap_fonts: dict[str, int] = {}
    pak_is_zip = False
    for p in game_dir.rglob("*"):
        if not p.is_file():
            continue
        rel = p.relative_to(game_dir)
        rel_parts = [part.lower() for part in rel.parent.parts]
        if "retrocc" in rel_parts:
            continue
        ext = p.suffix.lower()
        if ext == ".asi":
            # Only treat .asi as Miles Sound System audio/decoders inside an mss/ subfolder (other .asi files are usually mod plugins).
            if "mss" not in rel_parts:
                continue
        if ext in archive_exts:
            archives[ext] = archives.get(ext, 0) + 1
            if ext == ".pak" and not pak_is_zip and is_zip_archive(p):
                pak_is_zip = True
        elif ext in movie_exts:
            movies[ext] = movies.get(ext, 0) + 1
        elif ext in vector_font_exts:
            vector_fonts.append((rel.as_posix(), inspect_ttf_coverage(p)))
        elif ext in bitmap_font_exts:
            bitmap_fonts[ext] = bitmap_fonts.get(ext, 0) + 1

    unpack_hints: list[str] = []
    for ext in sorted(archives):
        if ext == ".pak" and pak_is_zip:
            unpack_hints.append(".pak: ZIP (dict_tool build reads directly)")
        elif ext in ARCHIVE_HINTS:
            unpack_hints.append(f"{ext}: {ARCHIVE_HINTS[ext]}")

    print(f"Target   : {exe.name} ({arch})")
    if len(all_exes) > 1:
        print(f"OtherExe : {', '.join(p.name for p in all_exes[1:])}")
    proxy_parts = []
    if proxy_hits:
        proxy_parts.append(", ".join(proxy_hits))
    if proxy_transitive:
        proxy_parts.append(f"via DLLs: {', '.join(proxy_transitive)}")
    print(f"Proxy    : {'; '.join(proxy_parts) if proxy_parts else 'none of version/winmm/dinput8 in static imports'}")
    print(f"Render   : {', '.join(renders) if renders else 'not detected in static imports'}")
    print(f"Audio    : {', '.join(sensors) if sensors else 'not detected in static imports'}")
    print(f"Archives : {', '.join(f'{k}({v})' for k, v in sorted(archives.items())) if archives else 'none'}")
    if unpack_hints:
        print(f"Unpack   : {' | '.join(unpack_hints)}")
    print(f"Movies   : {', '.join(f'{k}({v})' for k, v in sorted(movies.items())) if movies else 'none'}")
    font_parts: list[str] = []
    if vector_fonts:
        shown = sorted(vector_fonts)[:8]
        font_parts.append(
            ", ".join(f"{name} [{'/'.join(tags) if tags else 'unknown'}]" for name, tags in shown)
            + (f" (+{len(vector_fonts) - len(shown)} more)" if len(vector_fonts) > len(shown) else "")
        )
    if bitmap_fonts:
        font_parts.append(
            f"bitmap: {', '.join(f'{k}({v})' for k, v in sorted(bitmap_fonts.items()))} (use a matching TTF or default Segoe UI)"
        )
    print(f"Fonts    : {'; '.join(font_parts) if font_parts else 'none (.ttf/.otf/.fnt/.fon)'}")
    best_proxy = proxy_hits[0] if proxy_hits else (proxy_transitive[0] if proxy_transitive else "version.dll")
    proxy_rec = best_proxy.removesuffix(".dll")
    print(f"Hint     : copy games/_template -> games/<game>, PROXY {proxy_rec}, build {arch} (.\\build.bat {arch} <game>)")
    return 0
