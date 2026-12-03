# About & help card Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** An "About & help" card at the end of Settings with the app's, daemon's and drive helper's versions (and a
mismatch warning), Open logs folder, Copy diagnostics, Report a problem, and the unofficial notice; the sidebar's
version links to it (#96).

**Architecture:** The helper learns `--version`. The daemon asks the helper it found once, at start, and reports
`version`, `helperVersion` and `logDir` in `/api/status`. The app reads them (all optional, for older daemons); a new
`native-gui/src/about.rs` holds the pure functions (warning, diagnostics text, install kind, OS name) and the card.

**Tech Stack:** Rust (native-vfs, native-gui/egui), Bun/TypeScript (daemon).

**Spec:** `docs/superpowers/specs/2026-12-02-about-help-design.md`. Issue #96. Branch `feat/96-about-help`.

## Global Constraints

- Diagnostics never hold the account email, a file or folder name, the sync folder's path or the session file's path;
  the home folder shows as `~`. The last error only when "Include the last error (it may name a file or folder)" is
  ticked: off by default, not saved.
- Exact copy: card title `About & help`; buttons `Open logs folder`, `Copy diagnostics`, `Report a problem`; notice
  `Not made by or affiliated with Proton AG. Proton Drive is a trademark of Proton AG.`; `MIT License` links
  `https://github.com/kosidhar/proton-drive-linux/blob/main/LICENSE`; Report a problem opens
  `https://github.com/kosidhar/proton-drive-linux/issues/new`; source link reuses `UNOFFICIAL_SOURCE_LINK`/`_URL`.
- `appVersion` in `/api/status` stays the Proton API identity; never change `external-drive-ubuntu_sync@0.1.0-alpha`.
- Everything the app opens goes through `home::open_externally`/`open_in_browser` (tests see `LAUNCHED`).
- Checks before push: every check in CLAUDE.md (bun test, tsc, cargo test + clippy in native-vfs and native-gui).
- CHANGELOG line under Unreleased › Added. No AI attribution in commits or the PR.

## Review Focus

1. Daemon offline (`daemon_online == false`): no version warning; the card still renders.
2. A ticked last error holding `/home/<user>/ProtonDrive/...`: shown with `~`, never the raw home path.
3. An older daemon (no `version`, no `logDir`): warning "older than 0.1.5", Open logs folder disabled, nothing panics.
4. A helper that hangs on `--version`: the daemon gives `null` within its 2 s timeout and still starts.
5. A narrow window (Settings at its minimum width): the card's lines wrap, nothing spills past the card.

---

### Task 1: `protondrive-vfs --version`

**Files:** Modify `native-vfs/src/main.rs` (`main`, before `parse_args`). Test: create `native-vfs/tests/version.rs`.

**Interfaces:** Produces the output line `protondrive-vfs <CARGO_PKG_VERSION>` on stdout, exit 0, when the only argument
is `--version`. Task 2 parses it.

- [ ] **Step 1: Failing test** `version_prints_the_version_and_exits_0`: run `env!("CARGO_BIN_EXE_protondrive-vfs")`
  with `--version`; assert success and stdout `== format!("protondrive-vfs {}\n", env!("CARGO_PKG_VERSION"))`.
- [ ] **Step 2:** `cd native-vfs && cargo test --test version`. Expected: FAIL (exit 2, "unknown argument").
- [ ] **Step 3:** In `main`, when `std::env::args_os().skip(1)` is exactly `["--version"]`, print the line and return.
- [ ] **Step 4:** `cargo test --test version` PASS; `cargo clippy --all-targets` no warnings.
- [ ] **Step 5:** Commit `feat(vfs): protondrive-vfs --version` (`Refs #96`).

### Task 2: The daemon reports its version, the helper's and the log folder

**Files:** Create `src/daemon/versionInfo.ts`. Modify `src/daemon/daemonServer.ts` (status response, near
`appVersion`), `scripts/demo-daemon.ts` (`demoStatus`). Test: create `tests/versionInfo.test.ts`.

**Interfaces:**
- Consumes: Task 1's output line.
- Produces: `helperVersion(helperPath: string | null, run?: (path: string) => string | null): string | null` and
  `runHelperVersion(path: string, timeoutMs = 2000): string | null` (spawnSync `[path, '--version']`, stdout on exit 0,
  else null). Status JSON gains `version: string` (`APP_PACKAGE_VERSION`), `helperVersion: string | null`,
  `logDir: string` (`runtime.config.logDir`). Task 3 reads them.

- [ ] **Step 1: Failing tests** in `tests/versionInfo.test.ts`:
  - `helperVersion(null)` → `null`;
  - `run` returning `'protondrive-vfs 0.1.5\n'` → `'0.1.5'`; returning `null` → `null`; returning
    `'usage: protondrive-vfs --mountpoint …'` → `null`;
  - `runHelperVersion` on temp `#!/bin/sh` scripts: one printing `protondrive-vfs 9.9.9` → that line; one exiting 2 →
    `null`; one sleeping 5 s with `timeoutMs` 300 → `null` in under 2 s;
  - `demoStatus()` has `version`, `helperVersion` and `logDir` strings, with `version === helperVersion`.
- [ ] **Step 2:** `bun test tests/versionInfo.test.ts`. Expected: FAIL (module not found).
- [ ] **Step 3:** Implement `versionInfo.ts` (parse `/^protondrive-vfs (\S+)$/m`). In `daemonServer.ts`, compute
  `const helperVer = helperVersion(helperPath)` once after `findHelper()` (line ~122) and add `version`,
  `helperVersion`, `logDir` to the status object. Add the three to `demoStatus` (demo `logDir` under example paths
  the demo already uses; no real path).
- [ ] **Step 4:** `bun test tests/versionInfo.test.ts tests/demoDaemon.test.ts` PASS; `bunx tsc --noEmit` clean.
- [ ] **Step 5:** Commit `feat(daemon): report the daemon's and the helper's versions and the log folder` (`Refs #96`).

### Task 3: The app's version warning and diagnostics text

**Files:** Create `native-gui/src/about.rs` (declare `mod about;` in `main.rs`). Modify `Status` in `main.rs` (~line
396): add `#[serde(default)] version: Option<String>`, `helper_version: Option<String>`, `log_dir: Option<String>`.
Tests in `about.rs`'s `#[cfg(test)] mod tests`.

**Interfaces:** Produces, all `pub(crate)`:
- `fn version_warning(app: &str, daemon: Option<&str>, helper: Option<&str>) -> Option<String>`: daemon `None` →
  "The background service is older than 0.1.5 but the app is {app}. …"; daemon or helper `Some(v) != app` → "The
  {background service|drive helper} is {v} but the app is {app}. …"; each ends "Quit Proton Drive from the tray and
  open it again. If that doesn't help, two installs may be mixed, such as an AppImage and a package."; helper `None` →
  no warning for the helper.
- `fn os_name(os_release: &str) -> Option<String>` (`PRETTY_NAME`, quotes removed).
- `fn install_kind(appimage: Option<&str>, exe: &Path, home: &Path) -> &'static str`: `"AppImage"` when `appimage` is
  set; `"package"` under `/usr/` or `/opt/`; `"user install"` under `home`; else `"other"`.
- `struct Diagnostics { app, daemon: Option<String>, helper: Option<String>, os: Option<String>, desktop: Option<String>,
  install: &'static str, layout: Option<String>, mounted: Option<bool>, state: String, files: u64, folders: u64,
  last_sync_at: Option<i64>, logged_in: bool, session_storage: Option<String>, last_error: Option<String> }` and
  `fn diagnostics_text(d: &Diagnostics, home: &str, include_error: bool) -> String`: one `key: value` line each, in
  the spec's order, `unknown` for `None`, last sync as UTC `YYYY-MM-DD HH:MM`, the error line only when
  `include_error` and the error is `Some`, with every `home` prefix replaced by `~`.
- `fn diagnostics(app: &ProtonDriveNativeApp) -> Diagnostics` (fills it from `status`, `/etc/os-release`,
  `XDG_CURRENT_DESKTOP`, `APPIMAGE`, `current_exe`).

- [ ] **Step 1: Failing tests:** matching versions → `None`; daemon `0.1.3` → mentions `0.1.3` and `0.1.4`; daemon
  `None` → mentions `older than 0.1.5`; helper `None` → `None`; `os_name("PRETTY_NAME=\"Ubuntu 26.04 LTS\"\n")` →
  `Ubuntu 26.04 LTS`; `install_kind` four cases; `diagnostics_text` with `session_storage` `file`, an error
  `"Can't upload /home/u/ProtonDrive/secret.pdf"`, home `/home/u`: without the tick holds no `secret`, no `/home/u`,
  no `ProtonDrive`; with it holds `~/ProtonDrive/secret.pdf` and no `/home/u`; it never holds an `@`.
- [ ] **Step 2:** `cd native-gui && cargo test about::` FAIL (unresolved items).
- [ ] **Step 3:** Implement. `Diagnostics` has no email field by construction.
- [ ] **Step 4:** `cargo test about::` PASS; clippy clean.
- [ ] **Step 5:** Commit `feat(gui): version warning and diagnostics text for About & help` (`Refs #96`).

### Task 4: The card, and the sidebar's version as its link

**Files:** `native-gui/src/about.rs` (`impl ProtonDriveNativeApp { pub(crate) fn render_about_card(&mut self, ui) }`),
`main.rs` (`render_settings_tab`: last, after `render_sync_settings_card`, with `ui.add_space(14.0)` before; app
fields `include_last_error: bool`, `scroll_to_about: bool`, `diagnostics_copied_at: Option<Instant>`), `chrome.rs:191`
(the version label becomes a `Link`-styled click: `open_tab(NavTab::Settings)`, `scroll_to_about = true`).
`CHANGELOG.md` (Unreleased › Added). Tests: harness tests in `main.rs`.

**Interfaces:** Consumes Task 3's functions and `Status` fields.

- [ ] **Step 1: Failing harness tests** (`Harness::settings(...)`, scroll down as the Settings tests do):
  - `the_about_card_shows_the_versions_and_no_warning_when_they_match`: status version and helper = app version →
    `About & help` and the app version painted, no `older than` / `but the app is` text;
  - `the_about_card_warns_when_the_daemon_is_another_version` (`0.1.3`) and when it sends none; none while
    `daemon_online` is false;
  - `open_logs_folder_opens_the_daemons_log_folder` (`LAUNCHED` gets `log_dir`); disabled (nothing launched) when
    `log_dir` is `None`;
  - `report_a_problem_opens_the_issue_page`; `the_license_link_opens_the_license`;
  - `copy_diagnostics_copies_the_text_without_the_error_until_ticked`: a `CopyText` command whose text has
    `app: <version>`, and no error line; after ticking the box, the next copy has it;
  - `clicking_the_sidebar_version_opens_settings_at_the_about_card`: from Home, click the version text → tab is
    Settings and `About & help` is within the window;
  - `the_about_card_fits_a_narrow_window`: at the window's minimum size, the notice's and warning's text rects end
    inside the window.
- [ ] **Step 2:** `cargo test about_card sidebar_version copy_diagnostics open_logs report_a_problem license_link`
  FAIL.
- [ ] **Step 3:** Implement with `card_heading(ui, "About & help", None, None)` and the existing row/link styles;
  versions as `Version  {app}` when all match, else `App … · Background service … · Drive helper …` plus the warning
  in the warning colour; "Copied" for 2 s after a copy; `ui.scroll_to_rect(card_rect, Some(Align::TOP))` once when
  `scroll_to_about`, then clear it. CHANGELOG: "Settings has an **About & help** card: the app's, background
  service's and drive helper's versions (with a warning when they differ), **Open logs folder**, **Copy
  diagnostics** (no file names or email; the last error only if you tick it) and **Report a problem**. Clicking the
  version in the sidebar opens it (#96)."
- [ ] **Step 4:** All CLAUDE.md checks pass (`bun test tests`, `bunx tsc --noEmit`, `cargo test` + `cargo clippy
  --all-targets` in native-vfs and native-gui, the two python tests).
- [ ] **Step 5:** Commit `feat(gui): About & help card in Settings` with `Fixes #96`.
