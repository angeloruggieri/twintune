#!/bin/bash
# Checks the interface in a Chrome without window. CHROME can say where it is. SPDX-License-Identifier: MIT
set -euo pipefail
cd "$(dirname "$0")"
CHROME=${CHROME:-google-chrome}
OUT=../../../build/ui-test
mkdir -p "$OUT"
for w in main settings history; do
  "$CHROME" --headless=new --user-data-dir="$PWD/$OUT/profile" --no-first-run --allow-file-access-from-files \
    --window-size=1240,740 --virtual-time-budget=20000 --dump-dom "file://$PWD/ui.html?window=$w" \
    > "$OUT/$w.html" 2> "$OUT/$w.log" || true
  result=$(grep -o 'data-result="[^"]*"' "$OUT/$w.html" | head -1 || true)
  echo "$w: ${result:-no result}"
  [ "$result" = 'data-result="PASSED"' ]
done
