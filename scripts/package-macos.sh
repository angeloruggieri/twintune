#!/bin/bash
# Makes the two downloads for macOS from dist/ (run build-macos.sh first): an installer (.pkg) and a
# portable .zip, both in build/packages. SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
V=$(/usr/libexec/PlistBuddy -c "Print :CFBundleShortVersionString" dist/Twintune.app/Contents/Info.plist)
OUT=build/packages; W=build/package-work; NAME="twintune-$V-macos-arm64"
rm -rf "$OUT" "$W"; mkdir -p "$OUT" "$W/root" "$W/portable/Twintune" "$W/resources"
codesign --verify --strict dist/Twintune.app

# Installer: Twintune.app in /Applications.
ditto dist/Twintune.app "$W/root/Twintune.app"
# Not relocatable: otherwise the Installer would replace any other copy of the app it finds on the disk.
cat > "$W/components.plist" <<XML
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><array><dict>
  <key>RootRelativeBundlePath</key><string>Twintune.app</string>
  <key>BundleIsRelocatable</key><false/>
  <key>BundleIsVersionChecked</key><false/>
  <key>BundleHasStrictIdentifier</key><true/>
  <key>BundleOverwriteAction</key><string>upgrade</string>
</dict></array></plist>
XML
pkgbuild --root "$W/root" --component-plist "$W/components.plist" --identifier org.twintune.app \
  --version "$V" --install-location /Applications "$W/Twintune.pkg" >/dev/null
cp LICENSE "$W/resources/LICENSE.txt"
cat > "$W/distribution.xml" <<XML
<?xml version="1.0" encoding="utf-8"?>
<installer-gui-script minSpecVersion="2">
  <title>Twintune $V</title>
  <license file="LICENSE.txt"/>
  <options customize="never" require-scripts="false" hostArchitectures="arm64" rootVolumeOnly="true"/>
  <volume-check><allowed-os-versions><os-version min="14.0"/></allowed-os-versions></volume-check>
  <choices-outline><line choice="app"/></choices-outline>
  <choice id="app" title="Twintune"><pkg-ref id="org.twintune.app"/></choice>
  <pkg-ref id="org.twintune.app" version="$V">Twintune.pkg</pkg-ref>
</installer-gui-script>
XML
productbuild --distribution "$W/distribution.xml" --resources "$W/resources" --package-path "$W" "$OUT/$NAME.pkg" >/dev/null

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
(cd "$OUT" && shasum -a 256 *.pkg *.zip > SHA256SUMS.txt && cat SHA256SUMS.txt)
