#!/bin/sh
# Headless-browser smoke test for the WASM spectral loader.
#
# Serves a temporary directory containing exr_viewer.mjs/.wasm, the test page
# and the ColorChecker samples, runs headless Chrome and checks that every
# sample opens and decodes. Skips (exit 0) when Chrome is not installed unless
# VIEWER_REQUIRE_BROWSER=1 (CI sets it).
#
#   ./test_spectral_smoke.sh            # uses google-chrome / chromium
#   CHROME=/path/to/chrome VIEWER_REQUIRE_BROWSER=1 ./test_spectral_smoke.sh
set -eu
cd "$(dirname "$0")"

CHROME="${CHROME:-$(command -v google-chrome || command -v chromium || command -v chromium-browser || true)}"
if [ -z "$CHROME" ]; then
  if [ "${VIEWER_REQUIRE_BROWSER:-0}" = "1" ]; then
    echo "error: no Chrome/Chromium found (set CHROME=...)" >&2
    exit 1
  fi
  echo "skip: no Chrome/Chromium found (set CHROME=...)"
  exit 0
fi

TMP="$(mktemp -d)"
PORT=$(( 8700 + $$ % 200 ))
SRV=""
cleanup() {
  [ -n "$SRV" ] && kill "$SRV" 2>/dev/null || true
  rm -rf "$TMP"
}
trap cleanup EXIT INT TERM

cp exr_viewer.mjs exr_viewer.wasm exr_transcode.mjs exr_transcode.wasm \
   test/spectral_smoke.html test/polarised_spectral.exr "$TMP/"
for f in colorchecker_320x224.exr \
         colorchecker_320x224_htj2k.exr \
         colorchecker_320x224_jxl.exr \
         colorchecker_320x224_zips.exr \
         colorchecker_320x224_piz.exr \
         colorchecker_320x224_pxr24.exr \
         colorchecker_320x224_zstd.exr; do
  cp "../../data/colorchecker_spectral/$f" "$TMP/"
done

( cd "$TMP" && python3 -m http.server "$PORT" >/dev/null 2>&1 ) &
SRV=$!
sleep 1

DOM="$("$CHROME" --headless=new --no-sandbox --disable-gpu \
  --virtual-time-budget=180000 --dump-dom \
  "http://127.0.0.1:$PORT/spectral_smoke.html" 2>/dev/null || true)"

RESULT="$(printf '%s\n' "$DOM" | sed -n '/<pre id="out">/,/<\/pre>/p' \
  | sed 's/.*<pre id="out">//; s/<\/pre>.*//')"
printf '%s\n' "$RESULT"

if printf '%s\n' "$RESULT" | grep -q '^DONE$' && \
   ! printf '%s\n' "$RESULT" | grep -q '^FAIL'; then
  echo "spectral smoke: OK"
else
  echo "spectral smoke: FAILED"
  exit 1
fi
