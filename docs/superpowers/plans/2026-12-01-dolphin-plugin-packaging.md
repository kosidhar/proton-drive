# Dolphin plugin packaging (#593, part 2) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The `.deb`, `.rpm`, Arch package and the tarball's `install.sh --system` install Dolphin's sync status plugin
where each system's Qt 6 looks, and the release check proves it loads.

**Architecture:** `package.sh` builds the plugin in the pinned `debian:13` image (new `build-dolphin-plugin.sh`) into
`release/protondrive_overlay.so`, and stages it at Arch's Qt path. `nfpm-contents.sh` maps that staged file to the
Debian and Fedora Qt paths with per-packager entries. `install.sh --system` asks Qt where its plugins go. The release
check installs each package in a KF6 container and loads the plugin with `QPluginLoader`.

**Tech Stack:** bash, nfpm 2.41.1, docker, CMake, Python 3 with PyQt6 (in the release check's containers only), Bun tests.

**Spec:** `docs/superpowers/specs/2026-12-01-dolphin-overlay-icons-design.md`, sections "Packaging" and "Settled after
the builder check". Part 1 (the plugin, PR #609) is merged.

## Global Constraints

- Staged at `usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` (Arch's Qt plugin folder, so the Arch package
  uses the staged tree as it is).
- `.deb`: `/usr/lib/<multiarch triplet>/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`, triplet
  `x86_64-linux-gnu` on x86_64 and `aarch64-linux-gnu` on aarch64.
- `.rpm`: `/usr/lib64/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`.
- Both through per-packager `contents` entries. The packages own none of these folders (#548): the only folders they
  own stay `/usr/share/protondrive`, `/usr/share/protondrive/tray`, `/usr/share/licenses/kosidhar-protondrive`.
- No new package dependencies (deb, rpm, Arch): only Dolphin loads the plugin, and Dolphin brings Qt and KF6.
- Built in the pinned `debian:13` image, `packaging/linux/build-env/dolphin-plugin.Dockerfile` (Qt 6.8, KF6 6.13).
- `package.sh`'s glibc 2.35 check (`GLIBC_LIMIT=2.35`) still covers only `protondrive`, `protondrive-gui` and
  `protondrive-vfs`; the plugin (glibc 2.41) is left out of it.
- `--skip-build` reuses the last build. `--native` builds it on the host when KF6 KIO's headers are there; otherwise it
  packages without the plugin and warns.
- The release check fails if the `.deb`, `.rpm` or tarball has no plugin.
- `install.sh --system` copies it to the folder `qtpaths6 --query QT_INSTALL_PLUGINS` names, and skips it when there's
  no Qt 6. `install.sh --user` doesn't change in this PR (that's part 3).
- Commits say `Refs #593` (part 3 closes it). No AI attribution anywhere: no `Co-Authored-By`, no "Generated with".
- Subagents may run docker builds in the worktree (`build-dolphin-plugin.sh`, `linux/dolphin/overlay/check.sh`). They
  never run `install.sh` on the host, `package.sh` or `verify-release.sh` (the controller runs those at the end), never
  touch `~/.local`, `~/.config`, `$XDG_RUNTIME_DIR/protondrive`, port 49152 or the keyring, and never contact Proton.

## Decisions (the planner's calls, beyond the spec)

1. **Qt folder fallback.** `qtpaths6` is a developer tool on Debian and Fedora, so a KDE desktop often lacks it.
   `install.sh` asks `qtpaths6`, then `qtpaths-qt6` (Fedora's name). With neither, it takes the first existing folder
   among `/usr/lib/*-linux-gnu/qt6/plugins`, `/usr/lib64/qt6/plugins`, `/usr/lib/qt6/plugins`.
2. **`nfpm-contents.sh` writes the per-packager entries**, not `nfpm.yaml`. That way a `--native` package with no
   plugin still builds.
3. **The release build runs the plugin's tests** (`ctest`) before copying it out.
4. **The release check loads the plugin with PyQt6's `QPluginLoader`**, so the check containers need no compiler. It
   checks the instance `inherits("KOverlayIconPlugin")`, the same test Dolphin's `qobject_cast` makes.
5. **The release check also runs the tarball's `install.sh --system` in `debian:13`.** It runs once before Qt is
   installed (expect the skip), once after (expect it to load), then `--uninstall` (expect the file gone).
6. **The AppImage carries the staged plugin from now on.** It stays unused until part 3. The Flatpak doesn't take the
   staged tree, so it's unaffected.
7. **The plugin is staged at 0644 and stripped** with `strip --strip-unneeded`.
8. **A `--native` build that can't build the plugin deletes any old `release/protondrive_overlay.so`,** so a stale
   build is never packaged.

## Review Focus

1. **A `--native` plugin built against a newer Qt or glibc than Debian 13's.** It won't load in Dolphin. Expect the
   release check's `debian:13` load to fail it (Task 4), and `package.sh --native` to say it's for local testing only.
2. **`install.sh --system` on a machine with no Qt 6.** Expect the install to finish (exit 0) and say the status icons
   were skipped (Task 3's string test; Task 4's container run).
3. **`install.sh --uninstall --system` leaving the plugin behind.** Dolphin would keep loading a plugin for an app that
   is gone. Expect it removed from every folder the install could have used (Task 3; Task 4's container run).
4. **An aarch64 build putting the plugin in the x86_64 triplet folder.** Expect the triplet to follow the build's
   architecture (Task 2's test with `aarch64-linux-gnu`).
5. **`--skip-build` with no plugin from an earlier build.** Expect a release build (no `--native`) to stop with an
   error naming the missing file, not to package without it (Task 1's test).

---

### Task 1: Build the plugin for the packages

**Files:**
- Create: `packaging/linux/build-dolphin-plugin.sh` (mode 0755)
- Modify: `packaging/linux/package.sh` (build step, `--skip-build`, staging, usage text)
- Test: `tests/packaging.test.ts` (new `describe('Dolphin\'s status icons plugin in the packages (#593)')`)

**Interfaces:**
- Produces: `release/protondrive_overlay.so`, the stripped plugin. When the build has one, it's staged at
  `$STAGE/usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`, mode 0644. The shell variable
  `PLUGIN="$ROOT/release/protondrive_overlay.so"` in `package.sh`.
- `build-dolphin-plugin.sh [--native]`. It exits 0 with the file written. On failure it exits non-zero, except a
  `--native` run without KF6 KIO's headers: that one prints a warning, deletes any old `release/protondrive_overlay.so`
  and exits 0.

- [ ] **Step 1: Write the failing tests** in `tests/packaging.test.ts`:
  - `build-dolphin-plugin.sh builds in the pinned Debian 13 image, offline, as the calling user, and tests before copying out`:
    - the file is executable and `bash -n` passes;
    - it contains `dolphin-plugin.Dockerfile`, `--network none`, `--user "$(id -u):$(id -g)"`, a read-only repo mount
      (`:/src:ro`), `-DCMAKE_BUILD_TYPE=Release`, `-DCMAKE_COMPILE_WARNING_AS_ERROR=ON`, `ctest` and
      `protondrive_overlay.so`;
    - `ctest` comes before the copy to the output.
  - `build-dolphin-plugin.sh --native warns and removes an old plugin when KF6 KIO can't be found`:
    - run it with `--native` and a `PATH` holding only a fake `cmake` that exits 1, plus links to `dirname`, `mkdir`
      and `rm`;
    - `ROOT` is a temp copy holding `packaging/linux/build-dolphin-plugin.sh`, `linux/dolphin/overlay/CMakeLists.txt`
      and an existing `release/protondrive_overlay.so`;
    - expect exit 0, stderr containing `warning` and `Dolphin`, and `release/protondrive_overlay.so` gone.
  - `package.sh builds the plugin with the release binaries, stages it for every format, and keeps it out of the glibc check`:
    - `package.sh` contains `"$HERE/build-dolphin-plugin.sh"` in the portable build branch and
      `"$HERE/build-dolphin-plugin.sh" --native` in the `--native` branch;
    - it contains `usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` and `install -Dm644`;
    - the `glibc-min.sh` call line names exactly the three programs and not `protondrive_overlay`.
  - `package.sh --skip-build stops when a release build has no plugin`:
    - run `package.sh --skip-build --formats tar` with `ROOT` a temp copy holding `package.sh`, `package.json`
      (`{"version":"0.0.0"}`) and an empty `release/`;
    - use a `PATH` of the tools it needs before staging (copy the approach of `package.sh stops at once, naming --native, when docker is missing`);
    - expect exit 1 and stderr naming `release/protondrive_overlay.so` and `--skip-build`;
    - the same with `--native` added gets past that check: stderr doesn't contain
      `error: release/protondrive_overlay.so is missing` (it fails later, at the missing programs, which is fine).

- [ ] **Step 2: Run them to see them fail**
  Run: `bun test tests/packaging.test.ts -t "plugin"`. Expected: FAIL, because `build-dolphin-plugin.sh` doesn't exist
  and `package.sh` has no plugin.

- [ ] **Step 3: Write `packaging/linux/build-dolphin-plugin.sh`**
  - **Default:**
    - `docker build -q -t protondrive-dolphin-plugin -f <Dockerfile> <build-env>`, as `linux/dolphin/overlay/check.sh` does;
    - `docker run --rm --network none --user "$(id -u):$(id -g)" -v "$ROOT:/src:ro" -v "$ROOT/release:/out" -e HOME=/tmp`;
    - inside it: configure `/src/linux/dolphin/overlay` into `/tmp/build` with
      `-DCMAKE_BUILD_TYPE=Release -DCMAKE_COMPILE_WARNING_AS_ERROR=ON`, build, run `ctest --output-on-failure`, then
      `install -m644` the built `protondrive_overlay.so` to `/out/`;
    - `mkdir -p "$ROOT/release"` first.
  - **`--native`:** the same configure, build and ctest with the host's `cmake` into `$ROOT/linux/dolphin/overlay/build-native`.
    - Add that folder to `.gitignore`.
    - If `cmake` is missing or configure fails: print to stderr
      `warning: KF6 KIO's headers aren't on this machine, so the packages won't have Dolphin's status icons (--native is for local testing only)`,
      delete `$ROOT/release/protondrive_overlay.so`, and exit 0.
    - A build or test failure after a good configure exits non-zero.
  - Header comment in the style of `build-portable.sh`: what it builds, for what, and usage.

- [ ] **Step 4: Change `packaging/linux/package.sh`**
  - **Build:** in the build branch, the portable path calls `"$HERE/build-dolphin-plugin.sh"` after `build-portable.sh`,
    and `--native` calls `"$HERE/build-dolphin-plugin.sh" --native`.
  - **After the build block, before `WORK=`:** set `PLUGIN="$ROOT/release/protondrive_overlay.so"`.
    - If it's missing and `NATIVE=0`: print
      `error: release/protondrive_overlay.so is missing: build without --skip-build` and exit 1.
    - If it's missing and `NATIVE=1`: print a warning that the packages have no Dolphin status icons, and go on.
  - **Staging:** when `$PLUGIN` exists:
    - `install -Dm644 "$PLUGIN" "$STAGE/usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so"`;
    - then `strip --strip-unneeded` on it, `2>/dev/null || true` like the other strips.
  - **Usage comment:** one line saying the packages also carry Dolphin's status icons plugin, built in Debian 13
    (`build-dolphin-plugin.sh`).

- [ ] **Step 5: Run the tests, and build for real**
  - Run: `bun test tests/packaging.test.ts`. Expected: PASS.
  - Run: `packaging/linux/build-dolphin-plugin.sh`. Expected: exits 0 with the ctest summary `100% tests passed`, and
    `release/protondrive_overlay.so` exists.
  - Run: `objdump -p release/protondrive_overlay.so | grep NEEDED`. Expected: it lists `libKF6KIOCore.so.6`.
  - Run: `bash linux/dolphin/overlay/check.sh`. Expected: still passes.

- [ ] **Step 6: Commit**
  `git add packaging/linux/build-dolphin-plugin.sh packaging/linux/package.sh .gitignore tests/packaging.test.ts`, then
  `git commit -m "build(packaging): build Dolphin's status icons plugin for the packages" -m "Refs #593"`

### Task 2: Each package puts it where its Qt looks

**Files:**
- Modify: `packaging/linux/nfpm-contents.sh`, `packaging/linux/package.sh` (pass the triplet),
  `packaging/linux/arch/PKGBUILD` (the `dolphin` optdepends text only)
- Test: `tests/rpmContents.test.ts`, `tests/packaging.test.ts` (the Arch `package()` test)

**Interfaces:**
- Consumes: the staged file from Task 1.
- Produces: `nfpm-contents.sh STAGE [DEB_MULTIARCH]`. Every staged file under `usr/lib/qt6/plugins/` becomes two
  entries instead of one:
  - `packager: deb`, at `/usr/lib/$DEB_MULTIARCH/qt6/plugins/<rest>`;
  - `packager: rpm`, at `/usr/lib64/qt6/plugins/<rest>`.

  Both entries keep the staged file as `src`, with the usual mode rule. If such a file is staged and `DEB_MULTIARCH` is
  empty, the script exits 1, writes `nfpm-contents.sh: a Qt plugin is staged, so the Debian multiarch triplet is needed`
  to stderr, and prints nothing to stdout.

- [ ] **Step 1: Write the failing tests** in `tests/rpmContents.test.ts`. Let `contents()` take an optional triplet
  argument.
  - `a staged Qt plugin goes to Debian's and Fedora's Qt folders, never Arch's, and owns no folder (#593)`:
    - stage `usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` (0644) and
      `usr/lib/systemd/user/protondrive.service`, and run with `x86_64-linux-gnu`;
    - the plugin entries are exactly:
      - `{dst: '/usr/lib/x86_64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so', packager: 'deb', mode 0644}`;
      - `{dst: '/usr/lib64/qt6/plugins/kf6/overlayicon/protondrive_overlay.so', packager: 'rpm', mode 0644}`;
    - both have the staged file as `src`;
    - no entry's `dst` starts with `/usr/lib/qt6/`;
    - the service file is still listed once with no `packager`;
    - the `type: dir` entries are unchanged: none under `/usr/lib`.
  - `the Debian folder follows the build's triplet`: with `aarch64-linux-gnu`, the deb entry's `dst` is
    `/usr/lib/aarch64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`.
  - `a staged Qt plugin without a triplet is refused`: expect exit 1, stdout empty, stderr containing
    `multiarch triplet`. Because of this case, `contents()`'s empty-stderr assertion moves into the callers that expect
    success.
  - `package.sh passes the build's triplet`:
    - `package.sh` sets `DEB_MULTIARCH=x86_64-linux-gnu` in the `x86_64)` case and `DEB_MULTIARCH=aarch64-linux-gnu`
      in the aarch64 case;
    - it calls `nfpm-contents.sh" "$STAGE" "$DEB_MULTIARCH"`.
- In `tests/packaging.test.ts`, extend `installs the tarball bin, share and lib into /usr, and never install.sh`:
  - also put `lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` in the tarball root;
  - assert it lands at `usr/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`.
- New test `the Arch package names the status icons in dolphin's optdepends, and adds no dependency`:
  - the PKGBUILD's `dolphin:` optdepends line contains `status icons`;
  - `depends=` is unchanged:
    `depends=('glibc' 'gcc-libs' 'libxkbcommon' 'vulkan-icd-loader' 'hicolor-icon-theme' 'fuse3')`.

- [ ] **Step 2: Run them to see them fail**
  Run: `bun test tests/rpmContents.test.ts tests/packaging.test.ts`. Expected: the new rpmContents and optdepends tests
  FAIL. The extended Arch test may already pass, since `package()` copies `lib` whole; that's fine, it pins the path.

- [ ] **Step 3: Implement**
  - `nfpm-contents.sh`: handle `usr/lib/qt6/plugins/*` files as the Interfaces block says.
  - `package.sh`: add `DEB_MULTIARCH` to the `case "$ARCH"` arms, and pass it to `nfpm-contents.sh`.
  - `PKGBUILD`: the optdepends line becomes
    `'dolphin: KDE Plasma Dolphin right-click menu and sync status icons'`.

- [ ] **Step 4: Run the tests**
  Run: `bun test tests/rpmContents.test.ts tests/packaging.test.ts`. Expected: PASS.

- [ ] **Step 5: Commit**
  `git commit -m "build(packaging): install Dolphin's plugin in each distribution's Qt folder" -m "Refs #593"`

### Task 3: `install.sh --system`, the docs and the changelog

**Files:**
- Modify: `packaging/linux/install.sh`, `README.md` (the KDE row of the desktop table), `docs/INSTALL.md` (the
  **KDE Plasma** line), `CHANGELOG.md`
- Test: `tests/packaging.test.ts`

**Interfaces:**
- Consumes: the tarball layout `$SRC_Root/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` (Task 1's staging),
  and `$SRC_Root/release/protondrive_overlay.so` when run from the source tree.
- Produces: `qt6_plugin_dirs` in `install.sh`. It prints the candidate Qt 6 plugin folders, one per line, most likely
  first, with duplicates removed:
  1. the output of `qtpaths6 --query QT_INSTALL_PLUGINS`, then of `qtpaths-qt6 --query QT_INSTALL_PLUGINS`, each only
     when the tool exists and its answer is an existing absolute folder;
  2. then each existing folder among `/usr/lib/*-linux-gnu/qt6/plugins`, `/usr/lib64/qt6/plugins`,
     `/usr/lib/qt6/plugins`, in that order.

  It prints nothing when there's no Qt 6.

- [ ] **Step 1: Write the failing tests** in `tests/packaging.test.ts`:
  - `install.sh --system puts Dolphin's plugin in Qt's plugin folder, and only in system mode`:
    - it defines `qt6_plugin_dirs()`;
    - it contains `qtpaths6`, `qtpaths-qt6` and `--query QT_INSTALL_PLUGINS`;
    - the three fallback folders appear in the order above;
    - the install copies to `kf6/overlayicon/protondrive_overlay.so` under the first folder, with `install -Dm644`;
    - the copy sits inside an `if [ "$MODE" = "system" ]` block;
    - it reads both `lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` and `release/protondrive_overlay.so`;
    - with no folder it prints `Qt 6 isn't installed, so Dolphin's status icons were skipped`.
  - `install.sh --uninstall removes the plugin from every folder qt6_plugin_dirs names`: the uninstall branch loops over
    `qt6_plugin_dirs` and runs `rm -f` on `kf6/overlayicon/protondrive_overlay.so`.
  - `qt6_plugin_dirs prefers what qtpaths6 says, and prints nothing without Qt 6`. This one runs the function:
    - extract it from `install.sh` with a regex, from `qt6_plugin_dirs() {` to the matching closing `}` at the start
      of a line, and run it with `bash -c`;
    - run it with `PATH` set to a temp bin folder holding only the fakes and links to any tools the function calls,
      so a real `qtpaths6` on the machine can't answer;
    - put a fake `qtpaths6` on `PATH` that prints a temp folder, and expect that folder first in the output;
    - point the fake at a folder that doesn't exist, and expect it left out;
    - with `qtpaths6` and `qtpaths-qt6` both missing, expect only the fallback folders that exist on this machine,
      computed in the test with the same three globs.

- [ ] **Step 2: Run them to see them fail**
  Run: `bun test tests/packaging.test.ts -t "plugin"`. Expected: the three new tests FAIL.

- [ ] **Step 3: Implement in `install.sh`**
  - **The function:** define `qt6_plugin_dirs` as above.
  - **Install:** in both the tarball and the source-tree branches, if the plugin file is there and `MODE=system`:
    - take the first folder from `qt6_plugin_dirs`;
    - `install -Dm644` the plugin to `<folder>/kf6/overlayicon/protondrive_overlay.so`;
    - print `    Dolphin's status icons: <that path>`;
    - with no folder, print the skip line.
  - **Uninstall:** remove `kf6/overlayicon/protondrive_overlay.so` from every folder `qt6_plugin_dirs` prints.
  - **Not:** `--user` gets nothing new; part 3 adds it.

- [ ] **Step 4: Docs and changelog**
  - **`README.md`:** the KDE Plasma (Dolphin) row of the desktop table becomes:
    `The drive, the app, the right-click menu in a **Proton Drive** submenu, and on Plasma 6 the status icons, with the .deb, .rpm, Arch package or \`install.sh --system\` (not yet with the AppImage or \`--user\`)`.
    Keep the table valid.
  - **`docs/INSTALL.md`:** the **KDE Plasma:** line also says that on Plasma 6 Dolphin shows the status icons after
    Dolphin is restarted (close every Dolphin window).
  - **`CHANGELOG.md`:** under `## [Unreleased]` → `### Added`, add:
    `- Dolphin on KDE Plasma 6 now shows each item's sync status icon, as GNOME Files and Nemo do, when Proton Drive is installed from the .deb, .rpm or Arch package, or with \`install.sh --system\`. The AppImage and \`install.sh --user\` get them in a later release (#593).`

- [ ] **Step 5: Run the tests**
  Run: `bun test tests` and `bunx tsc --noEmit`. Expected: all pass; `tests/readme.test.ts` still passes.

- [ ] **Step 6: Commit**
  `git commit -m "feat(dolphin): install the status icons plugin with install.sh --system" -m "Refs #593"`

### Task 4: The release check

**Files:**
- Create: `packaging/linux/check-dolphin-plugin.py` (mode 0755)
- Modify: `packaging/linux/verify-release.sh` (a new step 5 before the PKGBUILD step; the header comment; the final
  "ready to publish" line names the plugin)
- Test: `tests/releasing.test.ts`

**Interfaces:**
- `check-dolphin-plugin.py`, run as `python3 check-dolphin-plugin.py` in a container with PyQt6 and KIOCore.
  - It creates a `QCoreApplication`.
  - It takes `QLibraryInfo.path(QLibraryInfo.LibraryPath.PluginsPath)` and joins
    `kf6/overlayicon/protondrive_overlay.so`.
  - It prints exactly one line and exits:
    - `plugin-ok: <path>`, exit 0, when the file exists, `QPluginLoader(path).instance()` isn't `None`, and the
      instance `inherits("KOverlayIconPlugin")`;
    - otherwise `plugin-bad: <reason>`, exit 1. The reason is the missing path, `loader.errorString()`, or
      `not a KOverlayIconPlugin`.
- The verify script's new variable: `PLUGIN_DEB_IMAGE="${PLUGIN_DEB_IMAGE:-debian:13}"`. The `.rpm` plugin check runs
  in each of `RPM_IMAGES`. `IMAGES` stays `ubuntu:22.04 debian:12`.

- [ ] **Step 1: Write the failing tests** in `tests/releasing.test.ts`:
  - `verify-release.sh checks that each package carries Dolphin's plugin where Qt looks, and that it loads (#593)`:
    - `bash -n` passes;
    - it contains `PLUGIN_DEB_IMAGE="${PLUGIN_DEB_IMAGE:-debian:13}"` and `check-dolphin-plugin.py`;
    - it contains the three expected paths: `/usr/lib/x86_64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`,
      `/usr/lib64/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`, and the tarball's
      `lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`;
    - it contains `python3-pyqt6`, `libkf6kiocore6` and `libKF6KIOCore.so.6()(64bit)`;
    - it contains `install.sh --system`, `install.sh --system --uninstall` and
      `Qt 6 isn't installed, so Dolphin's status icons were skipped`;
    - it contains `plugin-ok`;
    - `IMAGES="${IMAGES:-ubuntu:22.04 debian:12}"` is unchanged.
  - `check-dolphin-plugin.py compiles and speaks plugin-ok / plugin-bad`:
    - `python3 -m py_compile` exits 0, writing its bytecode to a temp folder (set `PYTHONPYCACHEPREFIX`) so the repo
      gets no `__pycache__`;
    - the source contains `QPluginLoader`, `PluginsPath`, `inherits("KOverlayIconPlugin")`, `plugin-ok: ` and
      `plugin-bad: `.

- [ ] **Step 2: Run them to see them fail**
  Run: `bun test tests/releasing.test.ts`. Expected: the two new tests FAIL.

- [ ] **Step 3: Write `check-dolphin-plugin.py`** as the Interfaces block says, with a docstring naming #593 and that
  Dolphin finds the plugin in Qt's `kf6/overlayicon` folder.

- [ ] **Step 4: Add step 5 to `verify-release.sh`**, following the existing steps' PASS/FAIL style and `failed=1`:
  - **5a. The tarball:** `tar -tzf "$DIST/$TAR"` lists
    `kosidhar-protondrive-$VERSION-linux-x86_64/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`. The Arch
    package takes it from there.
  - **5b. The `.deb` in `$PLUGIN_DEB_IMAGE`:**
    - `apt-get install -y -qq /pkgs/$DEB python3-pyqt6 libkf6kiocore6`;
    - print each `dpkg -L kosidhar-protondrive` line ending in `/protondrive_overlay.so` as `plugin-file: <path>`;
    - run the check script, mounted read-only like `check-rpm-modes.py`;
    - PASS only if the `plugin-file:` lines are exactly the one Debian path, and `plugin-ok:` is printed.
  - **5c. The tarball's installer in `$PLUGIN_DEB_IMAGE`:**
    - extract the tarball to `/tmp`;
    - run `install.sh --system` before any Qt is installed, and expect exit 0 plus the skip line;
    - `apt-get install -y -qq python3-pyqt6 libkf6kiocore6`;
    - run `install.sh --system` again, then the check script, and expect `plugin-ok:`;
    - run `install.sh --system --uninstall`, then test that
      `/usr/lib/x86_64-linux-gnu/qt6/plugins/kf6/overlayicon/protondrive_overlay.so` is gone, printing
      `plugin-removed` if so;
    - PASS only with all three.
  - **5d. The `.rpm` in each `$RPM_IMAGES`:**
    - `dnf install -y /pkgs/$RPM python3-pyqt6 'libKF6KIOCore.so.6()(64bit)'`;
    - print the `rpm -ql kosidhar-protondrive` lines ending in `/protondrive_overlay.so` as `plugin-file:`;
    - run the check script;
    - PASS only if the lines are exactly the one Fedora path, and `plugin-ok:` is printed.
  - **Package names:** if a container reports a package name as unknown, find the right one (`apt-cache search kiocore`,
    `dnf provides`) and say so in the report. Never drop the check.

- [ ] **Step 5: Run the tests**
  Run: `bun test tests/releasing.test.ts`, then `bun test tests`. Expected: PASS.

- [ ] **Step 6: Commit**
  `git commit -m "build(release): check Dolphin's plugin loads from each package" -m "Refs #593"`

### After the tasks: the end-to-end run (controller)

1. `packaging/linux/package.sh --formats "deb rpm tar"` in the worktree, without `--native`. Expected:
   `dist/release/` has the `.deb`, `.rpm`, tarball and `PKGBUILD`.
2. `packaging/linux/verify-release.sh`. Expected: every step PASSes, including step 5's four checks, and the last line
   says the packages are ready.
3. Any failure goes back to the task that owns it as a fix round.
