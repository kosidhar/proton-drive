#!/usr/bin/env bash
# Check a release's .deb and .rpm the way users install them (#510, #548): in clean Ubuntu 22.04 and Debian 12
# containers, `apt install ./…deb`; in Fedora, `dnf install ./…rpm` next to the packages that own the shared folders it
# puts files in, and check it owns no folder but its own. Then start the daemon, the app and the drive helper. Also
# checks that no binary needs a glibc newer than 2.35, and that Dolphin's overlay-icon plugin (#593) is in every package
# where Qt looks for it and that Qt loads it. Run it after package.sh and before publishing (see RELEASING.md).
#
# Needs docker. Pulls the official ubuntu:22.04, debian:12, debian:13 and fedora images and, inside them, packages from their
# archives.
#
# Usage: packaging/linux/verify-release.sh [version]     (default: the version in package.json)
#   IMAGES="ubuntu:22.04 ubuntu:24.04"  to check other images for the .deb
#   RPM_IMAGES="fedora:44 fedora:45"    to check other images for the .rpm
#   PLUGIN_DEB_IMAGE="debian:14"        to check Dolphin's plugin from the .deb and the tarball in another image (it needs
#                                       Qt 6.8+ and KDE Frameworks 6, so not Ubuntu 22.04 or Debian 12)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
HERE="$ROOT/packaging/linux"
DIST="$ROOT/dist/release"
GLIBC_LIMIT=2.35
VERSION="${1:-$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$ROOT/package.json")}"
DEB="kosidhar-protondrive-$VERSION-linux-amd64.deb"
RPM="kosidhar-protondrive-$VERSION-linux-x86_64.rpm"
TAR="kosidhar-protondrive-$VERSION-linux-x86_64.tar.gz"
PKGBUILD_FILE="PKGBUILD"
IMAGES="${IMAGES:-ubuntu:22.04 debian:12}"
RPM_IMAGES="${RPM_IMAGES:-fedora:latest}"
PLUGIN_DEB_IMAGE="${PLUGIN_DEB_IMAGE:-debian:13}"
TAR_DIR="kosidhar-protondrive-$VERSION-linux-x86_64"
PLUGIN_TAR_PATH="$TAR_DIR/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so"
PLUGIN_DEB_PATH=/usr/lib/x86_64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so
PLUGIN_RPM_PATH=/usr/lib64/qt6/plugins/kf6/overlayicon/protondrive_overlay.so
SKIP_LINE="Qt 6 isn't installed, so Dolphin's status icons were skipped"
# The only folders the packages may own, at 0755 (#548): every other folder belongs to the system or another package
OWN_DIRS="/usr/share/protondrive /usr/share/protondrive/tray /usr/share/licenses/kosidhar-protondrive"

if ! command -v docker >/dev/null 2>&1; then
  echo "error: docker is needed to check the release" >&2
  exit 1
fi
for pkg in "$DEB" "$RPM" "$TAR" "$PKGBUILD_FILE"; do
  if [ ! -f "$DIST/$pkg" ]; then
    echo "error: $DIST/$pkg is missing: run packaging/linux/package.sh first" >&2
    exit 1
  fi
done

failed=0

# 1. No binary in the package needs a newer glibc than the release supports
unpacked="$(mktemp -d)"
trap 'rm -rf "$unpacked"' EXIT
dpkg-deb -x "$DIST/$DEB" "$unpacked"
need="$("$HERE/glibc-min.sh" "$unpacked/usr/bin/protondrive" "$unpacked/usr/bin/protondrive-gui" "$unpacked/usr/bin/protondrive-vfs")"
if [ "$(printf '%s\n' "$need" "$GLIBC_LIMIT" | sort -V | tail -n 1)" = "$GLIBC_LIMIT" ]; then
  echo "PASS glibc: the binaries need $need (limit $GLIBC_LIMIT)"
else
  echo "FAIL glibc: the binaries need $need, newer than $GLIBC_LIMIT (was it built with --native?)"
  failed=1
fi

