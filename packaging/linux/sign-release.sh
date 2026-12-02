#!/usr/bin/env bash
# Sign a release (#523): sign the .rpm with the release key, then write SHA256SUMS for this version's files and sign it
# into SHA256SUMS.asc, and put the public key next to them. The .rpm is signed first because signing changes it, and
# SHA256SUMS must hold the signed .rpm's checksum.
#
# Run it after packaging/linux/package.sh and before packaging/linux/verify-release.sh (see RELEASING.md). gpg asks for
# the key's passphrase in its own prompt: nothing here reads, passes or stores it. rpmsign comes with rpm
# (`sudo apt install rpm`).
#
# Usage: packaging/linux/sign-release.sh [version]     (default: the version in package.json)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
DIST="$ROOT/dist/release"
# shellcheck source=release-key.sh
. "$HERE/release-key.sh"
VERSION="${1:-$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["version"])' "$ROOT/package.json")}"
RPM="kosidhar-protondrive-$VERSION-linux-x86_64.rpm"
# What SHA256SUMS lists, in this order: this version's files only (dist/release/ keeps older builds), never the key
FILES=("kosidhar-protondrive-$VERSION-linux-amd64.deb" "$RPM" "kosidhar-protondrive-$VERSION-linux-x86_64.tar.gz"
  "kosidhar-protondrive-$VERSION-linux-x86_64.AppImage" PKGBUILD)

die() {
  echo "error: $*" >&2
  exit 1
}

# Everything is checked before anything is signed
for file in "${FILES[@]}"; do
  [ -f "$DIST/$file" ] || die "$DIST/$file is missing: run packaging/linux/package.sh first"
done
command -v rpmsign >/dev/null 2>&1 || die "rpmsign is missing: sudo apt install rpm"
command -v gpg >/dev/null 2>&1 || die "gpg is missing: sudo apt install gnupg"
gpg --quiet --list-secret-keys "$RELEASE_KEY_FINGERPRINT" >/dev/null 2>&1 \
  || die "the release key $RELEASE_KEY_FINGERPRINT isn't in your keyring"
key_file_fprs="$(gpg --quiet --with-colons --show-keys "$HERE/$RELEASE_KEY_FILE" 2>/dev/null \
  | awk -F: '$1 == "pub" { getline; if ($1 == "fpr") print $10 }' || true)"
[ "$key_file_fprs" = "$RELEASE_KEY_FINGERPRINT" ] \
  || die "$HERE/$RELEASE_KEY_FILE doesn't match the pinned release key $RELEASE_KEY_FINGERPRINT (release-key.sh)"

rpmsign --addsign --define "_gpg_name $RELEASE_KEY_FINGERPRINT" --define "_gpg_digest_algo sha256" "$DIST/$RPM"
(cd "$DIST" && sha256sum "${FILES[@]}" >SHA256SUMS.tmp && mv SHA256SUMS.tmp SHA256SUMS)
rm -f "$DIST/SHA256SUMS.asc"
gpg --quiet --local-user "$RELEASE_KEY_FINGERPRINT" --armor --detach-sign --output "$DIST/SHA256SUMS.asc" "$DIST/SHA256SUMS"
cp "$HERE/$RELEASE_KEY_FILE" "$DIST/$RELEASE_KEY_FILE"
echo "==> signed $RPM and SHA256SUMS; now run packaging/linux/verify-release.sh"
