# Sync status icons in Dolphin (#593): design

## Why

GNOME Files and Nemo show each item's sync state as an emblem: kept on this device, downloaded, partly here, online
only, syncing, needs attention. Dolphin shows none. Since #553 it has right-click actions, but status icons need a
compiled KDE plugin. KDE is the default desktop on Bazzite, Kubuntu, Fedora KDE and others, and the user waiting for
this on Reddit runs the AppImage on Bazzite (Plasma 6).

## Goals

- Dolphin on Plasma 6 shows, for every item in the sync folder, the same emblem Files shows, and keeps it current as
  states change.
- Dolphin never waits on the plugin. If the daemon is down, slow or answers nonsense, items just show no emblem.
- Shipped in the `.deb`, the `.rpm`, the Arch package and tarball (system and `--user` installs), and the AppImage.

## Non-goals

- Plasma 5 (KF5): a follow-up issue, filed when this lands.
- Changing the daemon or its API: the plugin is one more client of the routes Files and Nemo use.
- Dolphin's right-click menu: done in #553.
- The Flatpak: a host Dolphin can't load a plugin from inside it.

## Anti-goals

- **A Dolphin freeze or crash.** The plugin runs inside Dolphin's process, so a hang hangs Dolphin and a crash closes
  it. So: no blocking call on Dolphin's thread, defensive parsing of everything the socket sends, and bounded memory.
- **A wrong reassuring emblem.** An unknown state shows no emblem, never "kept" or "downloaded".
- **Talking to anything but this user's daemon.** The same socket and folder-trust rule as the Nemo extension.

## Approaches

- **A. Plasma 6 only, in deb, rpm and Arch.** Smallest. Doesn't reach AppImage users.
- **B. A plus the AppImage and `--user` installs (chosen).** Qt finds plugins only in its own folder or through
  `QT_PLUGIN_PATH`, so a per-user install also writes a Plasma login script that sets it. Icons then appear after
  logging out and back in. It reaches the Bazzite user who asked.
- **C. B plus Plasma 5.** A second build against KF5 (Qt 5) for Kubuntu 24.04 and Debian 12, about a third more work,
  for a desktop being phased out.

The owner chose B on 2026-12-01.

## Design

### The plugin

- **What it is:** a `KOverlayIconPlugin`, which lives in KIOCore in KF6, written in C++17 against Qt 6 (Core, Network)
  and KF6 KIOCore, built with CMake.
- **Source:** in `linux/dolphin/overlay/`, next to the service menu.
- **Where it's installed:** `kf6/overlayicon/protondrive_overlay.so` under the Qt 6 plugin folder, with JSON metadata
  via `Q_PLUGIN_METADATA`. Dolphin 26.08 loads plugins from `kf6/overlayicon` (checked in its library), and it casts
  `QPluginLoader::instance()` straight to `KOverlayIconPlugin`, so the plugin class itself is the Qt plugin instance (not
  a `KPluginFactory`, which `K_PLUGIN_CLASS_WITH_JSON` would make).

**`getOverlays(url)`** is called on Dolphin's thread for each item. It returns at once, from memory only:

1. Not a local file: no emblem.
2. The drive's root isn't known yet:
   - start one `GET /fm/root`, retried every 5 s while it fails;
   - show no emblem for now.