# 2. In each image: apt install ./…deb, then every program starts and reports this version
for image in $IMAGES; do
  echo "==> $image: installing $DEB with apt..."
  if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" -e DEBIAN_FRONTEND=noninteractive "$image" bash -c "
      set -u
      apt-get update -qq >/dev/null 2>&1 || { echo 'apt-get update failed'; exit 1; }
      apt-get install -y -qq /pkgs/$DEB >/tmp/apt.log 2>&1 || { tail -5 /tmp/apt.log; exit 1; }
      echo \"daemon: \$(protondrive --version 2>&1 | head -1)\"
      echo \"app: \$(protondrive-gui --version 2>&1 | head -1)\"
      echo \"helper: \$(protondrive-vfs --help 2>&1 | head -1)\"
      for p in fuse3; do dpkg -s \$p >/dev/null 2>&1 || echo \"missing dependency: \$p\"; done
    " 2>&1)"; then
    :
  else
    echo "FAIL $image: the install failed:"
    printf '%s\n' "$out" | sed 's/^/    /'
    failed=1
    continue
  fi
  ok=1
  grep -qx "daemon: protondrive $VERSION" <<<"$out" || ok=0
  grep -qx "app: protondrive-gui $VERSION" <<<"$out" || ok=0
  # The helper takes no --help; what matters is that it loads (no dynamic-loader or glibc error)
  grep -q "^helper: " <<<"$out" || ok=0
  if grep -qE "GLIBC_|error while loading shared libraries|missing dependency" <<<"$out"; then ok=0; fi
  if [ "$ok" = 1 ]; then
    echo "PASS $image: installed, and the daemon, the app and the drive helper start"
  else
    echo "FAIL $image:"
    failed=1
  fi
  printf '%s\n' "$out" | sed 's/^/    /'
done

# 3. In each RPM image: dnf install ./…rpm next to hicolor-icon-theme, shared-mime-info and nautilus-python, which own
# the shared folders it puts files in, so a folder it wrongly owns conflicts as it would for a user (#548); then it
# owns no folder but its own, at 0755, every RPM header and 32-bit CPIO payload mode has no stray bits that rpm-ostree
# rejects (#552), and every program starts and reports this version
for image in $RPM_IMAGES; do
  echo "==> $image: installing $RPM with dnf..."
  if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-rpm-modes.py,dst=/check-rpm-modes.py,readonly" -e RPM="$RPM" "$image" bash -c '
      set -u
      dnf install -y -q hicolor-icon-theme shared-mime-info nautilus-python >/dev/null 2>&1 || { echo "installing the shared folders owners failed"; exit 1; }
      dnf install -y "/pkgs/$RPM" >/tmp/dnf.log 2>&1 || { grep -iE "conflict|error" /tmp/dnf.log | head -8; exit 1; }
      rpm -q --qf "[%{FILEMODES:perms} %{FILENAMES}\n]" kosidhar-protondrive | awk "\$1 ~ /^d/ { print \"owns: \" \$1 \" \" \$2 }"
      rpm -qp --nosignature --qf "[mode: %{FILEMODES:octal} %{FILENAMES}\n]" "/pkgs/$RPM"
      rpm2cpio "/pkgs/$RPM" | python3 /check-rpm-modes.py || echo "cpio-bad: CPIO payload mode check failed"
      echo "daemon: $(protondrive --version 2>&1 | head -1)"
      echo "app: $(protondrive-gui --version 2>&1 | head -1)"
      echo "helper: $(protondrive-vfs --help 2>&1 | head -1)"
    ' 2>&1)"; then
    :
  else
    echo "FAIL $image: the install failed:"
    printf '%s\n' "$out" | sed 's/^/    /'
    failed=1
    continue
  fi
  ok=1
  grep -qx "daemon: protondrive $VERSION" <<<"$out" || ok=0
  grep -qx "app: protondrive-gui $VERSION" <<<"$out" || ok=0
  grep -q "^helper: " <<<"$out" || ok=0
  if grep -qE "GLIBC_|error while loading shared libraries" <<<"$out"; then ok=0; fi
  while read -r mode dir; do
    [ -n "$dir" ] || continue
    case " $OWN_DIRS " in
      *" $dir "*) [ "$mode" = drwxr-xr-x ] || { echo "    owns $dir as $mode, not 0755"; ok=0; } ;;
      *) echo "    owns a folder that isn't its own: $dir"; ok=0 ;;
    esac
  done < <(sed -n 's/^owns: //p' <<<"$out")
  # Check both the 16-bit RPM header modes and the full 32-bit CPIO payload modes (rpm-ostree rejects stray upper bits
  # such as 0x80000000 in CPIO with "invalid bits in mode", which RPMTAG_FILEMODES truncates, #552)
  mode_count=0
  while read -r oct file; do
    [ -n "$file" ] || continue
    mode_count=$((mode_count + 1))
    case "$oct" in
      40755|040755|100644|100755|120777) ;;
      *) echo "    invalid RPM header mode $oct for $file"; ok=0 ;;
    esac
  done < <(sed -n 's/^mode: //p' <<<"$out")
  if [ "$mode_count" = 0 ]; then
    echo "    no RPM file modes were reported"
    ok=0
  fi
  cpio_count="$(sed -n 's/^cpio-ok: //p' <<<"$out" | tail -n 1)"
  if [ -z "$cpio_count" ] || grep -q "^cpio-bad: " <<<"$out"; then
    sed -n 's/^cpio-bad: /    /p' <<<"$out"
    ok=0
  fi
  if [ "$ok" = 1 ]; then
    echo "PASS $image: installed with dnf next to the shared folders' owners, owns only its own folders, RPM header ($mode_count) and 32-bit CPIO ($cpio_count) modes are clean for rpm-ostree, and the daemon, the app and the drive helper start"
  else
    echo "FAIL $image:"
    failed=1
  fi
  printf '%s\n' "$out" | sed '/^mode: /d; /^cpio-ok: /d; s/^/    /'
