#!/usr/bin/env bash
# Check a release's .deb and .rpm the way users install them (#510, #548): in clean Ubuntu 22.04 and Debian 12
# containers, `apt install ./…deb`; in Fedora, `dnf install ./…rpm` next to the packages that own the shared folders it
# puts files in, and check it owns no folder but its own. Then start the daemon, the app and the drive helper. Also
# checks that no binary needs a glibc newer than 2.35, and that Dolphin's overlay-icon plugin (#593) is in every package
# where Qt looks for it and that Qt loads it, also from the tarball's `install.sh --user` and the AppImage's AppRun,
# which install it for one user with a login script. Its Plasma 5 build (#617) gets the same checks in Debian 12, with
# Qt 5. First of all it checks that the release is signed (#523): SHA256SUMS.asc with the release key, and the .rpm,
# whose signature Fedora's rpm checks. Run it after package.sh and sign-release.sh, before publishing (see RELEASING.md).
#
# Needs docker. Pulls the official ubuntu:22.04, debian:12, debian:13 and fedora images and, inside them, packages from their
# archives.
#
# Usage: packaging/linux/verify-release.sh [--unsigned] [version]     (default: the version in package.json)
#   --unsigned                          skip the signature checks, for a development build that isn't signed: the run
#                                       then ends with "checked, but unsigned: don't publish". Never for a release
#   IMAGES="ubuntu:22.04 ubuntu:24.04"  to check other images for the .deb
#   RPM_IMAGES="fedora:44 fedora:45"    to check other images for the .rpm
#   PLUGIN_DEB_IMAGE="debian:14"        to check Dolphin's plugin from the .deb and the tarball in another image (it needs
#                                       Qt 6.8+ and KDE Frameworks 6, so not Ubuntu 22.04 or Debian 12). The tarball's
#                                       `install.sh --user` and the AppImage run there too, as a user
#   PLUGIN_KF5_IMAGE="ubuntu:24.04"     to check the Plasma 5 plugin (Qt 5.15+ and KDE Frameworks 5) in another image
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
HERE="$ROOT/packaging/linux"
DIST="$ROOT/dist/release"
GLIBC_LIMIT=2.35
# shellcheck source=release-key.sh
. "$HERE/release-key.sh"
UNSIGNED=0
VERSION=""
for arg in "$@"; do
  case "$arg" in
    --unsigned) UNSIGNED=1 ;;
    -*)
      echo "error: unknown option $arg" >&2
      exit 1
      ;;
    *) VERSION="$arg" ;;
  esac
done
VERSION="${VERSION:-$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$ROOT/package.json")}"
DEB="kosidhar-protondrive-$VERSION-linux-amd64.deb"
RPM="kosidhar-protondrive-$VERSION-linux-x86_64.rpm"
TAR="kosidhar-protondrive-$VERSION-linux-x86_64.tar.gz"
APPIMAGE_FILE="kosidhar-protondrive-$VERSION-linux-x86_64.AppImage"
PKGBUILD_FILE="PKGBUILD"
IMAGES="${IMAGES:-ubuntu:22.04 debian:12}"
RPM_IMAGES="${RPM_IMAGES:-fedora:latest}"
PLUGIN_DEB_IMAGE="${PLUGIN_DEB_IMAGE:-debian:13}"
TAR_DIR="kosidhar-protondrive-$VERSION-linux-x86_64"
PLUGIN_TAR_PATH="$TAR_DIR/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so"
PLUGIN_DEB_PATH=/usr/lib/x86_64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so
PLUGIN_RPM_PATH=/usr/lib64/qt6/plugins/kf6/overlayicon/protondrive_overlay.so
LOGIN_SCRIPT_TAR_PATH="$TAR_DIR/share/protondrive/protondrive-qt-plugins.sh"
USER_PLUGIN_REL=.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so
USER_SCRIPT_REL=.config/plasma-workspace/env/protondrive-qt-plugins.sh
KF6_PACKAGES="python3-pyqt6 libkf6kiocore6"
# The Plasma 5 build (#617): Qt 5's folders, checked in Debian 12 with PyQt5 and KF5's KIOWidgets (its plugin's library)
PLUGIN_KF5_IMAGE="${PLUGIN_KF5_IMAGE:-debian:12}"
PLUGIN5_TAR_PATH="$TAR_DIR/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so"
PLUGIN5_DEB_PATH=/usr/lib/x86_64-linux-gnu/qt5/plugins/kf5/overlayicon/protondrive_overlay.so
PLUGIN5_RPM_PATH=/usr/lib64/qt5/plugins/kf5/overlayicon/protondrive_overlay.so
USER_PLUGIN5_REL=.local/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so
KF5_PACKAGES="python3-pyqt5 libkf5kiowidgets5"
USER_NAME=protonuser
FIRST_TIME_LINE="Dolphin shows them after you log out and back in."
SKIP_LINE="Qt 6 isn't installed, so Dolphin's status icons were skipped"
# The only folders the packages may own, at 0755 (#548): every other folder belongs to the system or another package
OWN_DIRS="/usr/share/protondrive /usr/share/protondrive/tray /usr/share/licenses/kosidhar-protondrive"

