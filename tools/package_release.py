"""Build the Situation Library release zip from the current build output.

Run from the repo, after building (see docs/SETUP.md):
    python tools/package_release.py

Writes Packages/SituationLibrary-<version>.zip (+ a .sha256 file). The zip unpacks straight into the game's Win64 folder.
"""
import hashlib
import re
import sys
import zipfile
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
BUILD_BIN = REPO / "build" / "Game__Shipping__Win64" / "bin"
MOD_DLL = REPO / "build" / "StriveFrameData" / "Game__Shipping__Win64" / "StriveFrameData.dll"
SOURCES = REPO / "StriveFrameData"
COMPANION = REPO / "tools" / "companion"
COMPANION_SKIP = {"companion_config.json", "__pycache__"}


def fail(msg):
    sys.exit(f"package_release: {msg}")


def read_version():
    header = (SOURCES / "include" / "version.h").read_text(encoding="utf-8")
    m = re.search(r'#define SITUATION_LIBRARY_VERSION "([^"]+)"', header)
    if not m:
        fail("no SITUATION_LIBRARY_VERSION in StriveFrameData/include/version.h")
    version = m.group(1)
    server = (COMPANION / "server.py").read_text(encoding="utf-8")
    m = re.search(r'^VERSION = "([^"]+)"', server, re.M)
    if not m or m.group(1) != version:
        fail(f"companion server.py VERSION is {m.group(1) if m else 'missing'}, version.h says {version}: make them match")
    return version


def check_build_is_current():
    """Refuse to package a DLL older than the newest source file: it would ship without the latest changes."""
    newest = max(p.stat().st_mtime for p in SOURCES.rglob("*") if p.suffix in {".cpp", ".h", ".hpp"} or p.name == "CMakeLists.txt")
    if MOD_DLL.stat().st_mtime < newest:
        fail(f"{MOD_DLL.name} is older than the source. Rebuild first:\n"
             "  cmake --build build --config Game__Shipping__Win64 --target StriveFrameData")


def main():
    version = read_version()
    files = {  # path in zip -> source
        "dwmapi.dll": BUILD_BIN / "dwmapi.dll",
        "UE4SS.dll": BUILD_BIN / "UE4SS.dll",
        "UE4SS-settings.ini": REPO / "prereqs" / "UE4SS-settings.ini",
        "Mods/mods.txt": REPO / "prereqs" / "mods.txt",
        "Mods/StriveFrameViewer/dlls/main.dll": MOD_DLL,
        "Situation Library README.txt": REPO / "docs" / "RELEASE_README.txt",
    }
    for arc, src in files.items():
        if not src.is_file():
            fail(f"missing {src} (needed for {arc}). Build first, see docs/SETUP.md")
    check_build_is_current()

    for src in sorted(COMPANION.rglob("*")):
        rel = src.relative_to(COMPANION)
        if src.is_file() and not (COMPANION_SKIP & set(rel.parts)) and src.suffix != ".pyc":
            files[f"StriveFrameViewer_companion/{rel.as_posix()}"] = src

    out_dir = REPO / "Packages"
    out_dir.mkdir(exist_ok=True)
    out = out_dir / f"SituationLibrary-{version}.zip"
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        for arc, src in files.items():
            z.write(src, arc)

    digest = hashlib.sha256(out.read_bytes()).hexdigest()
    (out_dir / f"{out.name}.sha256").write_text(f"{digest}  {out.name}\n", encoding="utf-8")
    print(f"Wrote {out} ({out.stat().st_size // 1024} KB, {len(files)} files)")
    print(f"SHA-256 {digest}")


if __name__ == "__main__":
    main()
