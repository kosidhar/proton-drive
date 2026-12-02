#!/usr/bin/env bash
# Prints nfpm `contents:` entries for everything staged under STAGE/usr/share and STAGE/usr/lib (#548): each file on its
# own (0755 if executable, 0644 otherwise), each symlink as a link, and as folders only the package's own. Owning shared
# folders such as /usr/share/icons/hicolor or /usr/share/mime/packages (as `type: tree` did, at the staging umask's 0775)
# makes the .rpm conflict on Fedora with hicolor-icon-theme, shared-mime-info and every other package that owns them.
#
# A Qt plugin is staged where Arch's Qt looks (usr/lib/qt6/plugins), so Arch takes it as is. The .deb and .rpm get it
# in their own distributions' Qt folders instead (#593): /usr/lib/<multiarch triplet>/qt6/plugins on Debian and
# /usr/lib64/qt6/plugins on Fedora, through per-packager entries. Those folders are the system's, never owned here.
# The Plasma 5 build (usr/lib/qt5/plugins, #617) goes the same way into Qt 5's folders.
#
# Usage: packaging/linux/nfpm-contents.sh STAGE [DEB_MULTIARCH]   (package.sh splices the output into nfpm.yaml)
set -euo pipefail

STAGE="${1:?usage: nfpm-contents.sh STAGE [DEB_MULTIARCH]}"
DEB_MULTIARCH="${2:-}"
# The folders that are this package's alone; every other folder belongs to the system or another package
OWN_DIRS=(usr/share/protondrive usr/share/protondrive/tray usr/share/licenses/kosidhar-protondrive)

# A YAML single-quoted scalar: quotes doubled, so any file name reads back as itself
quote() { printf "'%s'" "${1//\'/\'\'}"; }

cd "$STAGE"
if [ -n "$(find usr/lib/qt6/plugins usr/lib/qt5/plugins \( -type f -o -type l \) -print -quit 2>/dev/null)" ] && [ -z "$DEB_MULTIARCH" ]; then
  echo "nfpm-contents.sh: a Qt plugin is staged, so the Debian multiarch triplet is needed" >&2
  exit 1
fi
for top in usr/share usr/lib; do
  [ -d "$top" ] || continue
  find "$top" \( -type f -o -type l \) -print0
done | LC_ALL=C sort -z | while IFS= read -r -d '' rel; do
  if [ -L "$rel" ]; then
    printf '  - src: %s\n    dst: %s\n    type: symlink\n' "$(quote "$(readlink "$rel")")" "$(quote "/$rel")"
  else
    if [ -x "$rel" ]; then mode=0755; else mode=0644; fi
    case "$rel" in
      usr/lib/qt6/plugins/* | usr/lib/qt5/plugins/*)
        printf '  - src: %s\n    dst: %s\n    packager: deb\n    file_info: { mode: %s }\n' \
          "$(quote "$STAGE/$rel")" "$(quote "/usr/lib/$DEB_MULTIARCH/${rel#usr/lib/}")" "$mode"
        printf '  - src: %s\n    dst: %s\n    packager: rpm\n    file_info: { mode: %s }\n' \
          "$(quote "$STAGE/$rel")" "$(quote "/usr/lib64/${rel#usr/lib/}")" "$mode"
        ;;
      *)
        printf '  - src: %s\n    dst: %s\n    file_info: { mode: %s }\n' "$(quote "$STAGE/$rel")" "$(quote "/$rel")" "$mode"
        ;;
    esac
  fi
done

for dir in "${OWN_DIRS[@]}"; do
  if [ -d "$dir" ]; then
    printf '  - dst: %s\n    type: dir\n    file_info: { mode: 0755 }\n' "$(quote "/$dir")"
  fi
done
