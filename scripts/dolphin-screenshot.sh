#!/usr/bin/env bash
# Shows the Dolphin overlay emblems in real Dolphin 26.08 (#593), by hand (needs docker and the network).
#
#   scripts/dolphin-screenshot.sh OUTPUT_DIR
#
# Builds the plugin in the debian:13 build image (Qt 6.8, the oldest supported), then loads it into Dolphin 26.08 in
# ubuntu:26.10 (newer Qt), which also proves it loads forward. A fake daemon (scripts/dolphin-fake-daemon.py) serves
# made-up files, one per emblem; Dolphin runs on a virtual screen in icon view. Writes OUTPUT_DIR/dolphin.png and
# OUTPUT_DIR/dolphin.log (Dolphin's output with plugin debugging on). Exits non-zero if the plugin failed to load or
# no screenshot was taken. The only
# things this changes on this computer are OUTPUT_DIR (which must be new or empty) and the docker images it builds or
# pulls (protondrive-dolphin-plugin, ubuntu:26.10); the repo is mounted read-only.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT="${1:?usage: dolphin-screenshot.sh OUTPUT_DIR}"
mkdir -p "$OUT"
[[ -z "$(ls -A "$OUT")" ]] || { echo "dolphin-screenshot: $OUT is not empty; give a new or empty folder" >&2; exit 1; }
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
    for f in dolphin.png dolphin.log fake-daemon.log; do
        [[ -f /tmp/res/$f ]] && cp /tmp/res/$f /out/$f && chmod a+r /out/$f
    done
    exit ${status:-0}
'
[[ -s "$OUT/dolphin.png" ]] || { echo "dolphin-screenshot: no screenshot was taken (see $OUT/dolphin.log)" >&2; exit 1; }
# Positive evidence that the plugin loaded (Qt logs it with QT_DEBUG_PLUGINS=1), no failure for it, and that it then
# asked the fake daemon for the folder's states
LOG="$OUT/dolphin.log"
if grep -Ei "protondrive_overlay.*(cannot|can.t|fail|error|undefined|not a valid)" "$LOG" >&2; then
    echo "dolphin-screenshot: Dolphin could not load the plugin" >&2
    exit 1
fi
grep -q 'protondrive_overlay\.so" loaded library' "$LOG" \
    || { echo "dolphin-screenshot: Dolphin did not report loading the plugin (see $LOG)" >&2; exit 1; }
grep -q "GET /fm/states" "$OUT/fake-daemon.log" \
    || { echo "dolphin-screenshot: the plugin never asked the fake daemon for states (see $OUT/fake-daemon.log)" >&2; exit 1; }
echo "wrote $OUT/dolphin.png"
