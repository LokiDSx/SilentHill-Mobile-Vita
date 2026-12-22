#!/usr/bin/env bash
# Builds silent_hill_escape3d.vpk. Needs VitaSDK (with vita2d), CMake and Ninja.
#
#   ./build_vita.sh                 # build_vita/silent_hill_escape3d.vpk
#   VITASDK=/opt/vitasdk ./build_vita.sh
#
# The game code and the game data are not part of this repository. Before the build,
# run tools/recompile.py <your.apk> to turn the game library into C, and
# tools/make_data.py <your.apk> to make the data folder for the console.
set -euo pipefail
cd "$(dirname "$0")"

: "${VITASDK:=/c/vitasdk}"
export VITASDK
export PATH="$VITASDK/bin:$PATH"


# FLUXGL_DIR=/path/to/FluxGL links that vitaGL fork (libvitaGL.a + source/vitaGL.h) instead of
# the vitaGL of the VitaSDK.
cmake -G Ninja -S . -B build_vita \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release ${FLUXGL_DIR:+-DFLUXGL_DIR="$FLUXGL_DIR"}
cmake --build build_vita

ls -l build_vita/silent_hill_escape3d.vpk
