# Shared with me folder follow-ups Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A switch to hide the drive's Shared with me folder (#638), Show in Files on the Shared with me page (#636), and
status icons in the folder (#637).

**Architecture:** All three are decided in the daemon: its routing reads the new setting, the page listing gains each
item's drive path from the shared drive's top listing, and `/fm/states` answers shared folders from the shared drive's
listings in memory. The app gains one switch and one menu entry. The helper and the file manager extensions don't
change.

**Tech Stack:** Bun/TypeScript daemon (`bun test`), Rust/egui app (`cargo test` in `native-gui/`).

**Spec:** `docs/superpowers/specs/2026-12-04-shared-folder-follow-ups-design.md`

## Global Constraints

- One issue, one branch, one PR, in the order #638, #636, #637. Each branch builds on the last, and each last commit says
  `Fixes #N`.
- Nothing shared reaches the backing store, the index or records. File managers never wait on Proton.
- Every check in CLAUDE.md passes before a push. There is a changelog line under Unreleased only if the folder's own line
  doesn't cover it (it does for all three: extend that line instead).

## Review Focus

- Turning the switch off while a shared file is open in an app: the app reads on (the helper holds its descriptor).
  Nothing to build, but no code may break that.
- A My files item named `Shared with me` with the switch off: it keeps its plain name, and no route refuses it.
- The page loading while Proton is slow: `drivePath` must not hold the page past the folder's listing wait.
- `/fm/states` for a shared folder never listed: a 404, never a fetch.
- A cache file deleted under the daemon: its emblem says online-only at the next ask.

---

### Task 1: #638, the switch (branch `feat/638-hide-shared-folder`)

**Files:** `src/sync/syncStateDb.ts`, `src/daemon/settingsValidation.ts`, `src/daemon/settingsRoute.ts`,
`src/daemon/controlServer.ts`, `src/daemon/controlWiring.ts`, `src/daemon/daemonServer.ts`, `native-gui/src/main.rs`,
`docs/USER_GUIDE.md`, `CHANGELOG.md`. Tests: `tests/syncStateDb*.test.ts` or the settings tests,
`tests/controlServer.test.ts`, the settings route tests, and `native-gui` unit tests.

**Interfaces:** Produces `SyncSettings.sharedInDrive: boolean` (default true), the control option
`sharedInDrive?: () => boolean` read by `sharedRouting`, and a settings-route hook `onSharedInDriveChanged?(on)`.

- [ ] Tests first:
  - `sharedInDrive` is true unless stored false, and is validated as a boolean.
  - With `sharedInDrive` false, the top listing has no shared entry, and a rename to `Shared with me/x` reaches the
    engine.
  - Saving a change calls the hook once.
  - The app: `SyncSettings` reads `sharedInDrive` as true when it is missing.
- [ ] Implement:
  - The daemon hook clears the cache when turned off, and touches the root's path either way.
  - The app's switch sits under the virtual drive switch while `vfs.mode == "virtual"`, using the
    `apply_setting`/`setting_note` pattern of `startAtLogin`.
- [ ] Update the user guide's Shared with me paragraph and the changelog line. Commit with `Fixes #638`, push, and open
  the PR.

### Task 2: #636, Show in Files (branch `feat/636-shared-show-in-files`, on Task 1)

**Files:** `src/daemon/sharedDrive.ts` (`topPaths(): Promise<Map<uid, name>>`), `src/daemon/sharedWithMe.ts` or its
route (where the page listing is built), `native-gui/src/shared_with_me_view.rs`. Tests: `tests/sharedDrive.test.ts`,
the page route tests, `native-gui` tests.

- [ ] Tests first:
  - `topPaths` maps each top item's uid to its numbered folder name, and leaves out the bad names.
  - The page listing has `drivePath` only while the drive is mounted and the folder shown.
  - A failed fetch leaves `drivePath` out and the page loads.
  - The app's ⋯ menu offers Show in Files only with a `drivePath`.
- [ ] Implement. Show in Files calls `home::show_in_files(sync_dir/drivePath)`.
- [ ] Commit with `Fixes #636`, push, and open the PR.

### Task 3: #637, status icons (branch `feat/637-shared-status-icons`, on Task 2)

**Files:** `src/daemon/sharedDrive.ts` (`states(rel): FolderStates | null`, from memory only),
`src/daemon/controlWiring.ts` (`/fm/states` asks the shared drive first for a shared path),
`src/daemon/daemonServer.ts` (a touch after a download, and after a sweep that removed anything). Tests:
`tests/sharedDrive.test.ts`, `tests/fileManagerRoutes.test.ts` or the control tests.

- [ ] Tests first:
  - `states` answers `downloaded` or `online-only` for files, null for folders and Docs, null for the folder itself.
  - A folder never listed answers null and fetches nothing.
  - A finished download touches the file's path.
- [ ] Implement, then commit with `Fixes #637`, push, and open the PR.

### Final

One fresh review of the three PRs together, on the most capable model. One fix pass with tests. Merge in order, moving
each PR to `main` before its base branch is deleted. Install on the laptop.