if ! command -v docker >/dev/null 2>&1; then
  echo "error: docker is needed to check the release" >&2
  exit 1
fi
for pkg in "$DEB" "$RPM" "$TAR" "$APPIMAGE_FILE" "$PKGBUILD_FILE"; do
  if [ ! -f "$DIST/$pkg" ]; then
    echo "error: $DIST/$pkg is missing: run packaging/linux/package.sh first" >&2
    exit 1
  fi
done

failed=0

# 0. The release is signed (#523): SHA256SUMS.asc is a valid signature from the pinned release key over SHA256SUMS,
# which lists exactly this version's files with their checksums. Fedora's rpm checks the .rpm's own signature in step 3
if [ "$UNSIGNED" = 1 ]; then
  echo "SKIP signature: --unsigned, so this build can't be published"
else
  "$HERE/check-signatures.sh" "$DIST" "$VERSION" || failed=1
fi

# 1. No binary in the package needs a newer glibc than the release supports. Nor does the Plasma 5 plugin, built in
# Ubuntu 22.04 for the same systems (#617); the Plasma 6 one is built in Debian 13 for systems that have it
unpacked="$(mktemp -d)"
trap 'rm -rf "$unpacked"' EXIT
dpkg-deb -x "$DIST/$DEB" "$unpacked"
need="$("$HERE/glibc-min.sh" "$unpacked/usr/bin/protondrive" "$unpacked/usr/bin/protondrive-gui" "$unpacked/usr/bin/protondrive-vfs" "$unpacked$PLUGIN5_DEB_PATH")"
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
# rejects (#552), and every program starts and reports this version. With the release key imported, rpm -K accepts the
# .rpm's signature (#523): Fedora's rpm refuses unsigned packages, though dnf skips the check for a local file
for image in $RPM_IMAGES; do
  echo "==> $image: installing $RPM with dnf..."
  if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-rpm-modes.py,dst=/check-rpm-modes.py,readonly" --mount "type=bind,src=$HERE/$RELEASE_KEY_FILE,dst=/release-key.asc,readonly" -e RPM="$RPM" -e SIGNED="$((1 - UNSIGNED))" "$image" bash -c '
      set -u
      dnf install -y -q hicolor-icon-theme shared-mime-info nautilus-python >/dev/null 2>&1 || { echo "installing the shared folders owners failed"; exit 1; }
      dnf install -y "/pkgs/$RPM" >/tmp/dnf.log 2>&1 || { grep -iE "conflict|error" /tmp/dnf.log | head -8; exit 1; }
      if [ "$SIGNED" = 1 ]; then rpm --import /release-key.asc && echo "rpm-K: $(rpm -K "/pkgs/$RPM" 2>&1)"; fi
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
  sig_note=""
  if [ "$UNSIGNED" = 0 ]; then
    if grep -Fqx "rpm-K: /pkgs/$RPM: digests signatures OK" <<<"$out"; then
      sig_note=", and rpm accepts its signature"
    else
      echo "    rpm doesn't accept the .rpm's signature: $(grep '^rpm-K: ' <<<"$out" || echo "importing the release key failed")"
      ok=0
    fi
  fi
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
    echo "PASS $image: installed with dnf next to the shared folders' owners, owns only its own folders, RPM header ($mode_count) and 32-bit CPIO ($cpio_count) modes are clean for rpm-ostree, and the daemon, the app and the drive helper start$sig_note"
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

