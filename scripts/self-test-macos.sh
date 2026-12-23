#!/bin/bash
# Runs the app that will be distributed on a folder of songs and checks its report.
# Usage: self-test-macos.sh SONGS   SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")/.."
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir "$T/data" "$T/out"
dist/Twintune.app/Contents/MacOS/Twintune --data "$T/data" --self-test "$1" "$T/out" 2>/dev/null > "$T/log" &
P=$!; for _ in $(seq 180); do kill -0 $P 2>/dev/null || break; sleep 1; done
if kill -0 $P 2>/dev/null; then kill $P; cat "$T/log"; echo "the app did not finish"; exit 1; fi
cat "$T/log"
grep -q "ranked true, complete true, lost 0" "$T/log"
grep -q "opens true, closes true" "$T/log"
grep -q "unsafe 0" "$T/log"
echo "self-test passed"
