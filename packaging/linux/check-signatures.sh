#!/usr/bin/env bash
# Check a signed release (#523), without docker. verify-release.sh runs it first.
# - the repository's public key file is the key release-key.sh pins, and the release carries the same file;
# - SHA256SUMS.asc is a valid signature over SHA256SUMS from that key (gpg's VALIDSIG names the primary key, so a
#   signing subkey of it counts too);
# - SHA256SUMS lists exactly this version's files, in sign-release.sh's order, and their checksums match.
# It uses its own temporary GNUPGHOME with only the repository's key in it, never the caller's keyring. Every check runs
# even after one fails.
#
# Usage: packaging/linux/check-signatures.sh DIST VERSION
# Prints "PASS signature: …", or a "FAIL signature: …" line for each problem, and exits 0 only if every check passes.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=release-key.sh
. "$HERE/release-key.sh"
if [ "$#" -ne 2 ]; then
  echo "usage: $0 DIST VERSION" >&2
  exit 2
fi
DIST="$1"
VERSION="$2"
KEY="$HERE/$RELEASE_KEY_FILE"
# The same files, in the same order, as sign-release.sh writes them
FILES=("kosidhar-protondrive-$VERSION-linux-amd64.deb" "kosidhar-protondrive-$VERSION-linux-x86_64.rpm"
  "kosidhar-protondrive-$VERSION-linux-x86_64.tar.gz" "kosidhar-protondrive-$VERSION-linux-x86_64.AppImage" PKGBUILD)

GNUPGHOME="$(mktemp -d)"
export GNUPGHOME
trap 'gpgconf --kill all >/dev/null 2>&1 || true; rm -rf "$GNUPGHOME"' EXIT

failed=0
fail() {
  echo "FAIL signature: $*"
  failed=1
}

# 1. The repository's key file is the pinned key
key_fprs="$(gpg --quiet --with-colons --show-keys "$KEY" 2>/dev/null \
  | awk -F: '$1 == "pub" { getline; if ($1 == "fpr") print $10 }' || true)"
[ "$key_fprs" = "$RELEASE_KEY_FINGERPRINT" ] || fail "$KEY isn't the pinned release key $RELEASE_KEY_FINGERPRINT"
gpg --quiet --batch --import "$KEY" >/dev/null 2>&1 || fail "importing $KEY failed"

# 2. The release carries the same key file
cmp -s "$KEY" "$DIST/$RELEASE_KEY_FILE" || fail "$DIST/$RELEASE_KEY_FILE is missing or isn't the repository's $RELEASE_KEY_FILE"

# 3. SHA256SUMS.asc is a valid signature from the pinned key: the last field of VALIDSIG is the primary key's fingerprint
status="$(gpg --batch --status-fd 1 --verify "$DIST/SHA256SUMS.asc" "$DIST/SHA256SUMS" 2>/dev/null || true)"
awk -v fpr="$RELEASE_KEY_FINGERPRINT" '$1 == "[GNUPG:]" && $2 == "VALIDSIG" && $NF == fpr { found = 1 } END { exit !found }' <<<"$status" \
  || fail "SHA256SUMS.asc is missing, or isn't a valid signature over SHA256SUMS from the release key $RELEASE_KEY_FINGERPRINT"

if [ -f "$DIST/SHA256SUMS" ]; then
  # 4. It lists exactly this version's files
  listed="$(sed -E 's/^[0-9a-f]{64} [ *]//' "$DIST/SHA256SUMS")"
  [ "$listed" = "$(printf '%s\n' "${FILES[@]}")" ] || fail "SHA256SUMS must list ${FILES[*]}, in that order, and nothing else"
  # 5. Their checksums match
  while IFS= read -r line; do
    case "$line" in
      *": OK" | "sha256sum: WARNING:"*) ;;
      *) fail "SHA256SUMS: $line" ;;
    esac
  done < <(cd "$DIST" && sha256sum -c --strict SHA256SUMS 2>&1 || true)
else
  fail "$DIST/SHA256SUMS is missing"
fi

if [ "$failed" = 0 ]; then
  echo "PASS signature: SHA256SUMS.asc is a valid signature from the release key $RELEASE_KEY_FINGERPRINT, and SHA256SUMS lists this version's ${#FILES[@]} files with matching checksums"
fi
exit "$failed"