# 5. Dolphin's overlay-icon plugin (#593): in the tarball, with the Plasma login script; in the .deb and the .rpm at the
# one folder Qt looks in, and Qt loads it; the tarball's `install.sh --system` skips it without Qt, installs it with Qt,
# and uninstalls it; and as a user, the tarball's `install.sh --user` and the AppImage's AppRun install the plugin and the
# login script, Qt finds the plugin through the script's QT_PLUGIN_PATH, and `--user --uninstall` removes both
echo "==> $TAR: looking for Dolphin's plugin..."
# List first: `tar | grep -q` under pipefail fails when grep quits early and tar dies of SIGPIPE. Inside the `if`, a
# missing or corrupt tarball is a FAIL here, not an abort of the whole script. The checker's own exit is ignored in each
# container (`|| true`): a plugin-bad must reach the "Qt must load it" message, and only plugin-ok passes.
if tar_listing="$(tar -tzf "$DIST/$TAR")" && grep -Fqx "$PLUGIN_TAR_PATH" <<<"$tar_listing" \
  && grep -Fqx "$LOGIN_SCRIPT_TAR_PATH" <<<"$tar_listing"; then
  echo "PASS tarball: has $PLUGIN_TAR_PATH and $LOGIN_SCRIPT_TAR_PATH"
else
  echo "FAIL tarball: $TAR can't be listed, or $PLUGIN_TAR_PATH or $LOGIN_SCRIPT_TAR_PATH is missing"
  failed=1
fi
if grep -Fqx "$PLUGIN5_TAR_PATH" <<<"${tar_listing-}"; then
  echo "PASS tarball: has the Plasma 5 plugin, $PLUGIN5_TAR_PATH"
else
  echo "FAIL tarball: $PLUGIN5_TAR_PATH is missing"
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
  files="$(sed -n 's/^plugin-file: //p' <<<"$out" | LC_ALL=C sort)"
  if [ "$files" = "$(printf '%s\n' "$PLUGIN5_DEB_PATH" "$PLUGIN_DEB_PATH")" ] && grep -q "^plugin-ok: " <<<"$out"; then
    echo "PASS $PLUGIN_DEB_IMAGE: the .deb installs Dolphin's plugins at $PLUGIN_DEB_PATH and $PLUGIN5_DEB_PATH, and Qt loads the Plasma 6 one"
  else
    echo "FAIL $PLUGIN_DEB_IMAGE: the .deb must hold Dolphin's plugins at $PLUGIN_DEB_PATH and $PLUGIN5_DEB_PATH only, and Qt must load the Plasma 6 one:"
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
    files="$(sed -n 's/^plugin-file: //p' <<<"$out" | LC_ALL=C sort)"
    if [ "$files" = "$(printf '%s\n' "$PLUGIN5_RPM_PATH" "$PLUGIN_RPM_PATH")" ] && grep -q "^plugin-ok: " <<<"$out"; then
      echo "PASS $image: the .rpm installs Dolphin's plugins at $PLUGIN_RPM_PATH and $PLUGIN5_RPM_PATH, and Qt loads the Plasma 6 one"
    else
      echo "FAIL $image: the .rpm must hold Dolphin's plugins at $PLUGIN_RPM_PATH and $PLUGIN5_RPM_PATH only, and Qt must load the Plasma 6 one:"
      failed=1
    fi
  else
    echo "FAIL $image: installing the .rpm with PyQt6 and KIOCore failed:"
    failed=1
  fi
  printf '%s\n' "$out" | sed 's/^/    /'
