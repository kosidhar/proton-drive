# Dolphin overlay plugin (PR 1 of #593) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A KF6 `KOverlayIconPlugin` that shows Proton Drive's sync emblems in Dolphin, with tests and a CI check. Not
packaged yet: PR 2 ships it.

**Architecture:** All logic lives in a Qt-only static library (`protondrive_overlay_core`):
- the emblem rule;
- paths and socket trust;
- an HTTP reply parser;
- an async daemon client over `QLocalSocket`;
- an `OverlayModel` with the folder cache.

A thin `MODULE` target wraps it as the `KOverlayIconPlugin` Dolphin loads. Everything builds and runs in a pinned
`debian:13` container through one script, used locally and in CI.

**Tech Stack:** C++17, Qt 6.8 (Core, Network, Test), KF6 6.13 (KIOCore, CoreAddons), CMake, QtTest/ctest, docker.

**Spec:** `docs/superpowers/specs/2026-12-01-dolphin-overlay-icons-design.md`

## Global Constraints

- **Repo rules:** `CLAUDE.md`.
  - No AI attribution anywhere: commits, PR text.
  - Conventional commits with `Refs #593`. PR 1 never says `Fixes #593`.
  - Test first: watch each new test fail before writing the code.
- **Build environment:**
  - Base image: `debian:13@sha256:3cda3ca472ce45507a5109c6a3907093e24d9ae67d55954c9a07a45665dafba2`.
  - Use only APIs present in Qt 6.8 and KF6 6.13. The container enforces this.
  - Warnings are errors (`-Wall -Wextra -Wpedantic`, `CMAKE_COMPILE_WARNING_AS_ERROR=ON`).
- **What runs where:**
  - Nothing in the plugin blocks. No `waitFor…` calls, no `sleep`, no `exec()` loops; only `QLocalSocket` signals and
    `QTimer`.
  - Tests run headless (`QTEST_GUILESS_MAIN`), inside the container, against fake daemons in temporary folders.
  - Tests never touch the host's `$XDG_RUNTIME_DIR/protondrive`, `~/.local`, `~/.config`, port 49152 or a real daemon.
- **Values from the spec, verbatim:**

  | Value | Setting |
  |---|---|
  | Connect timeout | 0.5 s |
  | States and root read timeout | 2 s |
  | Events read timeout | 75 s |
  | Events backoff | 1, 2, 4, 8, 16, 30 s |
  | Root retry | 5 s |
  | Stale without events | 10 s |
  | Cache | 256 folders, LRU |
  | Tracked items | 20,000 |

- **Emblem names:**
  - `emblem-important` for conflict or error;
  - `emblem-synchronizing` for syncing;
  - `emblem-protondrive-pinned`, `emblem-protondrive-local`, `emblem-protondrive-partial` and
    `emblem-protondrive-cloud` for pinned, downloaded, partial and online-only.
- **The daemon API is as `src/daemon/fileManagerRoutes.ts` documents it:** `GET /fm/root`, `GET /fm/states?path=`,
  `GET /fm/events`. The Nemo extension (`linux/nemo/proton_drive_nemo.py`) is the reference client: socket path rule,
  folder trust check, HTTP framing, event handling.
- **Logging:** a `protondrive.overlay` logging category, with file names only at debug level.

## Review Focus

1. **A daemon that accepts and never answers.** `getOverlays` must still return at once (under 50 ms in the test), and
   the request gives up after 2 s. Owned by Task 5 (the plugin-level test).
2. **The daemon restarts:** the socket goes away and comes back mid-stream. The stream reconnects with backoff, then
   the cache resets and tracked items refresh. Owned by Task 4 and Task 5.
