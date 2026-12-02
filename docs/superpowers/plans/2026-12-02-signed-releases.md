# Signed Releases Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Releases carry `SHA256SUMS.asc` and an rpm-signed `.rpm`, both made with the project's release key, and
`verify-release.sh` fails a release whose signatures are missing or wrong (#523).

**Architecture:**
- `packaging/linux/release-key.sh` pins the key's fingerprint, apart from the public key file next to it.
- `sign-release.sh` (run by the owner, who types the passphrase in gpg's prompt) signs the `.rpm`, writes
  `SHA256SUMS`, and signs it.
- `check-signatures.sh` checks a signed release without docker. `verify-release.sh` calls it, and in Fedora imports
  the key and runs `rpm -K`.
- Every new script finds its files relative to its own location, so tests copy the scripts into a temp tree with a
  throwaway key, and the scripts carry no test hooks.

**Tech Stack:** bash, gpg (GnuPG 2), rpmsign (rpm 6.1), sha256sum, bun:test.

**Spec:** `docs/superpowers/specs/2026-12-02-signed-releases-design.md`

**Issue:** #523. Branch `feat/523-signed-releases` from `main` (27c1602). The last task's commit says `Fixes #523`.

## Global Constraints

- **Key:** fingerprint `59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2`, displayed in docs as
  `59BA 0BB7 EB1B D663 2452  ED71 610B DB61 48EE 6FA2` (gpg's format, two spaces in the middle).
- **Files:** public key file `kosidhar-protondrive-release-key.asc`, in `packaging/linux/` and on every release.
  Signature file `SHA256SUMS.asc`: detached, armored, over `SHA256SUMS`.
- **What `SHA256SUMS` lists:** exactly this version's `.deb`, `.rpm`, `.tar.gz` and `.AppImage`, plus `PKGBUILD`, in
  that order. Never another version's files, never the key file.
- **Order:** sign the `.rpm` first, then write `SHA256SUMS`, then sign it (signing changes the `.rpm`).
- **The passphrase:** never in a script, argument, environment variable or file. gpg-agent's pinentry asks the
  owner, so no `--batch`, `--passphrase*` or `--pinentry-mode loopback` in `sign-release.sh`. No secret key export.
- **The rpm signature:** `rpmsign --addsign --define "_gpg_name <fingerprint>" --define "_gpg_digest_algo sha256"`.
- **Checking a signature:** read gpg's `--status-fd` `VALIDSIG` line and compare its last field (the primary key's
  fingerprint) with the pinned one. Never parse "Good signature" text.
- **Unsigned runs:** `verify-release.sh --unsigned` skips the signature checks and ends with
  `==> checked, but unsigned: don't publish …`, exit 0 when nothing else failed. Without `--unsigned`, a missing or
  bad signature is a FAIL.
- **Tests:** a throwaway key in a temp `GNUPGHOME` (`gpg --batch --passphrase '' --quick-gen-key`; tests may use
  `--batch`), never the owner's keyring. Kill its agent afterwards (`gpgconf --kill all`).
- **Machine safety:** tests and subagents never touch `~/.gnupg`. Only the controller exports the public key (Task 1).

## Review Focus

- **Re-signing.** `sign-release.sh` run a second time (after a rebuild, or after a failed verify) must still end with
  a valid `SHA256SUMS.asc` that matches the files. Task 2 tests a second run with the stub, and Task 5 with the real
  rpmsign.
- **Fedora must accept the signature.** Fedora's rpm 6.1 has to accept what the host's rpmsign writes, with only
  the public key imported. The stub can't prove it, so Task 5 runs `rpm -K` in `fedora:latest` against a really
  signed `.rpm`.
- **Old builds in `dist/release/`.** `dist/release/` keeps older versions' files: `SHA256SUMS` lists only this
  version's (Task 2 fixture), and a `SHA256SUMS` that lists more or fewer files fails the check (Task 3).
- **Stale files after a rebuild.** A rebuilt package with an old `SHA256SUMS`/`.asc` fails the check, rather than
  passing on the old signature (Task 3, tampered-package case).
- **A signing subkey.** A signature from a signing subkey of the pinned key passes, because the check compares the
  primary fingerprint (Task 3).

---

### Task 1: Pin the release key

**Files:**
- Create: `packaging/linux/release-key.sh`
- Create: `packaging/linux/kosidhar-protondrive-release-key.asc`
- Test: `tests/releaseSigning.test.ts` (new)

**Interfaces:**
- Produces: `release-key.sh`, sourced by the later scripts, sets `RELEASE_KEY_FINGERPRINT=59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2` and
  `RELEASE_KEY_FILE=kosidhar-protondrive-release-key.asc` (a name; the file sits next to `release-key.sh`).
- Produces, in the test file: `keyFingerprintOf(ascPath: string): string[]`, which runs `gpg --show-keys --with-colons`
  in a temp `GNUPGHOME` and returns the primary keys' fingerprints. Later tasks also use `makeKey(gnupgHome: string,
  opts?: {signingSubkey?: boolean}): string`, which makes a passphrase-less ed25519 key and returns its fingerprint.

- [ ] **Step 1: Write the failing tests** in `tests/releaseSigning.test.ts`, in a `describe('release signing (#523)')`:
  - `'release-key.sh pins the release key'`: the file contains the line
    `RELEASE_KEY_FINGERPRINT=59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2` and the line
    `RELEASE_KEY_FILE=kosidhar-protondrive-release-key.asc`.
  - `"the repository's public key is the pinned key, and only its public half"`: `keyFingerprintOf(...)` equals
    `['59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2']`; the file contains `-----BEGIN PGP PUBLIC KEY BLOCK-----` and not
    `PRIVATE KEY`.
- [ ] **Step 2: Run** `bun test tests/releaseSigning.test.ts`. Expected: both FAIL (files missing).
- [ ] **Step 3: Create the two files.**
  - `release-key.sh`: a short comment saying what it pins and why the pin is separate from the key file, then the
    two assignments.
  - The key file, exported by the controller (public half only):
    `gpg --armor --export 59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2 > packaging/linux/kosidhar-protondrive-release-key.asc`
- [ ] **Step 4: Run** `bun test tests/releaseSigning.test.ts`. Expected: PASS.
- [ ] **Step 5: Commit** `feat(release): pin the release-signing key` (`Refs #523`).

### Task 2: `sign-release.sh`

**Files:**
- Create: `packaging/linux/sign-release.sh` (executable)
- Test: `tests/releaseSigning.test.ts`

**Interfaces:**
- Consumes: `release-key.sh` (Task 1).
- Produces: `packaging/linux/sign-release.sh [version]`. The version defaults to `package.json`'s. It reads and writes
  `$ROOT/dist/release/`, with ROOT = two levels above the script. On success it leaves `SHA256SUMS`,
  `SHA256SUMS.asc` and a copy of `$RELEASE_KEY_FILE` in `dist/release/`, a signed `.rpm`, and exit 0.
- Produces, in the test file: `makeRelease(opts?: {version?: string}): Release`, where `Release` has
  `{ root, dist, gnupg, fpr, env, run(script: string, args?: string[]) }`. It builds a temp tree with:
  - `package.json` (`{"version":"9.9.9"}`);
  - `packaging/linux/` holding copies of `sign-release.sh` and `check-signatures.sh` (when present), a
    `release-key.sh` pinned to a fresh `makeKey` fingerprint, and that key's armored export as the key file;
  - `dist/release/` holding small dummy files for 9.9.9's `.deb`, `.rpm`, `.tar.gz` and `.AppImage`, plus
    `PKGBUILD`, and one `kosidhar-protondrive-0.1.0-linux-amd64.deb` (an old build);
  - `bin/rpmsign`, a stub that appends its arguments to `$RPMSIGN_LOG` and the line `signed` to its last argument.
  - `env` puts `bin/` first on PATH, and sets `GNUPGHOME` and `RPMSIGN_LOG`. `run` returns
    `{ status, stdout, stderr }`.

- [ ] **Step 1: Write the failing tests**, in `describe('sign-release.sh')`:
  - `'signs the .rpm, then writes SHA256SUMS for this version and signs it'`:
    - exit 0;
    - the rpmsign log has one line, containing `--addsign`, `_gpg_name <fpr>`, `_gpg_digest_algo sha256` and the
      `.rpm` path;
    - `SHA256SUMS`'s names are exactly the 9.9.9 `.deb`, `.rpm`, `.tar.gz`, `.AppImage` and `PKGBUILD`, in that
      order;
    - every hash equals the file's current sha256. The `.rpm`'s includes the stub's `signed` line, which proves the
      checksums came after the rpm signing;
    - `gpg --status-fd 1 --verify SHA256SUMS.asc SHA256SUMS` (the test's `GNUPGHOME`) prints a `[GNUPG:] VALIDSIG`
      line ending in `<fpr>`;
    - `dist/release/kosidhar-protondrive-release-key.asc` is byte-equal to the tree's key file.
  - `'running it again still leaves a valid signature over the current files'`: run twice; both exit 0; same
    checks as above on the final state.
  - `"stops before signing anything when the key isn't in the keyring"`:
    - setup: `release-key.sh` pinned to `0123456789ABCDEF0123456789ABCDEF01234567`, with the key file left as is;
    - result: exit ≠ 0, stderr contains `isn't in your keyring`, no rpmsign log, and no `SHA256SUMS` or `.asc`.
  - `"stops when the repository's key file isn't the pinned key"`:
    - setup: the key file replaced by a second `makeKey` key's export;
    - result: exit ≠ 0, stderr contains `doesn't match`, no rpmsign log.
  - `'a missing package stops it before signing'`:
    - setup: the `.AppImage` deleted;
    - result: exit ≠ 0, stderr contains `is missing: run packaging/linux/package.sh first`, no rpmsign log.
- [ ] **Step 2: Run** `bun test tests/releaseSigning.test.ts`. Expected: the five new tests FAIL (no script).
- [ ] **Step 3: Implement `sign-release.sh`.** It runs `set -euo pipefail` and sources `release-key.sh`, then works
  in this order:
  1. It checks that the five files are there; `rpmsign`, `gpg` and `sha256sum` are found (for rpmsign:
     `error: rpmsign is missing: sudo apt install rpm`); the secret key is in the keyring
     (`gpg --list-secret-keys "$RELEASE_KEY_FINGERPRINT"`); and the key file's fingerprint (`gpg --show-keys
     --with-colons`) is the pinned one. Each failure prints `error: …` to stderr and exits 1 before anything is
     signed.
  2. It runs `rpmsign` as in Global Constraints.
  3. It writes `SHA256SUMS` from `dist/release/` (relative names), through a temp file and `mv`.
  4. It removes any old `SHA256SUMS.asc`, then runs `gpg --local-user "$RELEASE_KEY_FINGERPRINT" --armor
     --detach-sign --output SHA256SUMS.asc SHA256SUMS`.
  5. It copies the key file into `dist/release/`.
  6. It prints `==> signed $RPM and SHA256SUMS; now run packaging/linux/verify-release.sh`.

  A header comment explains: run after `package.sh` and before `verify-release.sh`; gpg asks for the passphrase;
  `sudo apt install rpm` provides rpmsign.
- [ ] **Step 4: Run** `bun test tests/releaseSigning.test.ts`. Expected: PASS.
- [ ] **Step 5: Commit** `feat(release): sign the .rpm and SHA256SUMS with the release key` (`Refs #523`).

### Task 3: Check signatures in `verify-release.sh`

**Files:**
- Create: `packaging/linux/check-signatures.sh` (executable)
- Modify: `packaging/linux/verify-release.sh`, at these spots:
  - the usage comment and the `VERSION=` line;
  - after `failed=0`;
  - the step-3 RPM container and its `ok` checks;
  - the final summary.
- Test: `tests/releaseSigning.test.ts`, `tests/releasing.test.ts`

**Interfaces:**
- Consumes: `release-key.sh` (Task 1); `makeRelease` and `sign-release.sh` (Task 2), which build the signed fixture.
- Produces: `packaging/linux/check-signatures.sh DIST VERSION`. It prints `PASS signature: …` or one or more
  `FAIL signature: …` lines, and exits 0 only if every check passes. It uses its own temp `GNUPGHOME`, imports only
  the repository's key file, and never reads the caller's keyring.

- [ ] **Step 1: Write the failing tests.**

  In `tests/releaseSigning.test.ts`, `describe('check-signatures.sh')`, each case starts from a release signed by
  `sign-release.sh`:
  - `'passes a release signed with the pinned key'`: exit 0, stdout has a line starting `PASS signature:`.
  - `'fails a package changed after signing'`: append a byte to the `.deb`. Expect exit 1 and a `FAIL signature:`
    line naming the `.deb`.
  - `'fails a SHA256SUMS changed after signing'`: rewrite one hash in `SHA256SUMS` to match an altered `.deb`. Expect
    exit 1, and FAIL says the signature doesn't verify.
  - `'fails a signature from another key'`: re-sign `SHA256SUMS` with a second `makeKey` key, using the fixture's
    `GNUPGHOME`. Expect exit 1.
  - `'fails a SHA256SUMS that lists other files'`: two variants, each re-signed with the pinned key. In one, drop the
    `PKGBUILD` line. In the other, add the 0.1.0 `.deb`. Each exits 1 with a FAIL saying what it must list.
  - `'fails, without aborting, when SHA256SUMS.asc is missing'`: exit 1 and a `FAIL signature:` line, nothing on
    stderr from `set -e`.
  - `"fails when the release's copy of the key differs from the repository's"`: replace
    `dist/release/<key file>` with the second key's export. Expect exit 1.
  - `"passes a signature from the pinned key's signing subkey"`: `makeKey(…, {signingSubkey: true})`, then pin and
    sign. Expect exit 0.

  In `tests/releasing.test.ts`, `describe('the release check checks signatures (#523)')`, matched against the text of
  `verify-release.sh`:
  - it sources `release-key.sh`, and accepts `--unsigned` next to the optional version;
  - it calls `"$HERE/check-signatures.sh" "$DIST" "$VERSION" || failed=1` unless `--unsigned`, which prints a line
    starting `SKIP signature:`;
  - the RPM step mounts the key file at `/release-key.asc`, runs `rpm --import /release-key.asc` and
    `rpm -K "/pkgs/$RPM"` when signed, and requires `rpm-K: /pkgs/$RPM: digests signatures OK`;
  - the summary has `checked, but unsigned: don't publish`, and keeps `are ready to publish` for signed runs. The
    existing `$APPIMAGE_FILE and $PKGBUILD_FILE (with Dolphin's plugin) are ready to publish` test must still pass.
- [ ] **Step 2: Run** `bun test tests/releaseSigning.test.ts tests/releasing.test.ts`. Expected: the new tests FAIL,
  and the old ones PASS.
- [ ] **Step 3: Implement `check-signatures.sh`.**
  - It imports `$HERE/$RELEASE_KEY_FILE` into a temp `GNUPGHOME`, with a trap that removes it and kills its agent.
  - It checks, in order:
    1. the key file's fingerprint is the pinned one;
    2. `DIST/$RELEASE_KEY_FILE` is byte-equal to it (`cmp`);
    3. `gpg --status-fd` verification gives a `VALIDSIG` whose last field is the pinned fingerprint;
    4. `SHA256SUMS`'s names are exactly the five files of Global Constraints;
    5. `sha256sum -c --strict --quiet SHA256SUMS`, run in DIST, passes.
  - Every check runs even after an earlier one fails, and none may abort under `set -e`.
- [ ] **Step 4: Wire `verify-release.sh`.**
  - It parses its arguments as `[--unsigned] [version]`, in either order, and documents `--unsigned` in the usage
    comment (development runs only; never for a release).
  - It runs step "0. Signatures" right after `failed=0`.
  - In the RPM step:
    - pass `-e SIGNED=0|1` and the key mount;
    - after `dnf install`, when signed, run `rpm --import /release-key.asc` and
      `echo "rpm-K: $(rpm -K "/pkgs/$RPM" 2>&1)"`;
    - on the host, when signed, require that exact `rpm-K:` line, or print `    rpm doesn't accept the .rpm's
      signature:` with the line, and set `ok=0`;
    - the PASS line adds `, and rpm accepts its signature` when signed.
  - In the summary, when nothing failed under `--unsigned`, print `==> checked, but unsigned: don't publish $DEB,
    $RPM, $TAR, $APPIMAGE_FILE or $PKGBUILD_FILE; run packaging/linux/sign-release.sh, then this again without
    --unsigned`, and exit 0.
- [ ] **Step 5: Run** `bun test tests/releaseSigning.test.ts tests/releasing.test.ts`. Expected: PASS. Then
  `bash -n packaging/linux/verify-release.sh`.
- [ ] **Step 6: Commit** `feat(release): verify-release checks the signatures, and Fedora's rpm checks the .rpm's`
  (`Refs #523`).

### Task 4: Docs

**Files:**
- Modify: `README.md` (the `## Install` section);
- Modify: `docs/INSTALL.md` (lines 10-12, and the Fedora `.rpm` and Fedora Atomic sections);
- Modify: `RELEASING.md` (step 5's bullets, steps 6 and 7);
- Modify: `CHANGELOG.md` (`## [Unreleased]`).
- Test: `tests/releaseSigning.test.ts`, `tests/releasing.test.ts`

**Interfaces:**
- Consumes: the script names and flags from Tasks 2-3.

- [ ] **Step 1: Write the failing tests.**
  - In `releaseSigning.test.ts`, `'README and INSTALL.md show the pinned fingerprint'`: both contain
    `59BA 0BB7 EB1B D663 2452  ED71 610B DB61 48EE 6FA2`. That string with its spaces removed equals
    `RELEASE_KEY_FINGERPRINT` as read from `release-key.sh`.
  - In `releaseSigning.test.ts`, `'INSTALL.md says how to verify and how rpm systems import the key'`: it contains
    `gpg --verify SHA256SUMS.asc SHA256SUMS`, `sha256sum -c SHA256SUMS --ignore-missing`,
    `kosidhar-protondrive-release-key.asc` and `sudo rpm --import`.
  - In `releasing.test.ts`, update `'RELEASING.md covers the steps and the never-dos'`:
    - replace `'sha256sum kosidhar-protondrive-X.Y.Z-*'` with `'packaging/linux/sign-release.sh'`;
    - check the order: `package.sh` < `sign-release.sh` < `verify-release.sh` < `gh release create`;
    - the `gh release create` block lists `SHA256SUMS.asc` and `kosidhar-protondrive-release-key.asc`;
    - the doc contains `**Never** pass \`--unsigned\` for a release`.
- [ ] **Step 2: Run** `bun test tests/releaseSigning.test.ts tests/releasing.test.ts`. Expected: the new and updated
  tests FAIL.
- [ ] **Step 3: Write the docs.**
  - **README:** a short "Verify your download" note under Install, with the fingerprint, linking to INSTALL.md's
    section.
  - **INSTALL.md:**
    - a "Check your download" section: import the key from the release, `gpg --verify SHA256SUMS.asc SHA256SUMS`
      (look for "Good signature" and the fingerprint), then `sha256sum -c`. Releases from v0.1.4 on are signed;
      older ones have only `SHA256SUMS`.
    - In the Fedora and Atomic sections: `sudo rpm --import kosidhar-protondrive-release-key.asc` first, so
      `rpm`/`rpm-ostree` accept the package.
  - **RELEASING.md:**
    - a new "Sign" step after the build: `packaging/linux/sign-release.sh`, you type the passphrase, and `rpm`
      must be installed;
    - step 5 (verify) runs after it and says what the signature checks cover, plus the never-`--unsigned` rule;
    - the manual checksum step goes;
    - the publish command lists `SHA256SUMS.asc` and `kosidhar-protondrive-release-key.asc`.
  - **CHANGELOG** (Added): "Releases are signed: `SHA256SUMS.asc` and the `.rpm` carry a signature from the
    project's key (fingerprint in the README), so `rpm -K`, `rpm -i` and rpm-ostree accept the `.rpm` once the key is
    imported (#523)."
- [ ] **Step 4: Run** `bun test tests` (full suite) and `bunx tsc --noEmit`. Expected: all pass.
- [ ] **Step 5: Commit** `docs(release): how to verify a download, and signing in RELEASING.md` with `Fixes #523`.

### Task 5: End to end with the real tools (controller only)

No commits unless something fails; a fix is TDD'd in the task that owns the code.

- [ ] **Step 1: Set up.**
  - Make a scratch worktree of the branch: `git worktree add <scratch>/e2e-523 HEAD`.
  - Copy `dist/release/`'s 0.1.3 `.deb`, `.rpm`, `.tar.gz`, `.AppImage` and `PKGBUILD` into it.
  - Make a passphrase-less RSA 3072 throwaway key in a scratch `GNUPGHOME`.
  - In the worktree only, overwrite `release-key.sh`'s fingerprint and the key file with the throwaway key's.
- [ ] **Step 2: Run** `GNUPGHOME=… packaging/linux/sign-release.sh` twice in the worktree. Expected: exit 0 both
  times, and the real rpmsign signs the `.rpm`.
- [ ] **Step 3: Run** `GNUPGHOME=… packaging/linux/verify-release.sh` in the worktree, with output to a log. Expected:
  `PASS signature:`, the Fedora PASS line ending `and rpm accepts its signature`, every other step PASS, and
  `are ready to publish`.
- [ ] **Step 4: Run** `verify-release.sh --unsigned` on a fresh copy without `SHA256SUMS.asc`. Expected:
  `SKIP signature:`, no `rpm-K` requirement, and `checked, but unsigned: don't publish`, exit 0.
- [ ] **Step 5: Clean up.** Remove the worktree (`git worktree remove`) and kill the scratch agent.
