#!/usr/bin/env bash
# Shows the Dolphin overlay emblems in real Dolphin 26.08 (#593), by hand (needs docker and the network).
#
#   scripts/dolphin-screenshot.sh OUTPUT_DIR
#
# Builds the plugin in the debian:13 build image (Qt 6.8, the oldest supported), then loads it into Dolphin 26.08 in
# ubuntu:26.10 (newer Qt), which also proves it loads forward. A fake daemon (scripts/dolphin-fake-daemon.py) serves
# made-up files, one per emblem; Dolphin runs on a virtual screen in icon view. Writes OUTPUT_DIR/dolphin.png and
# OUTPUT_DIR/dolphin.log (Dolphin's output with plugin debugging on). Exits non-zero if the plugin failed to load or
# no screenshot was taken. Nothing on this computer changes except OUTPUT_DIR; the repo is mounted read-only.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:?usage: dolphin-screenshot.sh OUTPUT_DIR}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
IMAGE="${DOLPHIN_IMAGE:-ubuntu:26.10}"

echo "== building the plugin (debian:13)"
docker build -q -t protondrive-dolphin-plugin \
  -f "$ROOT/packaging/linux/build-env/dolphin-plugin.Dockerfile" "$ROOT/packaging/linux/build-env" >/dev/null
docker run --rm --network none --user "$(id -u):$(id -g)" -v "$ROOT:/src:ro" -v "$OUT:/out" -e HOME=/tmp \
  protondrive-dolphin-plugin bash -euo pipefail -c '
    cmake -S /src/linux/dolphin/overlay -B /tmp/build -DCMAKE_BUILD_TYPE=Release >/dev/null
    cmake --build /tmp/build -j --target protondrive_overlay
    cp "$(find /tmp/build -name protondrive_overlay.so | head -n1)" /out/protondrive_overlay.so
  '

rm -f "$OUT/dolphin.png" "$OUT/dolphin.log"
echo "== running Dolphin ($IMAGE)"
docker run --rm -v "$ROOT:/src:ro" -v "$OUT:/out" -e DEBIAN_FRONTEND=noninteractive "$IMAGE" bash -euo pipefail -c '
    apt-get update -qq
    apt-get install -y -qq --no-install-recommends dolphin xvfb xauth imagemagick xdotool breeze-icon-theme qt6-svg-plugins python3 \
        dbus-x11 libgl1-mesa-dri >/dev/null
    # Qt 6 plugin folder (the Ubuntu packages put it under the multiarch lib folder, and carry no qtpaths)
    PLUGINS="$(find /usr/lib -maxdepth 3 -type d -path "*/qt6/plugins" | head -n1)"
    [[ -n "$PLUGINS" ]] || { echo "no Qt 6 plugin folder found" >&2; exit 1; }
    echo "Qt plugins: $PLUGINS"
    install -D -m644 /out/protondrive_overlay.so "$PLUGINS/kf6/overlayicon/protondrive_overlay.so"
    install -d /usr/share/icons/hicolor/scalable/emblems
    install -m644 /src/linux/icons/emblems/emblem-protondrive-*.svg /usr/share/icons/hicolor/scalable/emblems/
    gtk-update-icon-cache -f /usr/share/icons/hicolor 2>/dev/null || true

    install -d -m777 /tmp/res
    useradd -m -s /bin/bash u
    UID_U="$(id -u u)"
    install -d -m700 -o u -g u "/run/user/$UID_U"
    cp /src/scripts/dolphin-fake-daemon.py /tmp/fake-daemon.py
    cp /src/scripts/dolphin-inner.sh /tmp/inner.sh
    chmod 755 /tmp/inner.sh /tmp/fake-daemon.py
    su u -c "XDG_RUNTIME_DIR=/run/user/$UID_U /tmp/inner.sh" || status=$?
    cp /tmp/res/* /out/ 2>/dev/null || true
    chmod a+r /out/* 2>/dev/null || true
    exit ${status:-0}
'
[[ -s "$OUT/dolphin.png" ]] || { echo "dolphin-screenshot: no screenshot was taken (see $OUT/dolphin.log)" >&2; exit 1; }
if grep -Eiq "protondrive_overlay[^\n]*(fail|error|cannot|undefined)|(fail|error|cannot|undefined)[^\n]*protondrive_overlay" "$OUT/dolphin.log"; then
    echo "dolphin-screenshot: Dolphin could not load the plugin:" >&2
    grep -Ei "protondrive_overlay" "$OUT/dolphin.log" | head -n 10 >&2
    exit 1
fi
grep -q "protondrive_overlay" "$OUT/dolphin.log" || { echo "dolphin-screenshot: Dolphin never looked at the plugin" >&2; exit 1; }
echo "wrote $OUT/dolphin.png"
