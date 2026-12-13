#!/usr/bin/env bash
# Copy the freshly built mod into the game. Run from Git Bash, with the game closed.
#   ./tools/install.sh
# Game somewhere else? Set GGST_WIN64 first:
#   GGST_WIN64="/d/SteamLibrary/steamapps/common/GUILTY GEAR STRIVE/RED/Binaries/Win64" ./tools/install.sh
set -euo pipefail

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GAME="${GGST_WIN64:-/c/Program Files (x86)/Steam/steamapps/common/GUILTY GEAR STRIVE/RED/Binaries/Win64}"
BIN="$REPO/build/Game__Shipping__Win64/bin"

SRC_UE4SS="$BIN/UE4SS.dll"
SRC_PROXY="$BIN/dwmapi.dll"
SRC_MOD="$REPO/build/StriveFrameData/Game__Shipping__Win64/StriveFrameData.dll"

if [[ ! -f "$GAME/GGST-Win64-Shipping.exe" ]]; then
  echo "Can't find the game in: $GAME" >&2
  echo "Set GGST_WIN64 to your ...\\RED\\Binaries\\Win64 folder (see the comment at the top of this script)." >&2
  exit 1
fi

# the DLLs are locked while the game runs
if tasklist //FI "IMAGENAME eq GGST-Win64-Shipping.exe" 2>/dev/null | grep -qi "GGST-Win64-Shipping.exe"; then
  echo "Guilty Gear Strive is running. Close it first." >&2
  exit 1
fi

for f in "$SRC_UE4SS" "$SRC_MOD"; do
  if [[ ! -f "$f" ]]; then
    echo "Missing build output: $f" >&2
    echo "Build first: cmake --build build --config Game__Shipping__Win64 --target StriveFrameData" >&2
    exit 1
  fi
done

copy() {
  local src="$1" dst="$2"
  mkdir -p "$(dirname "$dst")"
  if ! cp -f "$src" "$dst" 2>/dev/null; then
    echo "Could not write $dst" >&2
    echo "If this is a permissions error, run Git Bash as administrator (Program Files is protected)." >&2
    exit 1
  fi
  echo "  $(basename "$src") -> $dst"
}

# only on a fresh install: never overwrite the user's loader or settings
copy_if_missing() {
  local src="$1" dst="$2"
  if [[ -f "$dst" ]]; then return; fi
  if [[ ! -f "$src" ]]; then
    echo "Missing $src (needed for a fresh install)" >&2
    exit 1
  fi
  copy "$src" "$dst"
}

echo "Installing into $GAME:"
copy "$SRC_UE4SS" "$GAME/UE4SS.dll"
copy "$SRC_MOD" "$GAME/Mods/StriveFrameViewer/dlls/main.dll"
copy_if_missing "$SRC_PROXY" "$GAME/dwmapi.dll"
copy_if_missing "$REPO/prereqs/UE4SS-settings.ini" "$GAME/UE4SS-settings.ini"
copy_if_missing "$REPO/prereqs/mods.txt" "$GAME/Mods/mods.txt"

if ! grep -q "StriveFrameViewer *: *1" "$GAME/Mods/mods.txt" 2>/dev/null; then
  echo "Note: Mods/mods.txt doesn't have 'StriveFrameViewer : 1', so UE4SS won't load the mod." >&2
fi
echo "Done."
