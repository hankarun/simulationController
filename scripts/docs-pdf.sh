#!/usr/bin/env bash
# Builds the documentation and prints all pages into one PDF: build/simcontrol-docs.pdf
# Needs: pip install -r docs/requirements.txt, and Google Chrome / Chromium (or set CHROME=...).
set -euo pipefail
cd "$(dirname "$0")/.."

mkdocs build --strict

if [[ -z "${CHROME:-}" ]]; then
  for c in "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome" \
           "/Applications/Chromium.app/Contents/MacOS/Chromium" \
           "/c/Program Files/Google/Chrome/Application/chrome.exe" \
           google-chrome google-chrome-stable chromium chromium-browser msedge; do
    if [[ -x "$c" ]] || command -v "$c" >/dev/null 2>&1; then CHROME="$c"; break; fi
  done
fi
[[ -n "${CHROME:-}" ]] || { echo "Chrome/Chromium not found; set CHROME=/path/to/chrome" >&2; exit 1; }

out="$PWD/build/simcontrol-docs.pdf"
profile="$(mktemp -d)"   # clean browser profile: no extensions, no sync
rm -f "$out"

# The virtual time budget gives the mermaid diagrams time to render before printing.
# preferredColorScheme=1: light theme even when the OS is in dark mode.
"$CHROME" --headless=new --disable-gpu --no-pdf-header-footer --user-data-dir="$profile" \
  --no-first-run --no-default-browser-check --blink-settings=preferredColorScheme=1 \
  --virtual-time-budget=15000 --run-all-compositor-stages-before-draw \
  --print-to-pdf="$out" "file://$PWD/build/site/print_page/index.html" >/dev/null 2>&1 &
pid=$!
trap 'kill $pid 2>/dev/null; rm -rf "$profile"' EXIT

# Chrome sometimes keeps running after writing the PDF: wait for the file, then stop it.
for _ in $(seq 1 120); do
  if ! kill -0 $pid 2>/dev/null; then break; fi
  if [[ -s "$out" ]]; then sleep 2; break; fi
  sleep 1
done
[[ -s "$out" ]] || { echo "PDF was not written" >&2; exit 1; }
echo "PDF: $out"
