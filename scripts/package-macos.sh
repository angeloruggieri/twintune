#!/bin/bash
# Makes the two downloads for macOS from dist/ (run build-macos.sh first): a disk image (.dmg) and a
# portable .zip, both in build/packages. Needs Python 3. SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
V=$(/usr/libexec/PlistBuddy -c "Print :CFBundleShortVersionString" dist/Twintune.app/Contents/Info.plist)
OUT=build/packages; W=build/package-work; NAME="twintune-$V-macos-arm64"
rm -rf "$OUT" "$W"; mkdir -p "$OUT" "$W/portable/Twintune"
codesign --verify --strict dist/Twintune.app

# Disk image: Twintune.app beside a link to the Applications folder.
if [ ! -x build/dmg-venv/bin/dmgbuild ]; then
  python3 -m venv build/dmg-venv && build/dmg-venv/bin/pip install --quiet --disable-pip-version-check dmgbuild==2.0.0
fi
swiftc -module-cache-path build/module-cache packaging/dmg_background.swift -o "$W/dmg_background" && "$W/dmg_background" "$W/background.tiff"
build/dmg-venv/bin/dmgbuild -s packaging/dmg_settings.py -D app=dist/Twintune.app -D background="$W/background.tiff" Twintune "$OUT/$NAME.dmg" >/dev/null

# Portable: the app keeps its data in the folder it is in. The command line tool is included.
P="$W/portable/Twintune"
ditto dist/Twintune.app "$P/Twintune.app"; cp dist/twintune "$P/twintune"; cp LICENSE "$P/LICENSE.txt"
cat > "$P/README.txt" <<TXT
Twintune $V, portable

Move this folder where you want to keep it, then open Terminal in it and run:

    xattr -dr com.apple.quarantine .

The app is not signed with an Apple certificate: without this step macOS blocks it. After this step
Twintune.app keeps cache, settings and history in "Twintune Data", in this folder.
To remove Twintune, delete the folder.

"twintune" is the command line version: run ./twintune --help

Italiano: sposta la cartella dove vuoi tenerla, apri il Terminale nella cartella ed esegui
il comando qui sopra. I dati restano in "Twintune Data". Per rimuovere Twintune, elimina la cartella.

https://github.com/angeloruggieri/twintune
TXT
ditto -c -k --norsrc --keepParent "$P" "$OUT/$NAME-portable.zip"
(cd "$OUT" && shasum -a 256 *.dmg *.zip > SHA256SUMS.txt && cat SHA256SUMS.txt)
