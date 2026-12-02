#!/usr/bin/env bash
# Build Dolphin's status icons plugin (linux/dolphin/overlay, C++/Qt 6/KF6) and copy it to
# release/protondrive_overlay.so, stripped later by package.sh and packaged under usr/lib/qt6/plugins/kf6/overlayicon/.
# package.sh runs this after the release binaries.
#
# Needs docker. The plugin is built and tested (ctest) in a Debian 13 container (build-env/dolphin-plugin.Dockerfile),
# offline, as the calling user, with the repository mounted read-only, and copied out only when the tests pass.
#
#   --native   build it on this machine instead, for local testing. Without KF6 KIO's headers this warns,
#              removes any old release/protondrive_overlay.so and exits 0, so the packages go without the plugin.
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
