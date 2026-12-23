#!/bin/bash
# Opens both downloads made by package-macos.sh and checks what is inside. SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d); mkdir "$T/dmg"
trap 'hdiutil detach -quiet "$T/dmg" 2>/dev/null || true; rm -rf "$T"' EXIT
DMG=$(echo build/packages/*.dmg); ZIP=$(echo build/packages/*.zip)
(cd build/packages && shasum -a 256 -c SHA256SUMS.txt)
hdiutil attach -quiet -nobrowse -readonly -mountpoint "$T/dmg" "$DMG"
ditto -x -k "$ZIP" "$T/zip"
APP1="$T/dmg/Twintune.app"; APP2="$T/zip/Twintune/Twintune.app"
for a in "$APP1" "$APP2"; do
  codesign --verify --strict "$a"
  test "$(lipo -archs "$a/Contents/MacOS/Twintune")" = arm64
done
diff -r "$APP1" "$APP2"
test "$(readlink "$T/dmg/Applications")" = /Applications
test -s "$T/dmg/.DS_Store"
"$T/zip/Twintune/twintune" --help >/dev/null
echo "packages are correct"
