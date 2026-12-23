#!/bin/bash
# Opens both downloads made by package-macos.sh and checks what is inside. SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
PKG=$(echo build/packages/*.pkg); ZIP=$(echo build/packages/*.zip)
(cd build/packages && shasum -a 256 -c SHA256SUMS.txt)
pkgutil --expand-full "$PKG" "$T/pkg"
ditto -x -k "$ZIP" "$T/zip"
APP1="$T/pkg/Twintune.pkg/Payload/Twintune.app"; APP2="$T/zip/Twintune/Twintune.app"
for a in "$APP1" "$APP2"; do
  codesign --verify --strict "$a"
  test "$(lipo -archs "$a/Contents/MacOS/Twintune")" = arm64
done
diff -r "$APP1" "$APP2"
grep -q 'install-location="/Applications"' "$T/pkg/Twintune.pkg/PackageInfo"
# An empty <relocate/> means that the app always goes to /Applications.
if grep -A3 '<relocate' "$T/pkg/Twintune.pkg/PackageInfo" | grep -q 'bundle id'; then echo "the installer could move the app"; exit 1; fi
"$T/zip/Twintune/twintune" --help >/dev/null
echo "packages are correct"