done

# The two user installs run as a non-root user with its own home (`useradd -m`, `su -c`: util-linux su sets HOME), since
# /pkgs is read-only and a user install writes to ~/.local and ~/.config. The user's part is one script, handed to the
# container in an environment variable, so it needs no quoting inside the container's own `bash -c`. After the login
# script runs, QT_PLUGIN_PATH holds ~/.local/lib/qt6/plugins, and the checker must find the plugin there: there is no
# system copy in these containers.
USER_PLUGIN_EXPECTED="/home/$USER_NAME/$USER_PLUGIN_REL"
TAR_USER_SCRIPT='
set -u
cd "$HOME" || exit 1
tar -xzf "/pkgs/$TAR" -C "$HOME" || { echo "extracting the tarball failed"; exit 1; }
cd "$HOME/$TAR_DIR" || exit 1
if ./install.sh --user >"$HOME/install.log" 2>&1; then echo "install: exit 0"; else echo "install: exit $?"; fi
sed "s/^/install-out: /" "$HOME/install.log"
for f in "$HOME/$USER_PLUGIN_REL" "$HOME/$USER_SCRIPT_REL"; do
  if [ -f "$f" ]; then echo "installed: $f"; else echo "not-installed: $f"; fi
done
if [ -f "$HOME/$USER_SCRIPT_REL" ]; then . "$HOME/$USER_SCRIPT_REL"; fi
python3 /check-dolphin-plugin.py || true
if ./install.sh --user --uninstall >"$HOME/uninstall.log" 2>&1; then echo "uninstall: exit 0"; else echo "uninstall: exit $?"; fi
for f in "$HOME/$USER_PLUGIN_REL" "$HOME/$USER_SCRIPT_REL"; do
  if [ -e "$f" ]; then echo "left-behind: $f"; else echo "removed: $f"; fi
done
'
APPIMAGE_USER_SCRIPT='
set -u
cd "$HOME" || exit 1
"/pkgs/$APPIMAGE_FILE" --appimage-extract >"$HOME/extract.log" 2>&1 || { tail -5 "$HOME/extract.log"; echo "extracting the AppImage failed"; exit 1; }
APPIMAGE=/pkgs/$APPIMAGE_FILE sh squashfs-root/AppRun --version 2>"$HOME/version.err" | head -1 | sed "s/^/app: /"
sed "s/^/app-stderr: /" "$HOME/version.err"
for f in "$HOME/$USER_PLUGIN_REL" "$HOME/$USER_SCRIPT_REL"; do
  if [ -f "$f" ]; then echo "installed: $f"; else echo "not-installed: $f"; fi
done
if [ -f "$HOME/$USER_SCRIPT_REL" ]; then . "$HOME/$USER_SCRIPT_REL"; fi
python3 /check-dolphin-plugin.py || true
'

