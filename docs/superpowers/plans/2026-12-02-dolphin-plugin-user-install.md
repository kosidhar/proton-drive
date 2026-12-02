# Dolphin's Status Icons for the AppImage and `install.sh --user` Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Dolphin on Plasma 6 shows the sync status icons for people who install with the AppImage or
`install.sh --user`, by putting the plugin in `~/.local/lib/qt6/plugins` and adding a Plasma login script that puts
that folder on `QT_PLUGIN_PATH`. This is part 3 of #593 and closes it.

**Architecture:** One shared login script, `linux/dolphin/protondrive-qt-plugins.sh`, staged by `package.sh` into
every format at `usr/share/protondrive/protondrive-qt-plugins.sh`. `install.sh --user` copies the plugin and the
script. The AppImage's `AppRun` does the same under #554's rules (record, own unchanged copies only, no symlinks,
nothing when a package has the plugin). `verify-release.sh` proves both work end to end in Debian 13. Qt loads the
plugin through the script's `QT_PLUGIN_PATH`.

**Tech Stack:** bash (`install.sh`, `verify-release.sh`), POSIX sh (`AppRun`, the login script), Bun tests, PyQt6
(`check-dolphin-plugin.py`), docker.

**Spec:** `docs/superpowers/specs/2026-12-01-dolphin-overlay-icons-design.md`, sections "AppImage and `--user`" and
"Settled after the builder check". Issue #593. Parts 1 (#609) and 2 (#614) are merged.

**Branch:** `feat/593-dolphin-plugin-user-install`, in a new worktree from `origin/main`. One PR. Commits say `Refs #593`,
and the last one says `Fixes #593`.

## Global Constraints

- Plugin path: `~/.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`.
- Login script: `~/.config/plasma-workspace/env/protondrive-qt-plugins.sh`, or `$XDG_CONFIG_HOME/plasma-workspace/env/…`
  when that is set (Plasma looks there through `QStandardPaths`). It "adds `~/.local/lib/qt6/plugins` to
  `QT_PLUGIN_PATH` only if it isn't there already", and "appends `~/.local/lib/qt6/plugins` after any value already set,
  and never replaces it".
- "The first time, the user is told that Dolphin's icons appear after logging out and back in": "`install.sh --user`
  prints it"; "the AppImage sends one desktop notification, when it first writes the login script".
- The AppImage follows #554's rules: "recorded in its record file; only its own unchanged copies are taken back; never
  through symlinks; nothing when a package install already provides the plugin."
- "A package already provides it" means "the plugin file exists in one of the three package paths: Debian multiarch,
  `/usr/lib64` or `/usr/lib`. In that case nothing is copied and no login script is written."
