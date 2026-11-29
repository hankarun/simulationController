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
trap 'rm -rf "$profile"' EXIT
# The virtual time budget gives the mermaid diagrams time to render before printing.
# preferredColorScheme=1: light theme even when the OS is in dark mode.
"$CHROME" --headless=new --disable-gpu --no-pdf-header-footer --user-data-dir="$profile" \
  --no-first-run --blink-settings=preferredColorScheme=1 \
  --virtual-time-budget=15000 --run-all-compositor-stages-before-draw \
  --print-to-pdf="$out" "file://$PWD/build/site/print_page/index.html" 2>/dev/null
echo "PDF: $out"