# $1: the image, $2: the packages Qt needs to load the plugin, $3: the Qt major version (6, or 5 for Plasma 5), $4: where
# the user's copy goes under its home, $5: the user's script. Prints the container's output (its exit status is the user
# script's).
run_as_user() {
  docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-dolphin-plugin.py,dst=/check-dolphin-plugin.py,readonly" \
    -e DEBIAN_FRONTEND=noninteractive -e USER_SCRIPT="$5" -e TAR="$TAR" -e TAR_DIR="$TAR_DIR" -e APPIMAGE_FILE="$APPIMAGE_FILE" \
    -e USER_PLUGIN_REL="$4" -e USER_SCRIPT_REL="$USER_SCRIPT_REL" -e USER_NAME="$USER_NAME" -e QT_MAJOR="$3" -e PACKAGES="$2" \
    "$1" bash -c '
    set -u
    apt-get update -qq >/dev/null 2>&1 || { echo "apt-get update failed"; exit 1; }
    apt-get install -y -qq $PACKAGES >/tmp/apt.log 2>&1 || { tail -5 /tmp/apt.log; exit 1; }
    useradd -m -s /bin/bash "$USER_NAME" || { echo "useradd failed"; exit 1; }
    su "$USER_NAME" -c "$USER_SCRIPT"
  ' 2>&1
}

echo "==> $PLUGIN_DEB_IMAGE: running the tarball's install.sh --user as a user (tarball --user)..."
if out="$(run_as_user "$PLUGIN_DEB_IMAGE" "$KF6_PACKAGES" 6 "$USER_PLUGIN_REL" "$TAR_USER_SCRIPT")"; then
  if grep -qx "install: exit 0" <<<"$out" && grep -Fq "    $FIRST_TIME_LINE" <<<"$out" \
    && grep -qx "installed: $USER_PLUGIN_EXPECTED" <<<"$out" \
    && grep -qx "installed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out" \
    && grep -qx "plugin-ok: $USER_PLUGIN_EXPECTED" <<<"$out" \
    && grep -qx "uninstall: exit 0" <<<"$out" \
    && grep -qx "removed: $USER_PLUGIN_EXPECTED" <<<"$out" \
    && grep -qx "removed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out"; then
    echo "PASS $PLUGIN_DEB_IMAGE (tarball --user): install.sh --user installs Dolphin's plugin and the login script, Qt loads the plugin from $USER_PLUGIN_EXPECTED, and --user --uninstall removes both"
  else
    echo "FAIL $PLUGIN_DEB_IMAGE (tarball --user): install.sh --user must install the plugin and the login script and say \"$FIRST_TIME_LINE\", Qt must load the plugin from $USER_PLUGIN_EXPECTED once the script has run, and --user --uninstall must remove both:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_DEB_IMAGE (tarball --user): running the tarball's installer as a user failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

echo "==> $PLUGIN_DEB_IMAGE: running the AppImage's AppRun as a user (AppImage)..."
if out="$(run_as_user "$PLUGIN_DEB_IMAGE" "$KF6_PACKAGES" 6 "$USER_PLUGIN_REL" "$APPIMAGE_USER_SCRIPT")"; then
  if grep -qx "app: protondrive-gui $VERSION" <<<"$out" \
    && grep -qx "installed: $USER_PLUGIN_EXPECTED" <<<"$out" \
    && grep -qx "installed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out" \
    && grep -qx "plugin-ok: $USER_PLUGIN_EXPECTED" <<<"$out"; then
    echo "PASS $PLUGIN_DEB_IMAGE (AppImage): AppRun starts, writes Dolphin's plugin and the login script, and Qt loads the plugin from $USER_PLUGIN_EXPECTED"
  else
    echo "FAIL $PLUGIN_DEB_IMAGE (AppImage): AppRun must start, write the plugin and the login script, and Qt must load the plugin from $USER_PLUGIN_EXPECTED once the script has run:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_DEB_IMAGE (AppImage): running the AppImage as a user failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

