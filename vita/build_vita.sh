#!/usr/bin/env bash
# Builds silent_hill_orphan.vpk. Needs VitaSDK (with vita2d), CMake and Ninja.
#
#   ./build_vita.sh                 # build_vita/silent_hill_orphan.vpk
#   VITASDK=/opt/vitasdk ./build_vita.sh
#
# The game data is not part of the package: the folder made by tools/make_data.py
# goes to ux0:data/SilentHillOrphan on the console.
set -euo pipefail
cd "$(dirname "$0")"

: "${VITASDK:=/c/vitasdk}"
export VITASDK
export PATH="$VITASDK/bin:$PATH"

python3 tools/make_icon.py 2>/dev/null || true

cmake -G Ninja -S . -B build_vita \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build_vita

ls -l build_vita/silent_hill_orphan.vpk
