#!/usr/bin/env bash
# Builds the Dolphin overlay plugin and runs its tests in a container (needs docker). Exits non-zero on any failure.
# The repo is mounted read-only and the build folder lives inside the container.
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