# 6. The Plasma 5 build (#617), in Debian 12 with Qt 5: the .deb's copy loads, the tarball's `install.sh --system` puts
# it in Qt 5's folder without telling a Plasma 5 system to install Qt 6, and as a user the tarball's `install.sh --user`
# and the AppImage put it under ~/.local/lib/qt5/plugins, where Qt 5 finds it through the login script
echo "==> $PLUGIN_KF5_IMAGE: installing $DEB with PyQt5 and KIOWidgets, to load Dolphin's Plasma 5 plugin..."
if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-dolphin-plugin.py,dst=/check-dolphin-plugin.py,readonly" \
  -e DEBIAN_FRONTEND=noninteractive -e QT_MAJOR=5 -e DEB="$DEB" -e KF5_PACKAGES="$KF5_PACKAGES" "$PLUGIN_KF5_IMAGE" bash -c '
    set -u
    apt-get update -qq >/dev/null 2>&1 || { echo "apt-get update failed"; exit 1; }
    apt-get install -y -qq "/pkgs/$DEB" $KF5_PACKAGES >/tmp/apt.log 2>&1 || { tail -5 /tmp/apt.log; exit 1; }
    python3 /check-dolphin-plugin.py || true
  ' 2>&1)"; then
  if grep -qx "plugin-ok: $PLUGIN5_DEB_PATH" <<<"$out"; then
    echo "PASS $PLUGIN_KF5_IMAGE: Qt 5 loads the .deb's Plasma 5 plugin from $PLUGIN5_DEB_PATH"
  else
    echo "FAIL $PLUGIN_KF5_IMAGE: Qt 5 must load the .deb's Plasma 5 plugin from $PLUGIN5_DEB_PATH:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_KF5_IMAGE: installing the .deb with PyQt5 and KIOWidgets failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

echo "==> $PLUGIN_KF5_IMAGE: running the tarball's install.sh --system (Plasma 5)..."
if out="$(docker run --rm --mount "type=bind,src=$DIST,dst=/pkgs,readonly" --mount "type=bind,src=$HERE/check-dolphin-plugin.py,dst=/check-dolphin-plugin.py,readonly" \
  -e DEBIAN_FRONTEND=noninteractive -e QT_MAJOR=5 -e TAR="$TAR" -e TAR_DIR="$TAR_DIR" -e KF5_PACKAGES="$KF5_PACKAGES" \
  -e PLUGIN5_DEB_PATH="$PLUGIN5_DEB_PATH" "$PLUGIN_KF5_IMAGE" bash -c '
    set -u
    tar -xzf "/pkgs/$TAR" -C /tmp || { echo "extracting the tarball failed"; exit 1; }
    cd "/tmp/$TAR_DIR" || exit 1
    apt-get update -qq >/dev/null 2>&1 || { echo "apt-get update failed"; exit 1; }
    apt-get install -y -qq $KF5_PACKAGES >/tmp/apt.log 2>&1 || { tail -5 /tmp/apt.log; exit 1; }
    ./install.sh --system >/tmp/install.log 2>&1 || { tail -5 /tmp/install.log; echo "install.sh --system failed"; exit 1; }
    sed "s/^/install-out: /" /tmp/install.log
    python3 /check-dolphin-plugin.py || true
    ./install.sh --system --uninstall >/tmp/uninstall.log 2>&1 || { tail -5 /tmp/uninstall.log; echo "install.sh --system --uninstall failed"; exit 1; }
    if [ ! -e "$PLUGIN5_DEB_PATH" ]; then echo plugin-removed; fi
  ' 2>&1)"; then
  if grep -qx "plugin-ok: $PLUGIN5_DEB_PATH" <<<"$out" && ! grep -Fq "$SKIP_LINE" <<<"$out" \
    && grep -qx "plugin-removed" <<<"$out"; then
    echo "PASS $PLUGIN_KF5_IMAGE: install.sh --system puts the Plasma 5 plugin where Qt 5 loads it, without the Qt 6 hint, and --uninstall removes it"
  else
    echo "FAIL $PLUGIN_KF5_IMAGE: install.sh --system must put the Plasma 5 plugin at $PLUGIN5_DEB_PATH where Qt 5 loads it, not say \"$SKIP_LINE\", and --uninstall must remove it:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_KF5_IMAGE: running the tarball's installer failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

