#!/usr/bin/env bash
# Build & package a portable Windows x64 bundle (holo_studio.exe + GTK3/Cairo DLLs + presets).
# Run inside an MSYS2 UCRT64 shell on Windows:
#   pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-gtk3 \
#                      mingw-w64-ucrt-x86_64-pkgconf make zip
#   bash scripts/build_windows.sh
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT_DIR"

if [[ "${MSYSTEM:-}" != "UCRT64" && "${MSYSTEM:-}" != "MINGW64" ]]; then
  echo "error: run this script inside an MSYS2 UCRT64 (recommended) or MINGW64 shell" >&2
  exit 1
fi

PREFIX="${MINGW_PREFIX:-/ucrt64}"
DIST_DIR="$ROOT_DIR/dist/holo_studio-windows-x64"
ZIP_OUT="$ROOT_DIR/dist/holo_studio-windows-x64.zip"

echo "[1/5] Building holo_studio.exe..."
make clean
make

echo "[2/5] Running headless self-test..."
TMP_TEST="$(mktemp -d)"
trap 'rm -rf "$TMP_TEST"' EXIT
./holo_studio.exe --self-test "$TMP_TEST"

echo "[3/5] Collecting runtime DLLs into $DIST_DIR..."
rm -rf "$DIST_DIR"
mkdir -p "$DIST_DIR"
cp holo_studio.exe "$DIST_DIR/"
cp holocall.py studio.html README.md THIRD_PARTY_LICENSES.md "$DIST_DIR/"
cp -r presets "$DIST_DIR/"
cp -r icon_packs "$DIST_DIR/"

# Copy every non-Windows system DLL required by holo_studio.exe (transitively)
ldd holo_studio.exe | awk -v pref="$PREFIX" '
  /=>/ {
    p = $3
    if (tolower(substr(p, 1, length(pref))) == tolower(pref)) print p
  }
' | sort -u | while IFS= read -r dll; do
  cp -u "$dll" "$DIST_DIR/"
done

echo "[4/5] Copying GTK3 schemas, gdk-pixbuf loaders, and icons..."
mkdir -p "$DIST_DIR/share/glib-2.0/schemas"
cp "$PREFIX/share/glib-2.0/schemas/gschemas.compiled" "$DIST_DIR/share/glib-2.0/schemas/"

# Minimal icon theme so GTK3 file dialogs/buttons render cleanly
if [[ -d "$PREFIX/share/icons/Adwaita" ]]; then
  mkdir -p "$DIST_DIR/share/icons"
  cp -r "$PREFIX/share/icons/Adwaita" "$DIST_DIR/share/icons/"
fi
if [[ -d "$PREFIX/share/icons/hicolor" ]]; then
  mkdir -p "$DIST_DIR/share/icons"
  cp -r "$PREFIX/share/icons/hicolor" "$DIST_DIR/share/icons/"
fi

# gdk-pixbuf loaders & cache
PIXBUF_DIR="$(find "$PREFIX/lib/gdk-pixbuf-2.0" -maxdepth 2 -name loaders -type d | head -n 1 || true)"
if [[ -n "$PIXBUF_DIR" ]]; then
  REL_PIX="${PIXBUF_DIR#"$PREFIX/"}"
  mkdir -p "$DIST_DIR/$(dirname "$REL_PIX")"
  cp -r "$PIXBUF_DIR" "$DIST_DIR/$REL_PIX"
  if [[ -f "$(dirname "$PIXBUF_DIR")/loaders.cache" ]]; then
    cp "$(dirname "$PIXBUF_DIR")/loaders.cache" "$DIST_DIR/$(dirname "$REL_PIX")/"
  fi
fi

# Optional: include gspawn helper required by GLib GSubprocess on Windows
for helper in gspawn-win64-helper.exe gspawn-win64-helper-console.exe; do
  if [[ -f "$PREFIX/bin/$helper" ]]; then
    cp "$PREFIX/bin/$helper" "$DIST_DIR/"
  fi
done

echo "[5/5] Creating portable archive $ZIP_OUT..."
rm -f "$ZIP_OUT"
(cd "$ROOT_DIR/dist" && zip -qr "$(basename "$ZIP_OUT")" "$(basename "$DIST_DIR")")

echo "Done! Portable Windows build ready at: $ZIP_OUT"