3. **A `changed` event arrives while that folder's states request is in flight.** The in-flight answer must not be
   cached as fresh: a new fetch follows (the bug #580 found in Files and Nemo). Owned by Task 5.
4. **File names with spaces, `%`, `#`, `?`, `&`, `+` and non-ASCII characters.** The `/fm/states` query is
   percent-encoded with `/` kept, and the child name looked up in the JSON is the plain file name. Owned by Task 2 and
   Task 5.
5. **A folder of 5,000 items** asked about all at once: one states request, not 5,000. Owned by Task 5.

---

### Task 1: Build environment, skeleton plugin, CI check

**Files:**
- Create: `packaging/linux/build-env/dolphin-plugin.Dockerfile`, `linux/dolphin/overlay/check.sh`,
  `linux/dolphin/overlay/CMakeLists.txt`, `linux/dolphin/overlay/protondrive_overlay.json`,
  `linux/dolphin/overlay/src/plugin.h`, `linux/dolphin/overlay/src/plugin.cpp`,
  `linux/dolphin/overlay/tests/test_plugin_loads.cpp`
- Modify: `.github/workflows/ci.yml`, `tests/ci.test.ts`, `CLAUDE.md` ("Checks")

**Interfaces:**
- **Produces:**
  - `linux/dolphin/overlay/check.sh` builds the image, then configures, builds and runs `ctest --output-on-failure` in
    a container. The repo is mounted read-only, the build folder lives inside the container, and it runs as the
    calling uid:gid. It exits non-zero on any failure.
  - The CMake target `protondrive_overlay_core` (STATIC, Qt only, no KIO), which later tasks add sources to.
  - The `MODULE` target `protondrive_overlay` (output name `protondrive_overlay`), linking the core plus `KF6::KIOCore`
    and `KF6::CoreAddons`.
  - A CMake helper `add_overlay_test(name source)`. It links core, `Qt6::Test` and `Qt6::Network`, and passes the
    compile definition `FIXTURES_DIR="<repo>/linux"`.

- [ ] **Step 1: Write the Dockerfile and `check.sh`**
  - Dockerfile `FROM debian:13@sha256:3cda…` (the full digest above), installing with `--no-install-recommends`:
    `cmake`, `make`, `g++`, `extra-cmake-modules`, `qt6-base-dev`, `libkf6kio-dev`, `libkf6coreaddons-dev`.
  - `check.sh`: `set -euo pipefail`, locate the repo root from the script's own location, then
    `docker build -t protondrive-dolphin-plugin -f … packaging/linux/build-env`. Then run the container with
    `--rm --user "$(id -u):$(id -g)" -v "$ROOT:/src:ro" -e HOME=/tmp`, which does:
    ```
    cmake -S /src/linux/dolphin/overlay -B /tmp/build -DCMAKE_COMPILE_WARNING_AS_ERROR=ON
    cmake --build /tmp/build -j
    ctest --test-dir /tmp/build --output-on-failure
    ```
- [ ] **Step 2: Write the failing test `test_plugin_loads.cpp`**
  - Load the built module by its path (a compile definition `PLUGIN_PATH` set from `$<TARGET_FILE:protondrive_overlay>`).
  - Assert `KPluginMetaData(PLUGIN_PATH).isValid()`.
  - Assert `qobject_cast<KOverlayIconPlugin *>(QPluginLoader(PLUGIN_PATH).instance())` isn't null. This is how
    Dolphin loads overlay plugins (amended in Task 5: the original `KPluginFactory::instantiatePlugin` check passed for a
    factory that Dolphin would reject).
  - Assert `getOverlays(QUrl("https://example.com/x"))` is empty.
- [ ] **Step 3: Run `linux/dolphin/overlay/check.sh`.** Expected: it fails, because the plugin target doesn't exist
  yet.
- [ ] **Step 4: Write the CMakeLists and the plugin**
  - CMakeLists: `cmake_minimum_required(3.25)`, C++17, `-Wall -Wextra -Wpedantic`, `enable_testing()`.
  - Find packages: `Qt6 6.8 Core Network Test`, `KF6KIO 6.13`, `KF6CoreAddons 6.13`. Use ECM only if KF6's config
    files demand it.
  - Plugin: `ProtonDriveOverlayPlugin : KOverlayIconPlugin`, registered with
    `Q_PLUGIN_METADATA(IID "…" FILE "protondrive_overlay.json")` (amended in Task 5: not `K_PLUGIN_CLASS_WITH_JSON`). For now `getOverlays` returns
    `{}`.
  - JSON: `{"KPlugin": {"Id": "protondrive_overlay", "Name": "Proton Drive", "Description": "Sync status icons for Proton Drive files"}}`.
- [ ] **Step 5: Run `check.sh`.** Expected: PASS.
- [ ] **Step 6: Wire CI**
  - Add a job `dolphin-plugin`, named `Dolphin plugin (C++)`: `ubuntu-24.04`, `timeout-minutes: 20`, the checkout step
    copied from the python job (the same pinned SHA), then `run: linux/dolphin/overlay/check.sh`.
  - Add `linux/dolphin/overlay/check.sh` to the list in `tests/ci.test.ts` "runs every check that CLAUDE.md lists".
  - Add a line under `CLAUDE.md` "Checks": "In `linux/dolphin/overlay/` (when touched): `linux/dolphin/overlay/check.sh`
    (needs docker)."
  - Run `bun test tests/ci.test.ts`. Expected: PASS.
- [ ] **Step 7: Commit:** `feat(dolphin): a KF6 overlay plugin skeleton that Dolphin can load, built and tested in a container`

### Task 2: The emblem rule, paths, and socket trust (pure functions)

**Files:**
- Create: `linux/emblem-rules.json`, `linux/dolphin/overlay/src/emblems.{h,cpp}`,
  `linux/dolphin/overlay/src/paths.{h,cpp}`, `linux/dolphin/overlay/tests/test_emblems.cpp`,
  `linux/dolphin/overlay/tests/test_paths.cpp`
- Modify: `linux/nautilus/test_proton_drive_nautilus.py`, `linux/nemo/test_proton_drive_nemo.py`, `CMakeLists.txt`
  (add sources and tests)

**Interfaces:**
- **Produces:**
  - `QString emblemFor(const QJsonValue &state)`: an empty QString means no emblem.
  - `QString controlSocketPath(const QProcessEnvironment &env, uint uid)`.
  - `QString socketFolderProblem(const QString &folder, uint uid)`: empty means trusted.
  - `std::optional<ParentAndName> splitInDrive(const QString &syncDir, const QString &path)`, where
    `struct ParentAndName { QString parent; QString name; }`.
  - `QByteArray statesQuery(const QString &folder)`, which returns the `/fm/states?path=…` request target.

- [ ] **Step 1: Write `linux/emblem-rules.json`**
  - Format: an array of `{"state": <ItemState JSON or null>, "emblem": <string or null>}`.
  - Cover every row of the spec's emblem table.
  - Also cover: `conflict` over `pinned`; `error` over `online-only`; `syncing` over `downloaded`; an unknown
    availability with no transfer (null); an unknown transfer with a known availability (the availability's emblem);
    `null`; a non-object (`"x"`, which gives null).
- [ ] **Step 2: Write the failing tests**
  - **Python:** add a test to each Python suite that loads the fixture and asserts its module's `emblem_for(state)`
    equals `emblem` for every case. Run both files; they should pass, since the rule exists in Python. If one fails,
    the fixture is wrong: fix the fixture, not the Python.
  - **`test_emblems.cpp`:** the same cases through `emblemFor`.
  - **`test_paths.cpp`, `controlSocketPath`:** port every case of the Nemo suite's `control_socket_path` tests, in
    particular `XDG_RUNTIME_DIR` set, `TMPDIR`, `TMP` or `TEMP` fallback order, trailing slash stripped, and `/`
    alone kept.
  - **`test_paths.cpp`, `socketFolderProblem`:** a 0700 folder passes. A 0750 or 0705 folder, a symlink to a 0700
    folder, a regular file and a missing path each give a non-empty problem. Use `lstat`, not `stat`.
  - **`test_paths.cpp`, `splitInDrive`:**
    - root `/home/u/ProtonDrive` and `/home/u/ProtonDrive/a/b.txt` gives `{"/home/u/ProtonDrive/a", "b.txt"}`;
    - the root itself, `/home/u/ProtonDrive2/x`, `/home/u` and a relative path give `nullopt`;
    - a trailing slash on the root is handled;
    - `..` segments are normalised lexically (`QDir::cleanPath`), so `/home/u/ProtonDrive/../x` gives `nullopt`.
  - **`test_paths.cpp`, `statesQuery`:** `"/home/u/P/a b%#?&+é"` encodes everything but `/` and unreserved
    characters, and decodes back to the same string.
- [ ] **Step 3: Run `check.sh`.** Expected: the C++ tests fail (not defined).
- [ ] **Step 4: Implement the functions.** `socketFolderProblem` uses `lstat` and requires `S_ISDIR`, `st_uid == uid`,
  and `(mode & 077) == 0`.
- [ ] **Step 5: Run `check.sh` and both Python suites.** Expected: PASS.
- [ ] **Step 6: Commit:** `feat(dolphin): the emblem rule shared with Files and Nemo, paths and socket trust`

### Task 3: HTTP reply parsing

**Files:**
- Create: `linux/dolphin/overlay/src/httpreply.{h,cpp}`, `linux/dolphin/overlay/tests/test_httpreply.cpp`

**Interfaces:**
- **Produces, `class HttpReply`** (a whole reply):
  - `explicit HttpReply(qsizetype maxBody)`;
  - `enum class State { Incomplete, Done, Error }`;
  - `State feed(QByteArrayView data)` and `State finish()` (the peer closed);
  - `int status()`, `QByteArray body()`, `QString error()`.
- **Produces, `class HttpLineStream`** (the event stream: a chunked or until-close body split into lines):
  - `explicit HttpLineStream(qsizetype maxLine)`;
  - `State feed(QByteArrayView)` and `int status()`;
  - `QList<QByteArray> takeLines()`;
  - `State` is `Error` when a line exceeds `maxLine` or the framing is malformed.
- **Limits:** `kMaxStatesBody = 64 * 1024 * 1024` and `kMaxEventLine = 8 * 1024 * 1024`, defined in `httpreply.h`.

- [ ] **Step 1: Write the failing tests**
  - **Body framing:**
    - Content-Length;
    - chunked (with chunk extensions, and the trailer ignored);
    - no length with `Connection: close` (done on `finish()`).
    - Each reply is fed one byte at a time and also in one piece, with the same result.
  - **Errors:**
    - a 404 is Done with status 404;
    - a malformed status line is Error;
    - a body over `maxBody` is Error before it's all buffered;
    - a bad chunk size is Error;
    - EOF before the body ends is Error;
    - header names are case-insensitive.
  - **`HttpLineStream`:**
    - lines split across chunks;
    - several lines in one chunk;
    - a `\r\n` line ending is handled;
    - an overlong line is Error.
- [ ] **Step 2: Run `check.sh`.** Expected: FAIL.
- [ ] **Step 3: Implement the two parsers.** Header block limit 64 KiB.
- [ ] **Step 4: Run `check.sh`.** Expected: PASS.
- [ ] **Step 5: Commit:** `feat(dolphin): parse the daemon's HTTP replies and event stream, bounded`

### Task 4: The daemon client

**Files:**
- Create: `linux/dolphin/overlay/src/daemonclient.{h,cpp}`, `linux/dolphin/overlay/tests/fakedaemon.{h,cpp}`,
  `linux/dolphin/overlay/tests/test_daemonclient.cpp`

**Interfaces:**
- **Consumes:** `controlSocketPath`, `socketFolderProblem` (Task 2); `HttpReply`, `HttpLineStream`, the limits (Task 3).
- **Produces, `struct Timings`:**
  - `int connectMs = 500, readMs = 2000, eventsIdleMs = 75000, rootRetryMs = 5000, staleMs = 10000;`
  - `QList<int> backoffMs = {1000, 2000, 4000, 8000, 16000, 30000};`
- **Produces, `class DaemonClient : public QObject`:**
  - `DaemonClient(QString socketPath, uint uid, Timings, QObject *parent)`;
  - `void get(const QByteArray &target, std::function<void(std::optional<QJsonDocument> body, int status)> done)`. The
    callback gets `nullopt` on any failure (untrusted folder, connect timeout, read timeout, parse error, invalid
    JSON), and is called exactly once, later and never synchronously;
  - `void startEvents()`;
  - signals: `void changed(QStringList paths, QStringList subtrees)`, `void reset()`, `void streamUp(bool up)`.
- **Produces, the test fake `FakeDaemon : QObject`:**
  - a `QLocalServer` at `<QTemporaryDir>/protondrive/control.sock`, with that folder at 0700;
  - per-target canned replies, or "never answer";
  - a request log;
  - `pushEvent(QByteArray line)` and `dropStreams()`.

- [ ] **Step 1: Write the failing tests** (Timings shortened to tens of ms)
  - **`get`:**
    - returns a JSON body, and the request bytes are `GET <target> HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n`;
    - no socket gives `nullopt`;
    - a daemon that never answers gives `nullopt` after `readMs`, and `get` itself returns at once (time it);
    - an untrusted folder (0755) gives `nullopt` with no connection made (the server's log is empty);
    - invalid JSON gives `nullopt`.
  - **Events:**
    - a `hello` emits `streamUp(true)` and `reset()`;
    - `changed` emits its paths and subtrees;
    - `ping` emits nothing;
    - `reset` emits `reset()`;
    - junk lines are skipped;
    - no line for `eventsIdleMs` gives `streamUp(false)`, then a reconnect.
  - **Reconnects:**
    - after `dropStreams()`, reconnects follow the backoff sequence (check the delays roughly, by timestamps);
    - the backoff restarts after a `hello`.
- [ ] **Step 2: Run `check.sh`.** Expected: FAIL.
- [ ] **Step 3: Implement**
  - Each `get` makes its own `QLocalSocket`, with a connect timer, a read timer, and `deleteLater` on finish.
  - The event socket is persistent, with an idle timer reset on every line and a backoff timer.
  - Following the Nemo extension: `hello` means everything may have changed, and `reset` means the same.
- [ ] **Step 4: Run `check.sh`.** Expected: PASS, with no test over 5 s.
- [ ] **Step 5: Commit:** `feat(dolphin): talk to the daemon over its control socket without blocking`

### Task 5: The overlay model and the real plugin

**Files:**
- Create: `linux/dolphin/overlay/src/overlaymodel.{h,cpp}`, `linux/dolphin/overlay/tests/test_overlaymodel.cpp`
- Modify: `linux/dolphin/overlay/src/plugin.{h,cpp}`, `linux/dolphin/overlay/tests/test_plugin_loads.cpp`

**Interfaces:**
- **Consumes:** `emblemFor`, `splitInDrive`, `statesQuery` (Task 2); `DaemonClient`, `Timings`, `FakeDaemon`
  (Task 4).
- **Produces, `class OverlayModel : public QObject`:**
  - `OverlayModel(DaemonClient *client, Timings, QObject *parent)`;
  - `QStringList overlaysFor(const QString &localPath)`, which never blocks;
  - signal `void overlaysChanged(const QString &localPath, const QStringList &overlays)`.
- **The plugin:** builds the client from `controlSocketPath(QProcessEnvironment::systemEnvironment(), getuid())`, then
  the model, and calls `startEvents()`. `getOverlays(url)` returns `url.isLocalFile() ? model.overlaysFor(url.toLocalFile()) : {}`.
  The plugin re-emits `overlaysChanged(QUrl::fromLocalFile(path), overlays)`.

- [ ] **Step 1: Write the failing tests** against `FakeDaemon` serving `/fm/root`, `/fm/states` and `/fm/events`
  - **Root:**
    - before the root is known: empty, and exactly one `/fm/root` request;
    - a root failure retries after `rootRetryMs`;
    - `mode: virtual` with `mounted: false` gives empty for every path, with no states request.
  - **Which paths:** outside the drive, or the drive itself: empty, with no states request.
  - **States:**
    - first ask: empty, then one `overlaysChanged(path, {emblem})` after the reply, and the next ask answers from the
      cache;
    - 5,000 paths in one folder asked at once: one states request, and 5,000 emits (Review Focus 5);
    - a child that's `null` or missing gives empty, with no emit if it was already empty.
  - **Live updates:**
    - a `changed` for a path refetches its folder and emits only items whose emblem changed;
    - a `changed` subtree drops every cached folder under it;
    - `reset` (and a reconnect's `hello`) forgets the root and the cache, then refreshes tracked items;
    - a `changed` arriving while the folder's request is in flight means that answer isn't cached as fresh, and a new
      fetch follows (Review Focus 3);
    - without a stream, a cached folder older than `staleMs` is fetched again on the next ask, and the stale emblem is
      returned meanwhile.
  - **Limits:**
    - the cache holds at most 256 folders, least recently used out;
    - tracking stops at 20,000 items, and asks past that still answer from the cache.
  - **Names:** `a b%#?&+é.txt` gets its emblem (Review Focus 4).
  - **In `test_plugin_loads.cpp`:**
    - with `XDG_RUNTIME_DIR` set to a temporary folder whose fake daemon never answers,
      `getOverlays(QUrl::fromLocalFile(<inside the drive>))` returns empty in under 50 ms (Review Focus 1);
    - with a daemon that answers, the plugin's `overlaysChanged` signal carries the emblem and a `file://` URL
      (Review Focus 2 is covered by the reset and reconnect cases above).
- [ ] **Step 2: Run `check.sh`.** Expected: FAIL.
- [ ] **Step 3: Implement**
  - **Folder cache entries:** `{children map, fetchedAt (QElapsedTimer), generation}`.
  - **In-flight requests:** a map of folder to `{generation at request, waiting paths}`.
  - **Tracking:** a capped set of paths per folder.
  - **The `changed` race:** a `changed` bumps the folder's generation, so a reply from an older generation updates the
    waiting items but isn't kept as fresh.
- [ ] **Step 4: Run `check.sh`.** Expected: PASS.
- [ ] **Step 5: Commit:** `feat(dolphin): show each item's sync emblem in Dolphin, kept current by the daemon's events`

### Task 6: Real Dolphin, by hand

**Files:**
- Create: `scripts/dolphin-screenshot.sh`, `scripts/dolphin-fake-daemon.py`

**Interfaces:**
- **Consumes:** the plugin built by `check.sh`'s image (copy the `.so` out through a writable output folder).

- [ ] **Step 1: Write `dolphin-fake-daemon.py`.** It serves made-up states on a Unix socket at
  `$XDG_RUNTIME_DIR/protondrive/control.sock` (folder 0700). The files are made up: `Holiday photos/`, `Taxes 2025.pdf`
  and the like, one per emblem, with no real drive names. It answers `/fm/root` (plain mode), `/fm/states` and a
  `/fm/events` that sends `hello` and then pings.
- [ ] **Step 2: Write `dolphin-screenshot.sh`**
  - Build the plugin with the `check.sh` image into a temporary output folder.
  - Then, in `ubuntu:26.10`, install `dolphin`, `xvfb`, `xauth`, `imagemagick` and `breeze-icon-theme`, plus the
    repo's emblem SVGs into the container's hicolor.
  - Install the `.so` into the container's Qt 6 plugin folder (`qtpaths6 --query QT_INSTALL_PLUGINS`), under
    `kf6/overlayicon/`.
  - Make the made-up files under `/home/u/ProtonDrive`, start the fake daemon, and run Dolphin on that folder in
    icon view under `xvfb-run`.
  - After 5 s, `import -window root` to an output PNG, whose path is given as `$1`.
  - Exit non-zero if Dolphin logs that it couldn't load the plugin.
- [ ] **Step 3: Run it to a scratch path, and look at the PNG.** Expected: each made-up item shows its emblem. Report
  the PNG path in the task report. Don't commit the PNG.
- [ ] **Step 4: Commit:** `test(dolphin): a script that shows the emblems in real Dolphin 26.08 with a fake daemon`