USER_PLUGIN5_EXPECTED="/home/$USER_NAME/$USER_PLUGIN5_REL"
echo "==> $PLUGIN_KF5_IMAGE: running the tarball's install.sh --user as a user (tarball --user, Plasma 5)..."
if out="$(run_as_user "$PLUGIN_KF5_IMAGE" "$KF5_PACKAGES" 5 "$USER_PLUGIN5_REL" "$TAR_USER_SCRIPT")"; then
  if grep -qx "install: exit 0" <<<"$out" && grep -Fq "    $FIRST_TIME_LINE" <<<"$out" \
    && grep -qx "installed: $USER_PLUGIN5_EXPECTED" <<<"$out" \
    && grep -qx "installed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out" \
    && grep -qx "plugin-ok: $USER_PLUGIN5_EXPECTED" <<<"$out" \
    && grep -qx "uninstall: exit 0" <<<"$out" \
    && grep -qx "removed: $USER_PLUGIN5_EXPECTED" <<<"$out" \
    && grep -qx "removed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out"; then
    echo "PASS $PLUGIN_KF5_IMAGE (tarball --user, Plasma 5): install.sh --user installs the Plasma 5 plugin and the login script, Qt 5 loads the plugin from $USER_PLUGIN5_EXPECTED, and --user --uninstall removes both"
  else
    echo "FAIL $PLUGIN_KF5_IMAGE (tarball --user, Plasma 5): install.sh --user must install the Plasma 5 plugin and the login script and say \"$FIRST_TIME_LINE\", Qt 5 must load the plugin from $USER_PLUGIN5_EXPECTED once the script has run, and --user --uninstall must remove both:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_KF5_IMAGE (tarball --user, Plasma 5): running the tarball's installer as a user failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

echo "==> $PLUGIN_KF5_IMAGE: running the AppImage's AppRun as a user (AppImage, Plasma 5)..."
if out="$(run_as_user "$PLUGIN_KF5_IMAGE" "$KF5_PACKAGES" 5 "$USER_PLUGIN5_REL" "$APPIMAGE_USER_SCRIPT")"; then
  if grep -qx "app: protondrive-gui $VERSION" <<<"$out" \
    && grep -qx "installed: $USER_PLUGIN5_EXPECTED" <<<"$out" \
    && grep -qx "installed: /home/$USER_NAME/$USER_SCRIPT_REL" <<<"$out" \
    && grep -qx "plugin-ok: $USER_PLUGIN5_EXPECTED" <<<"$out"; then
    echo "PASS $PLUGIN_KF5_IMAGE (AppImage, Plasma 5): AppRun starts, writes the Plasma 5 plugin and the login script, and Qt 5 loads the plugin from $USER_PLUGIN5_EXPECTED"
  else
    echo "FAIL $PLUGIN_KF5_IMAGE (AppImage, Plasma 5): AppRun must start, write the Plasma 5 plugin and the login script, and Qt 5 must load the plugin from $USER_PLUGIN5_EXPECTED once the script has run:"
    failed=1
  fi
else
  echo "FAIL $PLUGIN_KF5_IMAGE (AppImage, Plasma 5): running the AppImage as a user failed:"
  failed=1
fi
printf '%s\n' "$out" | sed 's/^/    /'

if [ "$failed" = 0 ] && [ "$UNSIGNED" = 1 ]; then
  echo "==> checked, but unsigned: don't publish $DEB, $RPM, $TAR, $APPIMAGE_FILE or $PKGBUILD_FILE; run packaging/linux/sign-release.sh, then this again without --unsigned"
elif [ "$failed" = 0 ]; then
  echo "==> $DEB, $RPM, $TAR, $APPIMAGE_FILE and $PKGBUILD_FILE (with Dolphin's plugin) are ready to publish"
else
  echo "==> do not publish $DEB, $RPM, $TAR, $APPIMAGE_FILE or $PKGBUILD_FILE: see the failures above" >&2
fi
exit "$failed"
