# Releasing

How to make a release of Kosidhar for Proton Drive. Follow every step, in order, whoever (or whatever agent) does it.
The repo's general rules in `CLAUDE.md` apply too.

## Before you start

- **Docker** is installed and running. The release binaries are built in an Ubuntu 22.04 container.
- **Tools:** `bun`, `cargo` and an authenticated `gh` are available.
- **Signing (#523):** `rpm` is installed, for `rpmsign` (`sudo apt install rpm`), and the release key is in the owner's
  keyring (`gpg --list-secret-keys 59BA0BB7EB1BD6632452ED71610BDB6148EE6FA2`). Only the owner can sign, since gpg asks
  for the key's passphrase.
- **Starting point:** you're on a clean, up-to-date `main` (`git status` is clean, `git pull` done).
- **Checks:** every check in `CLAUDE.md` passes on `main`.
- **Version number:** pick it with semantic versioning. While it's `0.x`, new features bump the middle number
  (`0.1.1` → `0.2.0`) and fixes the last (`0.1.1` → `0.1.2`).

## Steps

1. **Issue.** Open a tracking issue for the release (CLAUDE.md: every piece of work gets one).
2. **Bump the version and the changelog in a PR.** `main` is protected, so even this goes through a pull request.
   In `CHANGELOG.md`:
   - rename `## [Unreleased]` to `## [X.Y.Z] - YYYY-MM-DD` (today's date);
   - add a new, empty `## [Unreleased]` above it;
   - at the bottom, add `[X.Y.Z]: https://github.com/kosidhar/proton-drive-linux/releases/tag/vX.Y.Z` and point the
     `[Unreleased]` link at `compare/vX.Y.Z...HEAD`.

   Read the section through: it becomes the release notes, so every line should make sense to someone using the app.
   ```bash
   git checkout -b chore/release-X.Y.Z
   bun run set-version X.Y.Z          # package.json, both Cargo.toml + Cargo.lock, PKGBUILD
   # …edit CHANGELOG.md as above…
   bun test tests/version.test.ts tests/projectFiles.test.ts   # every place agrees; the changelog has X.Y.Z
   git commit -am "chore: release X.Y.Z"
   git push -u origin chore/release-X.Y.Z
   gh pr create --base main --title "chore: release X.Y.Z" --body "…"
   gh pr merge --merge --delete-branch
   ```
3. **Tag the merge commit,** with the tag matching `package.json` exactly.
   ```bash
   git checkout main && git pull
   git tag -a vX.Y.Z -m "vX.Y.Z" && git push origin vX.Y.Z
   ```
4. **Build the packages.**
   ```bash
   packaging/linux/package.sh
   ```
   It must say `The binaries need glibc 2.35 or newer`.
   - **Never** pass `--native` or `--allow-newer-glibc` for a release. That builds binaries that only run on very new
     systems (the v0.1.0 problem, #505).
   - The first run builds the container image, which takes several minutes; later runs take seconds.
   - It also builds Dolphin's status icons plugin in a pinned Debian 13 image (`build-dolphin-plugin.sh`), and tests it
     there before copying it out.
5. **Sign the release** with the release key (#523). Only the owner can: gpg asks for the key's passphrase in its own
   prompt. `rpmsign` comes with `rpm` (`sudo apt install rpm`).
   ```bash
   packaging/linux/sign-release.sh
   ```
   It signs the `.rpm`, then writes `SHA256SUMS` for this version's files only (`dist/release/` also keeps older builds)
   and signs it into `SHA256SUMS.asc`, and copies `kosidhar-protondrive-release-key.asc` next to them. Signing changes
   the `.rpm`, so sign again after any rebuild.
6. **Check the packages as a user installs them.**
   ```bash
   packaging/linux/verify-release.sh
   ```
   - It first checks the signatures: `SHA256SUMS.asc` must be the release key's signature over `SHA256SUMS`, which must
     list exactly this version's files with matching checksums, and the release must carry the repository's key file.
     In Fedora, with the key imported, `rpm -K` must accept the `.rpm`.
   - **Never** pass `--unsigned` for a release. It skips the signature checks, for development builds, and ends with
     `checked, but unsigned: don't publish`.
   - It installs the `.deb` with `apt` in clean Ubuntu 22.04 and Debian 12 containers, and the `.rpm` with `dnf` in
     Fedora next to the packages that own the shared icon and MIME folders (checking it owns only its own folders and
     that its RPM header and 32-bit CPIO payload modes are clean for `rpm-ostree`), starts the daemon, the app and the
     drive helper, and checks that the Arch `PKGBUILD` matches this version, lists only `x86_64`, and points to the
     release tarball.
   - It checks Dolphin's status icons plugin: the tarball lists it; the `.deb` in Debian 13 and the `.rpm` in Fedora
     install it in Qt's plugin folder, and `QPluginLoader` loads it; and the tarball's `install.sh --system` in Debian
     13 skips it without Qt, installs it with Qt, and `--uninstall` removes it.
   - It also runs the tarball's `install.sh --user` and the AppImage's `AppRun` in Debian 13 as a normal user. Each
     installs the plugin in `~/.local/lib/qt6/plugins` and the Plasma login script in
     `~/.config/plasma-workspace/env`; Qt loads the plugin through the script's `QT_PLUGIN_PATH`; and `install.sh --user
     --uninstall` removes both. The release needs the `.AppImage` in `dist/release/` too.
   - It does the same for the plugin's Plasma 5 build in Debian 12, with Qt 5. The `.deb`'s copy loads, and the
     tarball's `install.sh --system` puts it in Qt 5's folder without asking for Qt 6. As a user, the tarball's
     `install.sh --user` and the AppImage put it in `~/.local/lib/qt5/plugins`, where Qt 5 loads it through the login
     script. The binaries' glibc check covers it too.
   - It must end with `are ready to publish` and exit 0. If anything says FAIL, stop and fix it; don't publish.
7. **Publish** as a full GitHub release, marked Latest, so the repository's sidebar shows it ("vX.Y.Z · Latest"). A
   pre-release is never Latest, and the sidebar would keep showing the previous one (#596).
   ```bash
   gh release create vX.Y.Z --latest --title "vX.Y.Z" --notes-file notes.md \
     kosidhar-protondrive-X.Y.Z-linux-amd64.deb kosidhar-protondrive-X.Y.Z-linux-x86_64.rpm \
     kosidhar-protondrive-X.Y.Z-linux-x86_64.AppImage kosidhar-protondrive-X.Y.Z-linux-x86_64.tar.gz \
     PKGBUILD SHA256SUMS SHA256SUMS.asc kosidhar-protondrive-release-key.asc
   ```
   The release notes:
   - start with the notice: *Not made by or affiliated with Proton AG. Proton Drive is a trademark of Proton AG. This
     is early software that syncs your files: keep backups.*
   - say what changed: this version's section of `CHANGELOG.md`, with its Added / Changed / Fixed headings and issue
     numbers;
   - say how to install (`sudo apt install ./…deb`, `sudo dnf install ./…rpm`).
   - contain no local paths, usernames or personal details.
8. **Close the release issue** with the release link.
9. **Optional:** install the new build on the owner's laptop, following "Install on the owner's laptop" in
   `CLAUDE.md`.

## Never

- **Don't change the Proton API identity** `external-drive-ubuntu_sync@0.1.0-alpha` (`src/sdk/fileOps.ts`,
  `scripts/build.ts`). Proton sees it. `set-version` deliberately leaves it alone.
- **No AI attribution** in commits, PRs or release notes: no `Co-authored-by`, no "Generated with". The repo is
  public.
- **Never force-push `main`,** delete a published tag, or upload another version's files to a release.
- **Don't skip `verify-release.sh`.** A package can build and install fine and still not start.

## When something changes

- **A newer Rust:** the container's Rust version is pinned in `packaging/linux/build-env/Dockerfile`
  (`RUST_VERSION`). If the project starts needing a newer Rust, update it there, or release builds fail.
- **Raising the oldest supported system** (glibc 2.35, Ubuntu 22.04) is a deliberate decision. Change the image in the
  Dockerfile, `GLIBC_LIMIT` in `package.sh` and `verify-release.sh`, and say so in the release notes.
