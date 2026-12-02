#!/usr/bin/env bash
# Builds the Dolphin overlay plugin and runs its tests in containers (needs docker): for Plasma 6 (Qt 6, KF6) in
# Debian 13, then for Plasma 5 (Qt 5, KF5, #617) in Ubuntu 22.04. Exits non-zero on any failure.
# The repo is mounted read-only and each build folder lives inside its container.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)"

docker build -q -t protondrive-dolphin-plugin \
  -f "$ROOT/packaging/linux/build-env/dolphin-plugin.Dockerfile" "$ROOT/packaging/linux/build-env"
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$ROOT:/src:ro" -e HOME=/tmp protondrive-dolphin-plugin \
  bash -euo pipefail -c '
    cmake -S /src/linux/dolphin/overlay -B /tmp/build -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
    cmake --build /tmp/build -j
    ctest --test-dir /tmp/build --output-on-failure
  '

docker build -q -t protondrive-dolphin-plugin-kf5 \
  -f "$ROOT/packaging/linux/build-env/dolphin-plugin-kf5.Dockerfile" "$ROOT/packaging/linux/build-env"
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$ROOT:/src:ro" -e HOME=/tmp protondrive-dolphin-plugin-kf5 \
  bash -euo pipefail -c '
    cmake -S /src/linux/dolphin/overlay -B /tmp/build -DQT_MAJOR_VERSION=5 -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
    cmake --build /tmp/build -j
    ctest --test-dir /tmp/build --output-on-failure
  '
