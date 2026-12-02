#!/usr/bin/env bash
# Build Dolphin's status icons plugin (linux/dolphin/overlay, C++) twice: for Plasma 6 (Qt 6, KF6) into
# release/protondrive_overlay.so, packaged under usr/lib/qt6/plugins/kf6/overlayicon/, and for Plasma 5 (Qt 5, KF5,
# #617) into release/protondrive_overlay_kf5.so, packaged under usr/lib/qt5/plugins/kf5/overlayicon/. package.sh
# strips them, and runs this after the release binaries.
#
# Needs docker. Each is built and tested (ctest) in its own container, offline, as the calling user, with the
# repository mounted read-only, and copied out only when its tests pass: Plasma 6 in Debian 13
# (build-env/dolphin-plugin.Dockerfile), Plasma 5 in Ubuntu 22.04 (build-env/dolphin-plugin-kf5.Dockerfile).
#
#   --native   build the Plasma 6 one on this machine instead, for local testing. Without KF6 KIO's headers this warns,
#              removes any old release/protondrive_overlay.so and exits 0, so the packages go without the plugin. It
#              never builds the Plasma 5 one, and removes any old release/protondrive_overlay_kf5.so.
#
# Usage: packaging/linux/build-dolphin-plugin.sh [--native]
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="$ROOT/linux/dolphin/overlay"
OUT="$ROOT/release"
CMAKE_ARGS=(-DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON)

case "${1:-}" in
  "") NATIVE=0 ;;
  --native) NATIVE=1 ;;
  *) echo "unknown argument: $1" >&2; exit 2 ;;
esac

mkdir -p "$OUT"

if [ "$NATIVE" = 1 ]; then
  rm -f "$OUT/protondrive_overlay_kf5.so"
  BUILD="$SRC/build-native"
  if ! command -v cmake >/dev/null 2>&1 || ! cmake -S "$SRC" -B "$BUILD" "${CMAKE_ARGS[@]}" >/dev/null 2>&1; then
    echo "warning: KF6 KIO's headers aren't on this machine, so the packages won't have Dolphin's status icons" \
      "(--native is for local testing only)" >&2
    rm -f "$OUT/protondrive_overlay.so"
    exit 0
  fi
  cmake --build "$BUILD" -j
  ctest --test-dir "$BUILD" --output-on-failure
  install -m644 "$BUILD/protondrive_overlay.so" "$OUT/protondrive_overlay.so"
  exit 0
fi

if ! command -v docker >/dev/null 2>&1; then
  echo "error: docker is needed to build Dolphin's status icons plugin" >&2
  exit 1
fi

echo "==> Preparing the Debian 13 plugin build image (protondrive-dolphin-plugin)..."
docker build -q -t protondrive-dolphin-plugin \
  -f "$ROOT/packaging/linux/build-env/dolphin-plugin.Dockerfile" "$ROOT/packaging/linux/build-env"

echo "==> Building and testing Dolphin's status icons plugin in Debian 13..."
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$ROOT:/src:ro" -v "$OUT:/out" -e HOME=/tmp \
  protondrive-dolphin-plugin \
  bash -euo pipefail -c '
    cmake -S /src/linux/dolphin/overlay -B /tmp/build -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
    cmake --build /tmp/build -j
    ctest --test-dir /tmp/build --output-on-failure
    install -m644 /tmp/build/protondrive_overlay.so /out/protondrive_overlay.so
  '

echo "==> Preparing the Ubuntu 22.04 plugin build image for Plasma 5 (protondrive-dolphin-plugin-kf5)..."
docker build -q -t protondrive-dolphin-plugin-kf5 \
  -f "$ROOT/packaging/linux/build-env/dolphin-plugin-kf5.Dockerfile" "$ROOT/packaging/linux/build-env"
echo "==> Building and testing Dolphin's status icons plugin for Plasma 5 in Ubuntu 22.04..."
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$ROOT:/src:ro" -v "$OUT:/out" -e HOME=/tmp \
  protondrive-dolphin-plugin-kf5 \
  bash -euo pipefail -c '
    cmake -S /src/linux/dolphin/overlay -B /tmp/build -DQT_MAJOR_VERSION=5 -DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
    cmake --build /tmp/build -j
    ctest --test-dir /tmp/build --output-on-failure
    install -m644 /tmp/build/protondrive_overlay.so /out/protondrive_overlay_kf5.so
  '
