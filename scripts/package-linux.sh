#!/bin/bash
# Makes the .deb and the portable .tar.gz from build/twintune, in build/packages. SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
V=$(sed -n 's/^project(Twintune VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
OUT=build/packages; W=build/package-work; rm -rf "$OUT" "$W"
mkdir -p "$OUT" "$W/twintune" "$W/deb/DEBIAN" "$W/deb/usr/bin" "$W/deb/usr/share/doc/twintune"
install -m 755 -s build/twintune "$W/twintune/twintune"
cp LICENSE "$W/twintune/LICENSE.txt"; cp packaging/README-cli.txt "$W/twintune/README.txt"
tar -C "$W" --owner=0 --group=0 -czf "$OUT/twintune-cli-$V-linux-x86_64-portable.tar.gz" twintune
install -m 755 "$W/twintune/twintune" "$W/deb/usr/bin/twintune"
install -m 644 LICENSE "$W/deb/usr/share/doc/twintune/copyright"
GLIBC=$(objdump -T build/twintune | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -V | tail -1)
cat > "$W/deb/DEBIAN/control" <<CTL
Package: twintune
Version: $V
Architecture: amd64
Maintainer: Twintune contributors <noreply@github.com>
Depends: libc6 (>= $GLIBC), ffmpeg
Section: sound
Priority: optional
Homepage: https://github.com/angeloruggieri/twintune
Description: finds duplicate and similar songs by comparing their audio
 Command line version. It never modifies or deletes music files.
CTL
dpkg-deb --root-owner-group --build "$W/deb" "$OUT/twintune-cli-$V-linux-amd64.deb"
