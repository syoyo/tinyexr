#!/bin/sh
# Build the TinyEXR v3 browser viewer WASM module (MinSizeRel + -Oz).
#
# Requires the Emscripten SDK on PATH (emcmake / emcc). Override the build dir
# with BUILD_DIR=... if you like.
set -e

cd "$(dirname "$0")"

BUILD_DIR="${BUILD_DIR:-build}"

emcmake cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build "$BUILD_DIR"

# Place the modules + wasm next to index.html so they can be served directly.
cp "$BUILD_DIR/exr_viewer.mjs" "$BUILD_DIR/exr_viewer.wasm" .
cp "$BUILD_DIR/exr_transcode.mjs" "$BUILD_DIR/exr_transcode.wasm" .

echo
echo "Built exr_viewer.mjs + exr_viewer.wasm (viewer) and"
echo "      exr_transcode.mjs + exr_transcode.wasm (lazy JPEG XL transcoder)"
ls -lh exr_viewer.wasm exr_transcode.wasm
echo "Serve with:  python3 -m http.server   (then open http://localhost:8000/)"
