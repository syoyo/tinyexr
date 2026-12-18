#!/bin/sh
# Stage the ColorChecker spectral samples next to index.html for local testing.
# The deployed site gets them from the Pages workflow instead; spectral/ is
# gitignored.
set -e
cd "$(dirname "$0")"
mkdir -p spectral
for f in colorchecker_320x224.exr \
         colorchecker_320x224_htj2k.exr \
         colorchecker_320x224_jxl.exr \
         colorchecker_320x224_zips.exr \
         colorchecker_320x224_piz.exr \
         colorchecker_320x224_pxr24.exr \
         colorchecker_320x224_zstd.exr; do
  cp "../../data/colorchecker_spectral/$f" spectral/
done
echo "Staged $(ls spectral | wc -l) files in web/viewer/spectral/"