done

# 4. Arch PKGBUILD matches this version, lists only x86_64, and points to the release tarball (#535)
pkgbuild_ok=1
if ! grep -Fqx "pkgver=$VERSION" "$DIST/$PKGBUILD_FILE"; then
  echo "FAIL PKGBUILD: pkgver does not match $VERSION"
  pkgbuild_ok=0
fi
if ! grep -Fqx "arch=('x86_64')" "$DIST/$PKGBUILD_FILE" || grep -Fq "aarch64" "$DIST/$PKGBUILD_FILE"; then
  echo "FAIL PKGBUILD: arch must list only x86_64"
  pkgbuild_ok=0
fi
if ! grep -Fqx 'source=("kosidhar-protondrive-${pkgver}-linux-${CARCH}.tar.gz")' "$DIST/$PKGBUILD_FILE"; then
  echo "FAIL PKGBUILD: source does not reference $TAR"
  pkgbuild_ok=0
fi
if [ "$pkgbuild_ok" = 1 ]; then
  echo "PASS PKGBUILD: matches $VERSION, lists only x86_64, and references $TAR"
else
  failed=1
fi

# 5. Dolphin's overlay-icon plugin (#593): in the tarball; in the .deb and the .rpm at the one folder Qt looks in, and
# Qt loads it; and the tarball's `install.sh --system` skips it without Qt, installs it with Qt, and uninstalls it
echo "==> $TAR: looking for Dolphin's plugin..."
# List first: `tar | grep -q` under pipefail fails when grep quits early and tar dies of SIGPIPE. Inside the `if`, a
# missing or corrupt tarball is a FAIL here, not an abort of the whole script. The checker's own exit is ignored in each
# container (`|| true`): a plugin-bad must reach the "Qt must load it" message, and only plugin-ok passes.
if tar_listing="$(tar -tzf "$DIST/$TAR")" && grep -Fqx "$PLUGIN_TAR_PATH" <<<"$tar_listing"; then
  echo "PASS tarball: has $PLUGIN_TAR_PATH"
else
  echo "FAIL tarball: $TAR can't be listed or $PLUGIN_TAR_PATH is missing"
  failed=1
fi

echo "==> $PLUGIN_DEB_IMAGE: installing $DEB with PyQt6 and KIOCore, to load Dolphin's plugin..."
if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-dolphin-plugin.py,dst=/check-dolphin-plugin.py,readonly" -e DEBIAN_FRONTEND=noninteractive "$PLUGIN_DEB_IMAGE" bash -c "
    set -u
    apt-get update -qq >/dev/null 2>&1 || { echo 'apt-get update failed'; exit 1; }
    apt-get install -y -qq /pkgs/$DEB python3-pyqt6 libkf6kiocore6 >/tmp/apt.log 2>&1 || { tail -5 /tmp/apt.log; exit 1; }
    dpkg -L kosidhar-protondrive | grep '/protondrive_overlay\.so\$' | sed 's/^/plugin-file: /'
    python3 /check-dolphin-plugin.py || true
  " 2>&1)"; then
  files="$(sed -n 's/^plugin-file: //p' <<<"$out")"
  if [ "$files" = "$PLUGIN_DEB_PATH" ] && grep -q "^plugin-ok: " <<<"$out"; then
    echo "PASS $PLUGIN_DEB_IMAGE: the .deb installs Dolphin's plugin at $PLUGIN_DEB_PATH, and Qt loads it"
  else
    echo "FAIL $PLUGIN_DEB_IMAGE: the .deb must hold Dolphin's plugin at $PLUGIN_DEB_PATH only, and Qt must load it:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_DEB_IMAGE: installing the .deb with PyQt6 and KIOCore failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