3. The drive is virtual and `mounted` is false: no emblem. A bare folder under the mount point isn't the drive. Files
   and Nemo get this wrong (#582).
4. The path is outside the sync folder, or is the sync folder itself: no emblem. No symlink resolution, the same rule as
   the daemon's `driveRelPath`.
5. The parent folder's states are cached and fresh: return the child's emblem.
6. Otherwise:
   - start `GET /fm/states?path=<parent>`, with at most one request in flight per folder;
   - remember the item as waiting;
   - return the cached emblem if a stale entry exists, else none.

   When the answer comes, `overlaysChanged(url, emblems)` is emitted for each waiting item.

**Emblems.** The same rule as Files' `emblem_for` (`linux/nautilus/proton_drive_nautilus.py`):

| State | Emblem |
|---|---|
| transfer `conflict` or `error` | `emblem-important` |
| transfer `syncing` | `emblem-synchronizing` |
| availability `pinned` | `emblem-protondrive-pinned` |
| availability `downloaded` | `emblem-protondrive-local` |
| availability `partial` | `emblem-protondrive-partial` |
| availability `online-only` | `emblem-protondrive-cloud` |
| `null`, or anything unknown | none |

The daemon already returns `null` for symlinks (#586). The `emblem-protondrive-*` icons are in hicolor in every install,
including the AppImage's (#554), and Breeze falls back to hicolor.

**Live updates.** One `GET /fm/events` stream, kept open:

- **`changed`:** drop the cached states of each path's parent folder and of every cached folder under a subtree. Then
  fetch again the folders of items Dolphin asked about, and emit `overlaysChanged` for those whose emblem changed.
- **`reset`:** forget everything, including the root, and start over.
- **No line for 75 s** (two missed pings): reconnect.
- **Reconnects** back off 1, 2, 4, 8, 16, 30 s.
- **Without a stream,** a cached folder is fetched again after 10 s.

**The connection:**
- **Where:** the socket path follows the Nemo extension's `control_socket_path`.
- **Trust:** the plugin refuses a socket folder that isn't a directory owned by this user with no group or other
  permission bits (Nemo's check).
- **Protocol:** HTTP/1.1 over `QLocalSocket`, using its signals only (no `waitFor…`).
- **Replies:** the parser handles Content-Length and chunked replies, and replies split across reads.
- **Limits:** a reply size limit, beyond which the reply is dropped.
- **Timeouts:** connect 0.5 s, states and root 2 s.

**Limits:** 256 cached folders, least recently used first out, and 20,000 tracked items. These are the Nemo
extension's constants, copied as they are.

**Logging:** a `protondrive.overlay` logging category. File names only at debug level.

### Packaging

- **Build:**
  - The plugin is built in a pinned `debian:13` container: Qt 6.8, KF6 6.13. Debian 13 is the oldest KF6 platform
    supported. Qt refuses a plugin built against a newer Qt than it runs, so this lets it load wherever KF6 is.
  - It needs glibc 2.33, `GLIBCXX_3.4.29` and Qt 6.8 (measured in #614). Every KF6 distro has that, so the plugin is
    still left out of `package.sh`'s 2.35 check. That check covers the three programs, which stay at 2.35.
- **Where each format puts it:**
  - Staged at `usr/lib/qt6/plugins/kf6/overlayicon/`, Arch's Qt plugin folder, so the Arch package uses the staged tree
    as it is.
  - The `.deb` puts it in `/usr/lib/<multiarch triplet>/qt6/plugins/kf6/overlayicon/` (`x86_64-linux-gnu` on x86_64).
  - The `.rpm` puts it in `/usr/lib64/qt6/plugins/kf6/overlayicon/` (Fedora, openSUSE).
  - Both use per-packager `contents` entries.
  - The packages own none of these folders (#548).
- **No new package dependencies:** only Dolphin loads the plugin, and Dolphin brings Qt and KF6.
- **`install.sh --system`** copies it to the folder `qtpaths6 --query QT_INSTALL_PLUGINS` names, and skips it when
  there's no Qt 6.
- **The release check** installs each package in a container with KF6 KIO (Debian 13 for the `.deb`, Fedora for the
  `.rpm`). There it checks the plugin is in Qt's plugin folder and that `QPluginLoader` loads it with the
  `KOverlayIconPlugin` interface.

### AppImage and `--user`

- **Install:**
  - Copy the plugin to `~/.local/lib/qt6/plugins/kf6/overlayicon/protondrive_overlay.so`.
  - Write `~/.config/plasma-workspace/env/protondrive-qt-plugins.sh`, which adds `~/.local/lib/qt6/plugins` to
    `QT_PLUGIN_PATH` only if it isn't there already. Plasma runs it at login.
- **When the user sees it:** the first time, the user is told that Dolphin's icons appear after logging out and back in.
- **The AppImage follows #554's rules:**
  - recorded in its record file;
  - only its own unchanged copies are taken back;
  - never through symlinks;
  - nothing when a package install already provides the plugin.
- **`install.sh --uninstall`** removes both files.
- **What Plasma 6.4 does with the login script:** `startplasma-wayland.cpp` and `startplasma.cpp`. `runEnvironmentScripts()`
  sources `plasma-workspace/env/*.sh` with `/bin/sh`. Then `syncDBusEnvironment()` sends the whole environment to D-Bus's
  and systemd's launch environment before `startPlasmaSession`. So the script reaches Dolphin, and `environment.d` isn't
  needed. A real Plasma 6 session confirms it after release.

### Tests

- **Unit tests** (QtTest, through `ctest`, headless) cover:
  - the emblem table, from one fixture shared with the Python tests so the two rules can't drift;
  - path rules;
  - reply parsing: split, chunked, too large, malformed;
  - the socket folder trust check.
- **Tests against a fake daemon,** on a `QLocalServer` in a temporary `XDG_RUNTIME_DIR`:
  - `getOverlays` returns at once while the daemon never answers;
  - an answer emits `overlaysChanged`;
  - one request per folder;
  - `changed` and `reset` refresh items;
  - a dropped stream reconnects;
  - no daemon means no emblems and no busy loop;
  - an unmounted virtual drive shows nothing.
- **Real Dolphin:** a script runs Dolphin 26.08 in a container on a virtual screen, with the plugin and a fake daemon
  serving made-up files. It screenshots the window. That one screenshot is the check of how the emblems look.
- **CI:** a new "Dolphin plugin (C++)" job in the pinned `debian:13` container builds with warnings as errors and runs
  the tests. The owner adds it to the required checks.

## Delivery

Three PRs, in order:

1. The plugin and its tests, plus CI (`Refs #593`).
2. Packages: deb, rpm, Arch, tarball `--system`, and the release check (`Refs #593`).
3. The AppImage and `--user` (`Fixes #593`).

Then a new issue for Plasma 5.

## Settled after the builder check (the author's calls)

- **Architecture:** releases are x86_64 only today, and `package.sh` builds for the machine it runs on. So the plugin
  is built for that same architecture, and the `.deb` path uses its multiarch triplet (`x86_64-linux-gnu`, or
  `aarch64-linux-gnu`).
- **How it reaches `package.sh`:** `package.sh` builds it in the pinned `debian:13` container (a new
  `packaging/linux/build-dolphin-plugin.sh`), alongside the existing docker build.
  - `--skip-build` reuses the last build.
  - `--native` builds it on the host when KF6 KIO's headers are there. Otherwise it packages without the plugin and
    warns, since `--native` is for local testing only.
  - The release check fails if a package has no plugin.
- **The real-Dolphin screenshot:**
  - It's a script run by hand, like `scripts/readme-screenshots.sh`, in an `ubuntu:26.10` container (Dolphin 26.08).
  - It doesn't gate merges or releases.
  - Debian 13's Dolphin 24.12 uses the same `kf6/overlayicon` folder. The release check's `QPluginLoader` test covers
    loading.
- **"A package already provides it"** (AppImage and `--user`) means the plugin file exists in one of the three package
  paths: Debian multiarch, `/usr/lib64` or `/usr/lib`. In that case nothing is copied and no login script is written.
- **`QT_PLUGIN_PATH`:** the login script appends `~/.local/lib/qt6/plugins` after any value already set, and never
  replaces it.
- **The login script** is one shared file, `linux/dolphin/protondrive-qt-plugins.sh`, staged in every format. Its first
  line is a marker (`# X-Kosidhar-ProtonDrive=true`) that `--uninstall` checks, so a user's own file of that name stays.
- **The log-out notice:**
  - `install.sh --user` prints it.
  - The AppImage sends one desktop notification, when it first writes the login script.
- **Versions:** the plugin always ships with the daemon it talks to, in every install. It ignores fields it doesn't
  know, and an unknown state shows no emblem.
- **The shared emblem fixture** lives at `linux/emblem-rules.json`.

## Left to the builder

- The plugin's class layout and the CMake details, including whether Extra CMake Modules is needed.
- The reply size limit. It must fit the largest folder listing the daemon sends.
- The order of overlays, if Dolphin's corner placement makes it matter. Checked in the screenshot.
