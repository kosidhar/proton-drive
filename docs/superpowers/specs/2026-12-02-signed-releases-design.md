# Signed releases (#523)

## Why

Releases ship `SHA256SUMS`, but anyone who can replace a release asset can replace the checksums as well. A signature
from a key only the owner holds, with its fingerprint published in the README, lets a user check that a file came
from this project. It also fixes the `.rpm` on Fedora 45: rpm 6.1 there (`%_pkgverify_level all`) refuses unsigned
packages, so `rpm -K` and `rpm -i` say "no signature" (tested in `fedora:latest`). `dnf install ./…rpm` only works
because dnf skips the check for local files (`localpkg_gpgcheck = 0`), and rpm-ostree users get no such exception.

## Goals

- Releases carry `SHA256SUMS.asc`, a detached, armored OpenPGP signature over `SHA256SUMS`, made with the release key.
- The `.rpm` itself carries an rpm signature made with the same key.
- The public key is in the repository and on every release. The README shows its fingerprint and how to verify.
- Signing is a scripted step in RELEASING.md, and `verify-release.sh` fails a release that isn't signed correctly.

## Non-goals

- Signing the `.deb` (dpkg-sig is rarely checked; apt checks repository `Release` files, not `.deb` files) or
  embedding a signature in the AppImage. `SHA256SUMS.asc` covers both.
- Sigstore or GitHub artifact attestations: releases are built on the owner's laptop, not in CI.
- An apt or dnf repository, and re-signing v0.1.1–v0.1.3 (RELEASING forbids uploading another version's files).
- Arch: the PKGBUILD keeps its `sha256sums`. A `validpgpkeys` entry would need a signature on the tarball, a
  follow-up if anyone asks.

## Anti-goals

- The passphrase never passes through a script, an environment variable or a file. `gpg-agent` asks for it with
  pinentry, and only the owner types it.
- No secret key leaves the owner's keyring: no exported key file for nfpm's built-in rpm signing.

## The key

RSA 4096, created 2026-12-02, never expires, user ID `kosidhar-protondrive release signing`, fingerprint
`59BA 0BB7 EB1B D663 2452  ED71 610B DB61 48EE 6FA2`. The revocation certificate is backed up with the secret key.

## The design

1. **The public key** goes in `packaging/linux/kosidhar-protondrive-release-key.asc` (`gpg --armor --export`), and
   each release uploads it under that name. A test checks that the file's fingerprint is the pinned one and that the
   README and docs/INSTALL.md show the same fingerprint.
2. **`packaging/linux/sign-release.sh [version]`**, run by the owner after `package.sh` and before
   `verify-release.sh`:
   - checks that `rpmsign` and `gpg` are there (`sudo apt install rpm` otherwise), that the secret key with the
     pinned fingerprint is in the keyring, and that the repository's public key file has that fingerprint;
   - signs the `.rpm`: `rpmsign --addsign --define "_gpg_name <fingerprint>"`, with SHA-256 digests;
   - only then writes `SHA256SUMS` for this version's files and the PKGBUILD (signing changes the `.rpm`, so the
     checksums come after), which replaces RELEASING's manual step 6;
   - signs it: `gpg --local-user <fingerprint> --armor --detach-sign --output SHA256SUMS.asc SHA256SUMS`;
   - copies the public key file into `dist/release/`.
   The fingerprint is pinned in the script. A `PROTONDRIVE_SIGNING_KEY` test hook lets tests use a throwaway key
   with no passphrase, and a stub `rpmsign` on PATH records its arguments, as the AppImage tests stub notify-send.
3. **`verify-release.sh`** gets a signature step before the containers:
   - in a temporary `GNUPGHOME`, it imports the repository's key and checks the fingerprint;
   - `gpg --verify SHA256SUMS.asc SHA256SUMS` must report `VALIDSIG` with the pinned fingerprint (`--status-fd`, not
     the human text);
   - `SHA256SUMS` must list exactly this version's five files and the PKGBUILD, and `sha256sum -c` must pass;
   - the release's copy of the key must match the repository's.
   In the Fedora step, `rpm --import` the key, then `rpm -K` must say the digests and signatures are OK. That
   proves Fedora's own rpm accepts the signature, not just the host's rpmsign.
   `--unsigned` skips the signature checks for development runs and ends with "checked, but unsigned: don't publish"
   instead of "ready to publish". Without it, a missing or bad signature is a FAIL.
4. **Docs:**
   - README: a short "Verify your download" note with the fingerprint.
   - docs/INSTALL.md: how to verify (`gpg --import`, `gpg --verify SHA256SUMS.asc SHA256SUMS`, then
     `sha256sum -c`), and on Fedora and other rpm systems, `sudo rpm --import` the key before installing.
   - RELEASING.md: sign after building, verify, then publish `SHA256SUMS.asc` and the key with the other files.
   - The CHANGELOG gets a line.

## Approaches considered

- **rpmsign + gpg with the owner's key** (chosen): standard tools, the passphrase stays in pinentry, and Fedora's
  rpm accepts the signature.
- **nfpm's built-in rpm signing:** needs the secret key exported to a file and the passphrase in an environment
  variable, which breaks the anti-goals.
- **Sigstore / GitHub attestations:** need CI-built releases, which this project doesn't have.

## Left to the builder

- Exactly how verify-release reads `VALIDSIG` and `rpm -K`'s output.
- Test layout, following tests/releasing.test.ts.
