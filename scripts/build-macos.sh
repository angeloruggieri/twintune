#!/bin/bash
# Builds dist/Twintune.app and dist/twintune for Apple Silicon. Only the Command Line Tools and
# CMake are needed; every intermediate file stays inside build/. SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
B=build/release; APP=build/Twintune.app; MC="$PWD/build/module-cache"
cmake -S . -B $B -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0 >/dev/null
cmake --build $B -j
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
swiftc -O -swift-version 5 -parse-as-library -target arm64-apple-macos14.0 -module-cache-path "$MC" -I core/include \
  app/macos/{Support,Model,Compare,History,Artwork,Table,Groups,Views,Inspector,Preferences,TouchBar,Shell,Windows}.swift $B/libtwintune_core.a -lc++ -lsqlite3 \
  -framework AudioToolbox -framework CoreFoundation -o "$APP/Contents/MacOS/Twintune"
cp app/macos/Info.plist "$APP/Contents/Info.plist"
# One version for everything: the one in CMakeLists.txt.
V=$(sed -n 's/^project(Twintune VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
for k in CFBundleShortVersionString CFBundleVersion; do /usr/libexec/PlistBuddy -c "Set :$k $V" "$APP/Contents/Info.plist"; done
if [ ! -f build/AppIcon.icns ]; then
  swiftc -module-cache-path "$MC" app/macos/make_icon.swift -o build/make_icon
  build/make_icon build/AppIcon.iconset && iconutil -c icns build/AppIcon.iconset -o build/AppIcon.icns
fi
cp build/AppIcon.icns "$APP/Contents/Resources/"
codesign --force --sign - "$APP"
# Replaced only once complete, as new files: a running copy keeps working until it is reopened.
mkdir -p dist; rm -rf dist/Twintune.app dist/twintune
mv "$APP" dist/; cp $B/twintune dist/twintune
echo "Built dist/Twintune.app"
