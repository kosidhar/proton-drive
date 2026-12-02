# Dolphin's sync status icons on Plasma 5 (#617)

Approved by the owner on 2026-12-02. Extends [the Plasma 6 design](2026-12-01-dolphin-overlay-icons-design.md) (#593),
whose rules hold here unless this says otherwise.

## Intent

#593 gave Dolphin on Plasma 6 the status icons Files and Nemo show. Plasma 5 was left out (that design's approach C).
Kubuntu 22.04 and 24.04, Debian 12 and other KDE Frameworks 5 desktops are still widely used, and their Dolphin shows
nothing. This gives them the same icons, from every install that reaches them.

## Goals

- Dolphin on Plasma 5 shows the same emblems as on Plasma 6, from the `.deb`, the `.rpm`, the tarball (`--system` and
  `--user`) and the AppImage.
- The Plasma 6 plugin, its install rules and its tests stay as they are.

## Non-goals

- The Arch package: Arch has no Plasma 5, so it leaves the KF5 plugin out.
- Dolphin's right-click menu on Plasma 5 (#553's menu): unchanged.
- Plasma 5 versions older than Kubuntu 22.04's (KDE Frameworks 5.92, Qt 5.15).

## Anti-goals

Those of #593: a Dolphin freeze or crash, a wrong reassuring emblem, talking to anything but this user's daemon. Also:
a user copy that hides a package's newer plugin, and anything that changes what a Plasma 6 system gets.

## Approaches

- **A. One source, built twice (chosen).** A CMake switch builds the same sources against Qt 6 and KF6 (as now) or Qt 5
  and KF5. A trial build against Ubuntu 22.04's Qt 5.15.3 and KF 5.92 configured cleanly and failed only in
  `httpreply.{h,cpp}`: Qt 5 has no `QByteArrayView`, and two places index a `QByteArray` with a `qsizetype`. The plugin
  file and the tests weren't reached, since they link that code. So the port is a small compatibility layer.
- **B. A copy of the source for KF5.** Every fix would have to be made twice.
- **C. Say Plasma 5 isn't supported.** The owner chose to support it.

## Design

### Build

- `linux/dolphin/overlay/CMakeLists.txt` takes `QT_MAJOR_VERSION` (6 by default, or 5). With 5 it needs Qt 5.15 and
  KF5 5.92 (KIO and CoreAddons). The Qt 6 build behaves exactly as before. Source changes are limited to what Qt 5
  needs, and Qt 5-only code sits behind `QT_VERSION` checks.
- CMake 3.22 (Ubuntu 22.04's) must configure it. It only knows `CMAKE_COMPILE_WARNING_AS_ERROR` from 3.24, so on older
  CMake that option adds `-Werror` itself.
- The Qt 5 build runs the same unit tests and the same plugin-load test.
- It's built and tested in a pinned `ubuntu:22.04` container (Qt 5.15.3, KF 5.92, glibc 2.35, the release's limit),
  offline, like the KF6 build in `debian:13`. `build-dolphin-plugin.sh` builds both and leaves
  `release/protondrive_overlay.so` (KF6) and `release/protondrive_overlay_kf5.so`. `--native` stays KF6 only.
- Measured on the build: glibc 2.33, `GLIBCXX_3.4.29` and `Qt_5.15`. It links `libKF5KIOWidgets.so.5`: in KF5,
  `KOverlayIconPlugin` is in KIOWidgets, not KIOCore as in KF6.
- Qt 5 has no `QTest::failOnWarning`, so the tests use a helper (`tests/failonwarning.h`). On Qt 5 it collects
  warnings and fails the test in `cleanup()`. A test that expects a warning calls `ignoreWarning()`.
- CI: `check.sh` builds and tests both, in the existing required job, so the required checks don't change.

### Where Dolphin looks

Plasma 5's Dolphin loads overlay plugins from `kf5/overlayicon` in each of Qt's plugin paths. Checked in the binaries
of Dolphin 21.12 (Ubuntu 22.04), which has `kf5/overlayicon` as one literal, and Dolphin 22.12 (Debian 12), which has
`/overlayicon` and builds the `kf5` part separately. Qt 5 puts `QT_PLUGIN_PATH` first, as Qt 6 does. Plasma 5's
`startplasma` runs `~/.config/plasma-workspace/env/*.sh` at login, as Plasma 6's does.

### Packages

- The stage holds it at `usr/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`.
- The `.deb` installs it at `/usr/lib/<multiarch>/qt5/plugins/...`, and the `.rpm` at `/usr/lib64/qt5/plugins/...`,
  the same way `nfpm-contents.sh` maps the Qt 6 folder. Those folders are the system's, never owned here.
- The tarball has `lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`, and the AppImage
  `usr/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so`.
- The Arch `PKGBUILD` drops `usr/lib/qt5`.

### `install.sh` and the AppImage

The KF5 plugin follows the KF6 plugin's rules, with Qt 5's folders:

- `--system` puts it in Qt 5's own plugin folder.
- `--user` and the AppImage put it in `~/.local/lib/qt5/plugins/kf5/overlayicon/`.
- A package's copy wins: when one is installed, the user copy is taken back.
- A Qt older than 5.15 is skipped. Qt 5 tags its symbols by minor version too: Ubuntu 22.04's 5.15.3 has `Qt_5.0` …
  `Qt_5.15`. The check looks for `Qt_5.15` (or the measured need) in `libQt5Core.so.5`.
- The AppImage uses the same record, `own_put` and `take_back`.
- It's installed only where KF5's KIOWidgets is (`libKF5KIOWidgets.so.5`, which the plugin links), since Qt 5 alone
  is on many GNOME systems. The library
  folder holding it also gives Qt 5's plugin folder (`<libdir>/qt5/plugins`) and `libQt5Core.so.5`. Without it,
  `install.sh` says nothing about Plasma 5.

### The login script

`protondrive-qt-plugins.sh` stays one script. It adds `~/.local/lib/qt5/plugins` and `~/.local/lib/qt6/plugins` to
`QT_PLUGIN_PATH`, each only when no package has that version's plugin. Qt 5 and Qt 6 apps share the variable
harmlessly: each looks only in its own `kfN/overlayicon` and rejects the other version's plugins.

`install.sh` writes the script when it installs either plugin, and removes it (by its marker) only when neither user
copy is left. The AppImage does the same with its record. The AppImage's "log out and back in" notification, when it first
writes the script, is shown in a Plasma N session (`KDE_SESSION_VERSION`=N) only when the KFN plugin is in place.

### The release check

In `debian:12`:
- the `.deb` installs the KF5 plugin at `/usr/lib/x86_64-linux-gnu/qt5/plugins/kf5/overlayicon/`, and Qt 5 loads it;
- the tarball's `install.sh --user` and the AppImage, run as a user, put it under `~/.local/lib/qt5/plugins`, and Qt 5
  finds and loads it through the login script.

The checker does this with PyQt5. The `.rpm`'s file list is checked for `/usr/lib64/qt5/...`. The existing Plasma 6
steps stay.

### Docs

README, INSTALL, USER_GUIDE: "Plasma 5 and 6". A CHANGELOG line.

## Left to the builder

The shape of the compatibility layer, the exact messages, how the checker picks Qt 5, and the measured needs.
