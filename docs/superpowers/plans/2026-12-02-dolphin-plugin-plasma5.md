# Dolphin's status icons on Plasma 5 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Dolphin on Plasma 5 shows the same sync status icons as on Plasma 6, from the `.deb`, `.rpm`, tarball
(`--system`, `--user`) and AppImage (#617).

**Architecture:** The plugin's one source tree builds twice: Qt 6/KF6 as now, and Qt 5/KF5 in a pinned Ubuntu 22.04
container. Every format except Arch carries the KF5 copy in Qt 5's folders. `install.sh`, the AppImage and the one
Plasma login script handle it by the KF6 plugin's rules, and the release check proves Qt 5 loads it in Debian 12.

**Tech Stack:** C++17, Qt 5.15 / KF5 5.92 and Qt 6.8 / KF6 6.13, CMake, POSIX sh and bash, Bun tests, Docker.

**Spec:** `docs/superpowers/specs/2026-12-02-dolphin-overlay-plasma5-design.md`, which extends
`docs/superpowers/specs/2026-12-01-dolphin-overlay-icons-design.md`. Issue #617. Branch `feat/617-dolphin-plasma5`
from `main` (069e7e0). The last commit says `Fixes #617`.

## Global Constraints

- **Plasma 6 stays as it is:** every KF6 path, message and behaviour. Existing tests pass unmodified, except where a
  task says otherwise.
- **KF5 paths:**
  - stage: `usr/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`
  - tarball: `lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`
  - AppImage: `usr/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`
  - user copy: `~/.local/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`
  - `.deb`: `/usr/lib/<multiarch>/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`
  - `.rpm`: `/usr/lib64/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`
  - release build output: `release/protondrive_overlay_kf5.so`
- **Floors:** Qt 5.15 and KF5 5.92. Built in `ubuntu:22.04` pinned by digest, and the plugin's glibc need must not pass
  2.35.
- **KF5 detection:** a library folder holding `libKF5KIOWidgets.so.5`. Its `qt5/plugins` is Qt 5's plugin folder, and its
  `libQt5Core.so.5` is checked for the `Qt_5.15` tag: a library that has `Qt_5.0` but not `Qt_5.15` is too old. Folders
  searched, in order: `$host/usr/lib/$(uname -m)-linux-gnu`, `$host/usr/lib/*-linux-gnu`, `$host/usr/lib64`,
  `$host/usr/lib`. Here `$host` is `PROTONDRIVE_HOST_ROOT` (the test hook).
- **The login script:**
  - It stays one file, `protondrive-qt-plugins.sh`, with first line `# X-Kosidhar-ProtonDrive=true`.
  - For each N in 6, then 5, it appends `$HOME/.local/lib/qtN/plugins` to `QT_PLUGIN_PATH` once, unless a package has
    `kfN/overlayicon/protondrive_overlay.so` in `/usr/lib/*-linux-gnu/qtN/plugins`, `/usr/lib64/qtN/plugins` or
    `/usr/lib/qtN/plugins`.
  - It leaves no helper variable behind, and works in `sh`, `dash` and `bash`.
- **A user copy exists with the login script:** `install.sh --user` and the AppImage write the script while either of
  their user copies is in place, and take it back (`install.sh` by its marker, the AppImage by `cmp`) only when neither
  is.
- **The AppImage notification** fires only when it first writes the script, `KDE_SESSION_VERSION`=N, and the KFN copy
  is in place. The text is unchanged.
- **New `install.sh` lines,** with four leading spaces:
  - `Dolphin's status icons (Plasma 5): <path>`
  - `Dolphin's status icons (Plasma 5): already installed in <dir>/kf5/overlayicon`
  - `This Qt 5 is older than 5.15, so Dolphin's status icons (Plasma 5) were skipped`

  With no KF5 KIO, nothing about Plasma 5 is printed. `Dolphin shows them after you log out and back in.` is still
  printed once, when the script is new.
- **Rules from CLAUDE.md:**
  - Commits are conventional and say `Refs #617`; the last one says `Fixes #617`. No AI attribution anywhere.
  - Test first.
  - Subagents never run `install.sh` on the host except in tests with a temporary HOME, and never touch `~/.local`,
    `~/.config` or the daemon.
  - `package.sh` and `verify-release.sh` are run by the controller only.

## Review Focus

1. **A Plasma 6 system that also has KF5's KIO** (some old KDE apps): both copies, one script, and the notification
   only for the session's version. Pinned in Task 4: `(p3)`.
2. **Upgrading from a KF6-only user install:** a package later takes the KF6 copy back while the KF5 copy stays, so the
   script must stay. Pinned in Task 3 (`script stays while one copy is left`) and Task 4: `(p4)`.
3. **An AppImage record written by the KF6-only version:** a later run adds the KF5 lines and keeps the KF6 ones.
   Pinned in Task 4: `(p5)`.
4. **`QT_PLUGIN_PATH` already holding one of the two folders,** or set and empty: each folder is appended once, in
   order 6 then 5. Pinned in Task 3: login script tests.
5. **KF5 KIO in `/usr/lib64` (openSUSE, Fedora with KF5):** the user copy goes in, and the Qt 5 check reads
   `/usr/lib64/libQt5Core.so.5`. Pinned in Task 3: `KF5 in lib64`.

---

### Task 1: The plugin builds and passes its tests against Qt 5 and KF5

**Files:**
- Modify: `linux/dolphin/overlay/CMakeLists.txt`, `linux/dolphin/overlay/src/httpreply.h`,
  `linux/dolphin/overlay/src/httpreply.cpp`, and any file Qt 5 needs (behind `QT_VERSION` checks)
- Create: `linux/dolphin/overlay/src/qt5compat.h` (Qt 5 only: a minimal `QByteArrayView` with just what the sources
  use), `packaging/linux/build-env/dolphin-plugin-kf5.Dockerfile`
- Modify: `linux/dolphin/overlay/check.sh`, `packaging/linux/build-dolphin-plugin.sh`
- Test: the existing C++ tests (`ctest`) in both builds; `tests/packaging.test.ts`
- Spec: record the measured needs under "Build"

**Interfaces:**
- Produces:
  - `cmake -DQT_MAJOR_VERSION=5` (default 6);
  - Docker image tag `protondrive-dolphin-plugin-kf5`;
  - `build-dolphin-plugin.sh` writes `release/protondrive_overlay.so` and `release/protondrive_overlay_kf5.so`.
    `--native` writes the KF6 one only, and removes any old `release/protondrive_overlay_kf5.so`.

- [ ] **Step 1: Write the failing text tests** in `tests/packaging.test.ts`, describe `the Plasma 5 plugin build (#617)`:
  - the Dockerfile's first `FROM` matches `/^FROM ubuntu:22\.04@sha256:[0-9a-f]{64}$/m` and installs `qtbase5-dev`,
    `libkf5kio-dev`, `libkf5coreaddons-dev`, `extra-cmake-modules`, `cmake`, `g++`;
  - `build-dolphin-plugin.sh` contains `-DQT_MAJOR_VERSION=5`, `protondrive-dolphin-plugin-kf5`,
    `/out/protondrive_overlay_kf5.so` and `rm -f "$OUT/protondrive_overlay_kf5.so"`;
  - `check.sh` contains `dolphin-plugin-kf5.Dockerfile` and `-DQT_MAJOR_VERSION=5`;
  - `CMakeLists.txt` contains `cmake_minimum_required(VERSION 3.22)` and `QT_MAJOR_VERSION`.
- [ ] **Step 2: Run** `bun test tests/packaging.test.ts`. Expected: these fail.
- [ ] **Step 3: CMake.**
  - `QT_MAJOR_VERSION` is a cache STRING, default `6`. With 5: `find_package(Qt5 5.15 …)`,
    `find_package(KF5KIO 5.92 …)`, `find_package(KF5CoreAddons 5.92 …)`. Use `Qt${QT_MAJOR_VERSION}::` and
    `KF${QT_MAJOR_VERSION}::` targets.
  - `cmake_minimum_required(VERSION 3.22)`. Add `if(CMAKE_COMPILE_WARNING_AS_ERROR AND CMAKE_VERSION VERSION_LESS 3.24)`
    `add_compile_options(-Werror)`.
  - Pin the Dockerfile with `docker pull ubuntu:22.04`, then `docker image inspect --format '{{index .RepoDigests 0}}'`.
- [ ] **Step 4: Port.** Build in the container with `-DQT_MAJOR_VERSION=5 -DCMAKE_COMPILE_WARNING_AS_ERROR=ON` until
  it builds with no warnings and `ctest` passes. The known gaps:
  - `QByteArrayView`: include `<QByteArrayView>` on Qt 6 and `qt5compat.h` on Qt 5;
  - `QByteArray` indexed by `qsizetype` (ambiguous in Qt 5): use a form that compiles in both, such as `.at()` for
    reads.
  The plugin-load test loads the KF5 build as it loads the KF6 one, and passes.
- [ ] **Step 5: Scripts.** `check.sh` builds and tests both images (KF6 unchanged, then KF5).
  `build-dolphin-plugin.sh` builds both in containers (offline, as the user, repo read-only) and copies each out only
  when its tests pass.
- [ ] **Step 6: Measure.** On the KF5 build output: `packaging/linux/glibc-min.sh <so>` (must be ≤ 2.35), and the
  `GLIBCXX_*` and `Qt_5.*` version needs (`objdump -T <so> | grep -o 'GLIBCXX_[0-9.]*\|Qt_5[.0-9]*' | sort -uV | tail`).
  Write them into the spec's Build section. If the Qt need isn't `Qt_5.15`, use the measured tag in Tasks 3 and 4.
- [ ] **Step 7: Run** `linux/dolphin/overlay/check.sh` (both builds pass) and `bun test tests/packaging.test.ts`
  (passes).
- [ ] **Step 8: Commit** `feat(dolphin): build the status icons plugin for Plasma 5 (Qt 5, KF5) too`, `Refs #617`.

### Task 2: Every package but Arch carries the KF5 plugin

**Files:**
- Modify: `packaging/linux/package.sh`, `packaging/linux/nfpm-contents.sh`, `packaging/linux/arch/PKGBUILD`
- Test: `tests/packaging.test.ts`

**Interfaces:**
- Consumes: `release/protondrive_overlay_kf5.so` (Task 1).
- Produces: the stage path in Global Constraints. Through the stage, the tarball and AppImage paths come for free.

- [ ] **Step 1: Write failing tests** in `tests/packaging.test.ts`, next to the existing KF6 ones and in their style:
  - `package.sh` stages `release/protondrive_overlay_kf5.so` at
    `"$STAGE/usr/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so"` and strips it. A release build without it
    stops with `error: release/protondrive_overlay_kf5.so is missing: build without --skip-build`, and a `--native` one
    warns `warning: release/protondrive_overlay_kf5.so is missing, so the packages have no Dolphin status icons for
    Plasma 5`.
  - `nfpm-contents.sh` on a fake stage holding both plugins, with multiarch `x86_64-linux-gnu`, emits
    `/usr/lib/x86_64-linux-gnu/qt5/plugins/kf5/overlayicon/protondrive_overlay.so` (packager deb) and
    `/usr/lib64/qt5/plugins/kf5/overlayicon/protondrive_overlay.so` (packager rpm). The KF6 entries are unchanged, and
    no `type: dir` entry is under `qt5`. A staged `qt5` plugin with no multiarch is an error, as for `qt6`.
  - `PKGBUILD` removes `"${pkgdir}/usr/lib/qt5"` after its `cp -a`.
- [ ] **Step 2: Run** `bun test tests/packaging.test.ts`. Expected: these fail.
- [ ] **Step 3: Implement.** Add the `usr/lib/qt5/plugins/*` case and widen the multiarch guard to `qt5`.
- [ ] **Step 4: Run** `bun test tests/packaging.test.ts`. Expected: pass.
- [ ] **Step 5: Commit** `feat(packaging): ship the Plasma 5 status icons plugin in the deb, rpm, tarball and AppImage`,
  `Refs #617`.

### Task 3: `install.sh` and the login script handle the KF5 plugin

**Files:**
- Modify: `packaging/linux/install.sh`, `linux/dolphin/protondrive-qt-plugins.sh`, `docs/INSTALL.md` (the tarball and
  AppImage removal lists get the KF5 user copy)
- Test: `tests/dolphinUserInstall.test.ts`

**Interfaces:**
- Consumes: the tarball path (Task 2) and `release/protondrive_overlay_kf5.so` (Task 1).
- Produces:
  - `kf5_lib_dir`: prints the first library folder holding `libKF5KIOWidgets.so.5`, or nothing;
  - `install_dolphin_plugin_kf5 SRC`: places or takes back the KF5 copy and prints the KF5 lines;
  - `sync_login_script LOGIN`: user mode only. It writes the script while either user copy exists, and otherwise takes
    ours back by its marker. It prints the "log out" line only when the script is new, and warns if the write fails.
  - The KF6 `install_dolphin_plugin` keeps its output. Its script handling moves into `sync_login_script`, called once
    after both plugins at both call sites: the tarball uses `lib/qt5/...` and `share/...`, the source tree
    `release/protondrive_overlay_kf5.so`.
  - Uninstall: `--system` removes the KF5 plugin from `$(kf5_lib_dir)/qt5/plugins`. `--user` removes the KF5 copy and
    the `qt5/plugins/kf5/overlayicon`, `kf5`, `plugins` and `qt5` folders it empties, and the script as now.

- [ ] **Step 1: Write failing tests** in a new describe `install.sh and the Plasma 5 plugin (#617)`. Reuse `build()`,
  extended with an option for a fake KF5 host: `usr/lib/x86_64-linux-gnu/libKF5KIOWidgets.so.5` and the folder
  `usr/lib/x86_64-linux-gnu/qt5/plugins`, plus the tarball's KF5 plugin.
  - `installs the KF5 copy and the login script`: the copy's bytes match. The output has
    `    Dolphin's status icons (Plasma 5): <home>/.local/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so\n` and
    the "log out" line once; a second run doesn't print it.
  - `without KF5's KIO nothing about Plasma 5`: no copy, and no `Plasma 5` in the output.
  - `a package's KF5 plugin takes ours back`, for each of the three package folders: the KF5 copy is gone and the
    `already installed in …/kf5/overlayicon` line is printed.
  - `script stays while one copy is left`: KF6 and KF5 hosts. Then a package KF6 plugin appears: the KF6 copy is gone,
    the KF5 copy and the script stay. Then a package KF5 plugin appears: both copies and the script are gone, and a
    user's own script at that path stays.
  - `Qt 5 older than 5.15 is skipped`: `libQt5Core.so.5` tagged `Qt_5.0`…`Qt_5.14` skips with the exact line and takes
    back an earlier copy. Tagged up to `Qt_5.15` installs.
  - `KF5 in lib64`: KIO and `libQt5Core.so.5` under `usr/lib64` install the copy, and an old Qt there is skipped.
  - `--uninstall removes the KF5 copy and its empty folders`.
  - Login script (in the existing `the login script appends once` describe, for each shell):
    - with neither package plugin, `QT_PLUGIN_PATH` ends `<home>/.local/lib/qt6/plugins:<home>/.local/lib/qt5/plugins`;
    - each folder appears once when the variable already holds one of them, or is set and empty;
    - a package's `kf5` plugin in each of the three folders leaves the `qt5` folder out and keeps the `qt6` one;
    - no `_pd` variable is left.
- [ ] **Step 2: Run** `bun test tests/dolphinUserInstall.test.ts`. Expected: the new tests fail and the old ones pass.
- [ ] **Step 3: Implement** per the Interfaces and Global Constraints. In `install.sh`, the Qt 5 check is the Qt 6 one
  with `Qt_5.0` and `Qt_5.15` (or Task 1's measured tag).
- [ ] **Step 4: Run** `bun test tests/dolphinUserInstall.test.ts tests/packaging.test.ts`. Expected: all pass,
  existing tests unmodified.
- [ ] **Step 5: Commit** `feat(install): install Dolphin's Plasma 5 status icons plugin`, `Refs #617`.

### Task 4: The AppImage handles the KF5 plugin

**Files:**
- Modify: `packaging/linux/appimage/AppRun`
- Test: `tests/appimageAppRun.test.ts`

**Interfaces:**
- Consumes: the AppImage path (Task 2) and the login script (Task 3).
- Produces: in `integrate_file_managers`:
  - `qp5`: the KF5 user path; `ap5`: the AppImage's KF5 copy;
  - `packaged_plugin5`: the three package folders, as for KF6;
  - `qt5_too_old`: `libQt5Core.so.5` in the same four folders as `qt6_too_old`.
  - Each version is handled only when its KIO library is found (`has_lib 'libKF5KIOWidgets.so.5'` and
    `has_lib 'libKF6KIOCore.so.6'`). A package's copy or a too-old Qt takes that version's copy back; otherwise
    `own_put` places it.
  - The script is put while either copy is ours and in place, and taken back (with its record line) when neither is.
    That's only checked when at least one KIO library is found.
  - A system install takes back both copies and the script.

- [ ] **Step 1: Write failing tests** (`withKf5(env)` puts `usr/lib/x86_64-linux-gnu/libKF5KIOWidgets.so.5`; the fake
  AppDir stages the KF5 copy; `pluginPath5(env)`):
  - `(p1) KF5 alone: the KF5 copy and the script, with one notification in a Plasma 5 session`: the copy's bytes and
    mode `0o644`, both in the record, and `notified(env)` equal to `[NOTIFY]` with `KDE_SESSION_VERSION: '5'`.
  - `(p2) KF5 alone in a Plasma 6 session: both files, no notification`.
  - `(p3) KF5 and KF6: both copies, one script, one notification` (session 6).
  - `(p4) a package's KF6 plugin takes back only the KF6 copy; the KF5 copy and the script stay`. Then a package's KF5
    plugin (for each of `qt5-deb`, `qt5-lib64`, `qt5-lib`) takes back the rest, and the record has neither line.
  - `(p5) a record from a KF6-only run gains the KF5 lines and keeps the KF6 ones`.
  - `(p6) Qt 5 older than 5.15: no KF5 copy, and an earlier one is taken back`.
  - `(p7) a system install takes back the KF5 copy too`. `(p8) a --user install is left alone` (the `userbin`
    package).
- [ ] **Step 2: Run** `bun test tests/appimageAppRun.test.ts`. Expected: the new tests fail and the old ones pass.
- [ ] **Step 3: Implement** per the Interfaces.
- [ ] **Step 4: Run** `bun test tests/appimageAppRun.test.ts`. Expected: all pass, existing tests unmodified.
- [ ] **Step 5: Commit** `feat(appimage): set up Dolphin's Plasma 5 status icons`, `Refs #617`.

### Task 5: The release check proves Qt 5 loads it; docs

**Files:**
- Modify: `packaging/linux/check-dolphin-plugin.py`, `packaging/linux/verify-release.sh`, `RELEASING.md` (step 5),
  `README.md`, `docs/USER_GUIDE.md`, `docs/INSTALL.md`, `CHANGELOG.md` (the #593 line, or a new line)
- Test: `tests/releasing.test.ts`

**Interfaces:**
- Consumes: Tasks 1-4.
- Produces:
  - `check-dolphin-plugin.py --qt5`: PyQt5 and `kf5/overlayicon`. Without it, behaviour is unchanged. Output is the
    same `plugin-ok:` or `plugin-bad:` lines.
  - `PLUGIN_KF5_IMAGE="${PLUGIN_KF5_IMAGE:-debian:12}"`.
  - `run_as_user IMAGE PACKAGES SCRIPT`: the existing calls pass `"$PLUGIN_DEB_IMAGE" "python3-pyqt6 libkf6kiocore6"`.

- [ ] **Step 1: Write failing text tests** in `tests/releasing.test.ts`, describe `the release check covers Plasma 5 (#617)`:
  - the tarball step also requires `$TAR_DIR/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`;
  - step 1's glibc check includes the KF5 plugin;
  - a `debian:12` step installs the `.deb` with `python3-pyqt5 libkf5kiowidgets5`, requires the one file
    `/usr/lib/x86_64-linux-gnu/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`, and runs
    `python3 /check-dolphin-plugin.py --qt5 || true`;
  - the Fedora step's plugin file list is exactly the KF6 and `/usr/lib64/qt5/...` paths;
  - two user steps in `$PLUGIN_KF5_IMAGE` (labels `(tarball --user, Plasma 5)` and `(AppImage, Plasma 5)`) require
    `plugin-ok: /home/$USER_NAME/.local/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`, and the tarball one
    also requires `uninstall: exit 0` and its `removed:` lines;
  - the ready line still names every file;
  - `check-dolphin-plugin.py` has `--qt5`, `PyQt5` and `kf5`.
- [ ] **Step 2: Run** `bun test tests/releasing.test.ts`. Expected: these fail.
- [ ] **Step 3: Implement** the checker flag and the steps. Docs say "Plasma 5 and 6" where they say "Plasma 6" about
  status icons. INSTALL's removal lists come from Task 3. The CHANGELOG says Plasma 5 too.
- [ ] **Step 4: Run** `bun test tests` and `bunx tsc --noEmit`. Expected: all pass.
- [ ] **Step 5: Commit** `feat(release): check that Qt 5 loads Dolphin's Plasma 5 status icons plugin`, with
  `Fixes #617`.

### After the tasks (controller)

1. Run `packaging/linux/package.sh`, then `packaging/linux/verify-release.sh`. Every step must pass, the new Plasma 5
   steps included.
2. Run the checks from CLAUDE.md.
3. Open the PR.