- "`install.sh --uninstall` removes both files."
- The plugin as built needs glibc 2.33, `GLIBCXX_3.4.29` and Qt 6.8 (measured in #614). The spec's "2.41" is stale.
- Copy, used verbatim:
  - install.sh, first time: `    Dolphin shows them after you log out and back in.`
  - install.sh, package has it: `    Dolphin's status icons: already installed in <dir>/kf6/overlayicon`
  - AppImage notification: `notify-send --app-name="Proton Drive" -- "Dolphin's sync status icons" "Dolphin shows them after you log out and back in."`
- Repository rules (`CLAUDE.md`):
  - no AI attribution anywhere in git;
  - test first;
  - `bun test tests`, `bunx tsc --noEmit` and the Python tests pass;
  - a `CHANGELOG.md` line under Unreleased.
- **Safety for implementers:**
  - Never touch the real `~/.local`, `~/.config`, `$XDG_RUNTIME_DIR/protondrive`, port 49152 or the keyring.
  - Never run `install.sh` or `AppRun` except in the tests below, which use a temporary `HOME`, `XDG_CONFIG_HOME`,
    `XDG_DATA_HOME` and `PROTON_DRIVE_CACHE_DIR`. Their `PATH` must start with a folder of no-op stubs for
    `systemctl`, `update-desktop-database`, `update-mime-database`, `gtk-update-icon-cache`, `qtpaths6`, `qtpaths-qt6`
    and `notify-send`.
  - Never `--system` on the host.
  - Never run `package.sh` or `verify-release.sh`: the controller runs those.

## Review Focus

1. **A second login in the same boot.** `QT_PLUGIN_PATH` already holds the folder, inherited from systemd. Expected:
   unchanged, never a duplicate entry. Pinned in Task 1, `the login script appends once`.
2. **A home folder with a space or a `$` in its name** (`/home/John Smith`). Expected: the script and the installer
   still name the right folder. Pinned in Task 1, `the login script appends once` and `install.sh --user installs`.
3. **A package's plugin next to an AppImage or `--user` copy.** The user copy comes first on `QT_PLUGIN_PATH`, so a
   stale one would shadow the package's. Expected: the user copy and the script are taken back. Pinned in Task 1,
   `a package's plugin`, and Task 2, `(s3)`.
4. **An unwritable `~/.config`, or a `plasma-workspace/env` that is a file.** Expected: the AppImage still starts and
   passes the exit code through, and no notification is sent. Pinned in Task 2, `(s6)`.
5. **`--user --uninstall` on a home with none of it, or with a user's own file at the script's path.** Expected: it
   exits 0, reaches the end, and keeps the user's file. Pinned in Task 1, `install.sh --user --uninstall`.

---

### Task 1: The login script and `install.sh --user`

**Files:**
- Create: `linux/dolphin/protondrive-qt-plugins.sh`
- Modify:
  - `packaging/linux/install.sh`: `qt6_plugin_dirs`, `install_dolphin_plugin`, the uninstall block and both call sites;
  - `packaging/linux/package.sh`: staging, next to the tray script;
  - `docs/INSTALL.md`: the tarball section;
  - `docs/superpowers/specs/2026-12-01-dolphin-overlay-icons-design.md`.
- Test:
  - `tests/dolphinUserInstall.test.ts` (new);
  - `tests/packaging.test.ts` (adjust the existing #593 install.sh text tests that assume system mode only).

**Interfaces:**
- Produces:
  - **The login script:** `linux/dolphin/protondrive-qt-plugins.sh`, mode 644. Its first line is the marker
    `# X-Kosidhar-ProtonDrive=true`.
  - **The staged copy:** `usr/share/protondrive/protondrive-qt-plugins.sh` in every format (Task 2's AppRun reads
    `$HERE/usr/share/protondrive/protondrive-qt-plugins.sh`; Task 3 checks the tarball and the AppImage for it).
  - **The test hook:** `PROTONDRIVE_HOST_ROOT` in `install.sh`, a fake root prefixed to the fallback Qt folders in
    `qt6_plugin_dirs`. It has the same name and meaning as `AppRun`'s.

- [ ] **Step 1: Write the failing tests** in `tests/dolphinUserInstall.test.ts`.
  - **`the login script appends once`:** source the script with `sh -c '. "$1"; printf %s "${QT_PLUGIN_PATH-unset}"'`
    and `HOME='/h/John Smith$'`. Let `P` be `/h/John Smith$/.local/lib/qt6/plugins`.

    | `QT_PLUGIN_PATH` before | After |
    |---|---|
    | unset | `P` |
    | `""` | `P` |
    | `/a` | `/a:P` |
    | `/a:P:/b` | unchanged |
    | `P` | unchanged |

    Sourcing it twice in one shell gives `/a:P` from `/a`. Run it with `/bin/sh` (dash on Ubuntu) and with `bash`.
  - **`install.sh --user installs the plugin and the login script`:** build a fake tarball in a temp dir:
    - `install.sh` copied in;
    - `bin/protondrive`, `bin/protondrive-gui` and `bin/protondrive-vfs`, as executable stubs;
    - `share/icons/hicolor/` and `share/applications/io.github.kosidhar.ProtonDrive.desktop`;
    - `share/protondrive/protondrive-qt-plugins.sh`, copied from the repo;
    - `lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`, any bytes.

    Use `PROTONDRIVE_HOST_ROOT=<tmp>/host`, with an empty `<tmp>/host/usr/lib/qt6/plugins/`, so Qt 6 is "installed".
    Use `HOME='<tmp>/John Smith$'`, and the stub `PATH` from Global Constraints followed by `/usr/bin:/bin`. Then
    assert:
    - exit 0;
    - `$HOME/.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` is byte-equal to the tarball's;
    - `$HOME/.config/plasma-workspace/env/protondrive-qt-plugins.sh` is byte-equal to
      `linux/dolphin/protondrive-qt-plugins.sh`;
    - stdout has `    Dolphin's status icons: $HOME/.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`;
    - stdout has `    Dolphin shows them after you log out and back in.`;
    - a second run exits 0 and doesn't print that line;
    - with `XDG_CONFIG_HOME` set, the script goes under it instead.
  - **`without Qt 6 it skips`:** with an empty host root and the stubbed `qtpaths6` and `qtpaths-qt6` exiting 1, assert:
    - exit 0;
    - stdout has `    Qt 6 isn't installed, so Dolphin's status icons were skipped` and
      `    Run this again after installing Dolphin to add them.`;
    - neither file exists.
  - **`a package's plugin blocks the copy and takes ours back`:** run once with Qt 6, then put a plugin at each of
    these in turn:
    - `<host>/usr/lib/x86_64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`;
    - `<host>/usr/lib64/qt6/plugins/…`;
    - `<host>/usr/lib/qt6/plugins/…`.

    Re-run each time and assert:
    - our plugin and our login script are gone;
    - stdout has `    Dolphin's status icons: already installed in <that dir>/kf6/overlayicon`;
    - a login script at that path without the marker line stays byte for byte.
  - **`install.sh --user --uninstall removes both, and only ours`:**
    - after an install, `--user --uninstall` exits 0, prints `==> Uninstalled Proton Drive.`, and removes the plugin
      and the script;
    - the empty `kf6/overlayicon`, `kf6`, `plugins` and `qt6` folders under `~/.local/lib` are gone too;
    - a script without the marker survives;
    - on a fresh home with none of it, it still exits 0 and prints that line.
  - **`package.sh stages the login script`:** a text test. `package.sh` contains
    `install -Dm644 "$ROOT/linux/dolphin/protondrive-qt-plugins.sh" "$STAGE/usr/share/protondrive/protondrive-qt-plugins.sh"`.

- [ ] **Step 2: Run them and watch them fail.**
  Run `bun test tests/dolphinUserInstall.test.ts`. Expected: FAIL (the script is missing; nothing is installed).

- [ ] **Step 3: Write `linux/dolphin/protondrive-qt-plugins.sh`.**
  - Line 1 is the marker. Then a two-line comment: what it is (#593), and that Plasma runs it at login.
  - Then a `case ":${QT_PLUGIN_PATH-}:"` that does nothing when `":$HOME/.local/lib/qt6/plugins:"` is in it.
    Otherwise it sets `QT_PLUGIN_PATH="${QT_PLUGIN_PATH:+$QT_PLUGIN_PATH:}$HOME/.local/lib/qt6/plugins"` and exports it.
  - Write it in POSIX sh: Plasma sources it with `/bin/sh` (`startplasma.cpp`, `sourceFiles`).

- [ ] **Step 4: Change `install.sh`.**
  - **`qt6_plugin_dirs`:** prefix the four fallback candidates with `"$host"`, where
    `local host="${PROTONDRIVE_HOST_ROOT:-}"` is a test hook, with the same comment as AppRun's. The order and the
    deduplication stay the same.
  - **`install_dolphin_plugin PLUGIN LOGIN_SCRIPT`:**
    - **System mode:** unchanged.
    - **User mode:**
      - Without Qt 6 (`qt6_plugin_dirs` prints nothing), print the same two skip lines.
      - If any listed folder has `kf6/overlayicon/protondrive_overlay.so`, a package has it. Then:
        - remove `$PREFIX/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`;
        - remove the login script when its first line is the marker (`grep -qx`);
        - print the "already installed in" line.
      - Otherwise:
        - `install -Dm644` the plugin to `$PREFIX/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`;
        - note whether the login script exists, then `install -Dm644` it to
          `${XDG_CONFIG_HOME:-$HOME/.config}/plasma-workspace/env/protondrive-qt-plugins.sh`;
        - print the path line, and the log-out line only if the script didn't exist before.
    - Update the comment above it: no longer "system installs only".
  - **Call sites:**
    - tarball: `install_dolphin_plugin "$SRC_Root/lib/…/protondrive_overlay.so" "$SRC_Root/share/protondrive/protondrive-qt-plugins.sh"`;
    - source tree: `… "$SRC_Root/release/protondrive_overlay.so" "$SRC_Root/linux/dolphin/protondrive-qt-plugins.sh"`.
  - **Uninstall,** next to the system-mode loop: an `elif`/`else` user-mode branch.
    - Remove the user plugin.
    - `rmdir` the four folders, deepest first, with `2>/dev/null || true`.
    - Remove the login script only when it starts with the marker.
    - Update the loop's comment.
    - Nothing here may fail under `set -e`.

- [ ] **Step 5: Stage the script in `package.sh`,** with the exact line from Step 1, next to the tray script's
  `install`. Every format carries it, because the packages share one tree. The packages never use it: about 400
  bytes, in a folder they already own.

- [ ] **Step 6: Update `tests/packaging.test.ts`'s #593 install.sh tests.** The copy is no longer system-only, and
  `qt6_plugin_dirs` has `"$host"`. Keep every assertion that still holds: the order of the fallbacks, the uninstall
  loop inside the system block, and the skip lines.

- [ ] **Step 7: Docs.**
  - **`docs/INSTALL.md`, the tarball section:** replace "Only `--system` adds Dolphin's sync status icons. On Plasma
    6, …" with: both add them on Plasma 6. After `--system`, Dolphin shows them once every Dolphin window is closed;
    after `--user`, after you log out and back in.
  - **The spec:**
    - **Packaging:** change "It needs a newer glibc than 2.35 (2.41)" to the measured needs: glibc 2.33,
      `GLIBCXX_3.4.29` and Qt 6.8. It is still left out of `package.sh`'s 2.35 check.
    - **"Not yet checked":** replace it with what Plasma 6.4's `startplasma-wayland.cpp` and `startplasma.cpp` do.
      `runEnvironmentScripts()` sources `plasma-workspace/env/*.sh` with `/bin/sh`. Then `syncDBusEnvironment()` sends
      the whole environment to D-Bus's and systemd's launch environment before `startPlasmaSession`. So the script
      reaches Dolphin, and `environment.d` isn't needed. A real Plasma 6 session confirms it after release.
    - **"Settled after the builder check":** add one bullet. The script is one shared file, staged in every format,
      and its first line is a marker that `--uninstall` checks.

- [ ] **Step 8: Run the checks.**
  - `bun test tests/dolphinUserInstall.test.ts tests/packaging.test.ts`: PASS.
  - Then `bun test tests` and `bunx tsc --noEmit`: PASS.

- [ ] **Step 9: Commit.**
  `feat(dolphin): install.sh --user adds Dolphin's status icons with a Plasma login script`, body `Refs #593`.

### Task 2: The AppImage

**Files:**
- Modify:
  - `packaging/linux/appimage/AppRun`: `integrate_file_managers`;
  - `docs/INSTALL.md`: the AppImage section;
  - `README.md`: the KDE row;
  - `docs/USER_GUIDE.md`: the status icons section;
  - `CHANGELOG.md`: the Unreleased #593 line.
- Test: `tests/appimageAppRun.test.ts`

**Interfaces:**
- Consumes (from Task 1):
  - the AppImage's copy, at `$HERE/usr/share/protondrive/protondrive-qt-plugins.sh`;
  - the plugin, already in the AppImage at `$HERE/usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`, because
    the AppDir is a copy of the stage.
- Produces: what Task 3 checks end to end. In Debian 13 with `libkf6kiocore6`, a run as a user writes both files.

- [ ] **Step 1: Extend the test fixture.**
  - `fakeAppDir()` also gets:
    - a fake plugin at `usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`;
    - the repo's login script at `usr/share/protondrive/protondrive-qt-plugins.sh`;
    - a `notify-send` stub in `usr/bin`, which appends `notify:$*` to `calls`. AppRun puts `$HERE/usr/bin` first on
      `PATH`, so no test can send a real notification.
  - Add `withKf6(env)`, which writes `<host>/usr/lib/x86_64-linux-gnu/libKF6KIOCore.so.6`.
  - Add `withPackage` kinds `qt-deb`, `qt-lib64` and `qt-lib`, which write the plugin under the host's matching Qt
    folder.

- [ ] **Step 2: Write the failing tests.**

  | Test | Setup | Expect |
  |---|---|---|
  | **(s)** | KF6 present; the first run | the plugin at `<home>/.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`, byte-equal and mode 644; the script at `<home>/.config/plasma-workspace/env/protondrive-qt-plugins.sh`, byte-equal; both listed in the record; exactly one `notify:` call, with the Global Constraints arguments |
  | **(s)**, second run | — | no new `notify:` line; the record and both files unchanged |
  | **(s)**, `XDG_CONFIG_HOME` | `XDG_CONFIG_HOME` set | the script goes under it |
  | **(s2)** | without KF6 | neither file, no `notify:` |
  | **(s3)** | for each of `qt-deb`, `qt-lib64`, `qt-lib`, a package's plugin on a fresh home | nothing written, no `notify:` |
  | **(s3)**, earlier copy | a package's plugin after an earlier AppImage run | ours are taken back, and their lines leave the record |
  | **(s4)** | a system package (`withPackage(env, 'bin')`) after a run | both taken back. A script the user edited is kept (k7's rule). A `~/.local/lib/qt6` that became a symlink to a folder with an identical plugin isn't followed: that file stays (k6's rule) |
  | **(s5)** | a `--user` install (`userbin`) | the AppImage writes neither file, sends no `notify:`, and leaves existing copies alone |
  | **(s6)** | `<home>/.config/plasma-workspace/env` is a regular file | the app still runs and passes its exit code through; no `notify:` |
  | **(s7)** | a file the AppImage didn't write at the script's path, or the plugin's | never overwritten, and no `notify:` |
  | **(k)** | the existing test | also asserts neither new file is written |

- [ ] **Step 3: Run them and watch them fail.**
  Run `bun test tests/appimageAppRun.test.ts`. Expected: the new tests FAIL; the old ones PASS.

- [ ] **Step 4: Change `AppRun`'s `integrate_file_managers`.**
  - **`take_back FILE COPY [STOP]`:** the symlink walk stops at `STOP`, which defaults to `$data` (today's behaviour).
    Call it with `"$HOME"` for the plugin and with `"$config"` for the script, where
    `config="${XDG_CONFIG_HOME:-$HOME/.config}"`.
  - **`packaged_plugin`:** true when the plugin exists under the host's three package folders:
    - `"$host"/usr/lib/*-linux-gnu/qt6/plugins/kf6/overlayicon/`
    - `"$host"/usr/lib64/qt6/plugins/kf6/overlayicon/`
    - `"$host"/usr/lib/qt6/plugins/kf6/overlayicon/`
  - **The system-install branch:** also take back the plugin and the script, before it removes the record.
  - **After the Nemo and Nautilus block:** skip all of this when `$HOME` or `$config` holds a newline, because the
    record is one path per line. Otherwise, when `has_lib 'libKF6KIOCore.so.6'` and both AppImage copies exist:
    - **A package has the plugin:** take both back. Drop their two lines from `$mine` with `grep -vxF`.
    - **Otherwise:**
      1. `own_put` the plugin (644).
      2. Only if that worked, note whether the script exists, then `own_put` it (644).
      3. If it was new and `own_put` worked, run the `notify-send` line from Global Constraints, guarded by
         `command -v notify-send`. Run it in the foreground: notify-send returns as soon as the notification server
         answers.
  - Update the comment above the function to name the plugin and the script.

- [ ] **Step 5: Run the tests.** `bun test tests/appimageAppRun.test.ts`: PASS, all of them.

- [ ] **Step 6: Docs.**
  - **`docs/INSTALL.md`, the AppImage list:** add a bullet. On KDE Plasma 6, Dolphin's sync status icons: the plugin
    in `~/.local/lib/qt6/plugins` and a login script in `~/.config/plasma-workspace/env`, unless a package already
    has them. Dolphin shows them after you log out and back in, and the AppImage says so once.
  - **The "If you delete it" sentence:** say the status icons stop showing too.
  - **`README.md`'s KDE row:** the status icons come with every install. After the AppImage or `install.sh --user`,
    Dolphin shows them after you log out and back in. Drop "(not yet with the AppImage or `--user`)".
  - **`docs/USER_GUIDE.md`:** "KDE's Dolphin has no status icons (they need a compiled KDE plugin)" is stale since
    #614. Replace it: the icons appear in GNOME Files, Cinnamon's Nemo and, on Plasma 6, Dolphin, which also has the
    right-click menu below.
  - **`CHANGELOG.md`:** rewrite the Unreleased #593 line. Dolphin on KDE Plasma 6 shows each item's sync status
    icon, as Files and Nemo do, with every install:
    - the .deb, .rpm and Arch package and `install.sh --system` once Dolphin restarts;
    - the AppImage and `install.sh --user` after you log out and back in. They add a Plasma login script so Dolphin
      finds the plugin in `~/.local/lib`.

- [ ] **Step 7: Run the checks.**
  `bun test tests`, `bunx tsc --noEmit`, `python3 linux/nautilus/test_proton_drive_nautilus.py` and
  `python3 linux/tray/test_proton_drive_tray.py`: PASS.

- [ ] **Step 8: Commit.**
  `feat(appimage): add Dolphin's status icons, with the Plasma login script, under #554's rules`, body `Refs #593`.

### Task 3: The release check covers `--user` and the AppImage

**Files:**
- Modify:
  - `packaging/linux/check-dolphin-plugin.py`;
  - `packaging/linux/verify-release.sh`: step 5, the required files and the header;
  - `RELEASING.md`: step 5.
- Test: `tests/releasing.test.ts` (the #593 describe block)

**Interfaces:**
- Consumes:
  - Task 1's tarball path `$TAR_DIR/share/protondrive/protondrive-qt-plugins.sh`;
  - Task 1's install.sh output lines;
  - Task 2's AppRun behaviour.
- Produces: `check-dolphin-plugin.py` finds the plugin the way Dolphin does. It walks
  `QCoreApplication.libraryPaths()` (the `QT_PLUGIN_PATH` folders first, then Qt's own) and loads the first
  `kf6/overlayicon/protondrive_overlay.so`. It prints `plugin-ok: <that path>`, or
  `plugin-bad: not in any of Qt's plugin folders: <folders>`.

- [ ] **Step 1: Write the failing tests** in `tests/releasing.test.ts`. These are text tests, like the existing ones.
  - **`the checker finds the plugin the way Dolphin does`:** `check-dolphin-plugin.py` uses `libraryPaths()` and no
    longer `QLibraryInfo.path(`. It still compiles (`python3 -m py_compile`). It still prints `plugin-ok: ` and
    `plugin-bad: `.
  - **`verify-release.sh requires the AppImage and checks the login script in the tarball`:**
    - `APPIMAGE="kosidhar-protondrive-$VERSION-linux-x86_64.AppImage"` is in the required-files loop;
    - 5a also looks for `$TAR_DIR/share/protondrive/protondrive-qt-plugins.sh`.
  - **`verify-release.sh runs the tarball's install.sh --user in Debian 13 as a user`:** in `$PLUGIN_DEB_IMAGE`, with
    `python3-pyqt6 libkf6kiocore6`, as a non-root user made with `useradd -m`. The script:
    1. runs `./install.sh --user`;
    2. checks stdout has `Dolphin shows them after you log out and back in.`;
    3. sources `~/.config/plasma-workspace/env/protondrive-qt-plugins.sh`, then runs the checker;
    4. requires `plugin-ok: /home/<user>/.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`;
    5. runs `./install.sh --user --uninstall`, then checks both files are gone.
  - **`verify-release.sh runs the AppImage's AppRun in Debian 13 as a user`:** the same image and packages. As the
    user:
    1. `"$AI" --appimage-extract` into the home folder (no FUSE needed);
    2. `APPIMAGE=/pkgs/$APPIMAGE sh squashfs-root/AppRun --version`;
    3. check that both files exist;
    4. source the script, then require the checker's `plugin-ok:` path to be the user one.

  Every new step prints `PASS …` or `FAIL …` and sets `failed=1`, never aborting under `set -e`. It keeps 5b's
  `|| true` around the checker.

- [ ] **Step 2: Run them and watch them fail.**
  Run `bun test tests/releasing.test.ts`. Expected: the new tests FAIL.

- [ ] **Step 3: Implement the checker change, then the two steps in `verify-release.sh`.**
  - Name them 5e (tarball `--user`) and 5f (AppImage).
  - Mount the checker read-only, as 5b–5d do.
  - Update the header comment and the final "ready to publish" line to name the AppImage.
  - The existing 5b, 5c and 5d keep passing: with no `QT_PLUGIN_PATH`, `libraryPaths()` starts with Qt's own folder.

- [ ] **Step 4: Update `RELEASING.md` step 5.** The tarball's `install.sh --user` and the AppImage, run as a user in
  Debian 13, install the plugin and the login script. Qt loads the plugin through the script's `QT_PLUGIN_PATH`, and
  `--user --uninstall` removes both.

- [ ] **Step 5: Run the checks.**
  `bun test tests/releasing.test.ts`, then `bun test tests` and `bunx tsc --noEmit`: PASS. Also run
  `bash -n packaging/linux/verify-release.sh`.

- [ ] **Step 6: Commit.**
  `test(release): check Dolphin's status icons from install.sh --user and the AppImage`, body `Fixes #593`.

### After the tasks (controller)

1. **Build and check the release.** Run `packaging/linux/package.sh`, then `packaging/linux/verify-release.sh`. Every
   step must PASS, 5e and 5f included.
2. **Review and open the PR.** Run the final whole-branch review, then open the PR. After the merge:
   - remove the worktree;
   - delete the branch;
   - comment on #593 with what was done and what differs from the plan;
   - open the Plasma 5 issue, after asking the owner, since it's public.