echo "==> $PLUGIN_DEB_IMAGE: running the tarball's install.sh --system..."
if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-dolphin-plugin.py,dst=/check-dolphin-plugin.py,readonly" -e DEBIAN_FRONTEND=noninteractive "$PLUGIN_DEB_IMAGE" bash -c "
    set -u
    tar -xzf /pkgs/$TAR -C /tmp || { echo 'extracting the tarball failed'; exit 1; }
    cd /tmp/$TAR_DIR || exit 1
    if first=\$(./install.sh --system 2>&1); then echo \"no-qt: exit 0\"; else echo \"no-qt: exit \$?\"; fi
    printf '%s\n' \"\$first\" | sed 's/^/no-qt-out: /'
    apt-get update -qq >/dev/null 2>&1 || { echo 'apt-get update failed'; exit 1; }
    apt-get install -y -qq python3-pyqt6 libkf6kiocore6 >/tmp/apt.log 2>&1 || { tail -5 /tmp/apt.log; exit 1; }
    ./install.sh --system >/tmp/install.log 2>&1 || { tail -5 /tmp/install.log; echo 'install.sh --system failed'; exit 1; }
    python3 /check-dolphin-plugin.py || true
    ./install.sh --system --uninstall >/tmp/uninstall.log 2>&1 || { tail -5 /tmp/uninstall.log; echo 'install.sh --system --uninstall failed'; exit 1; }
    if [ ! -e $PLUGIN_DEB_PATH ]; then echo plugin-removed; fi
  " 2>&1)"; then
  if grep -qx "no-qt: exit 0" <<<"$out" && grep -Fq "$SKIP_LINE" <<<"$out" \
    && grep -q "^plugin-ok: " <<<"$out" && grep -qx "plugin-removed" <<<"$out"; then
    echo "PASS $PLUGIN_DEB_IMAGE: install.sh --system skips Dolphin's plugin without Qt, installs it with Qt, and --uninstall removes it"
  else
    echo "FAIL $PLUGIN_DEB_IMAGE: install.sh --system must skip the plugin without Qt (exit 0, \"$SKIP_LINE\"), install it where Qt loads it, and --uninstall must remove it:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_DEB_IMAGE: running the tarball's installer failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

for image in $RPM_IMAGES; do
  echo "==> $image: installing $RPM with PyQt6 and KIOCore, to load Dolphin's plugin..."
  if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-dolphin-plugin.py,dst=/check-dolphin-plugin.py,readonly" -e RPM="$RPM" "$image" bash -c '
      set -u
      dnf install -y "/pkgs/$RPM" python3-pyqt6 "libKF6KIOCore.so.6()(64bit)" >/tmp/dnf.log 2>&1 || { grep -iE "conflict|error|no match" /tmp/dnf.log | head -8; exit 1; }
      rpm -ql kosidhar-protondrive | grep "/protondrive_overlay\.so\$" | sed "s/^/plugin-file: /"
      python3 /check-dolphin-plugin.py || true
    ' 2>&1)"; then
    files="$(sed -n 's/^plugin-file: //p' <<<"$out")"
    if [ "$files" = "$PLUGIN_RPM_PATH" ] && grep -q "^plugin-ok: " <<<"$out"; then
      echo "PASS $image: the .rpm installs Dolphin's plugin at $PLUGIN_RPM_PATH, and Qt loads it"
    else
      echo "FAIL $image: the .rpm must hold Dolphin's plugin at $PLUGIN_RPM_PATH only, and Qt must load it:"
      failed=1
    fi
  else
    echo "FAIL $image: installing the .rpm with PyQt6 and KIOCore failed:"
    failed=1
  fi
  printf '%s\n' "$out" | sed 's/^/    /'
done

if [ "$failed" = 0 ]; then
  echo "==> $DEB, $RPM, $TAR and $PKGBUILD_FILE (with Dolphin's plugin) are ready to publish"
else
  echo "==> do not publish $DEB, $RPM, $TAR or $PKGBUILD_FILE: see the failures above" >&2
fi
exit "$failed"
