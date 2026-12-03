# About & help in the app (#96): design

Approved by the owner on 2026-12-02 ("go ahead"), after the short design in chat.

## Why

Releases are public now, and reports come from users we can't sit next to. Today the app shows only its own version, in
the sidebar's corner; nothing says where the logs are; and a mixed install (an AppImage next to an older package, say)
is invisible until something breaks. The unofficial notice (#421) shows once, on first run, and can't be found again.

## Goals

- An **About & help** card, the last card in Settings. The sidebar's version becomes a link to it.
- **Versions** of the app, the daemon ("background service") and the drive helper, with a warning when the daemon's or
  the helper's differs from the app's: quit from the tray and reopen; if that doesn't help, there may be two installs.
- **Open logs folder** (the daemon's log folder, with the desktop's own handler, as the app opens folders today).
- **Copy diagnostics**: a short text, copied to the clipboard, for a bug report.
- **Report a problem**: opens `https://github.com/kosidhar/proton-drive-linux/issues/new`.
- The notice *Not made by or affiliated with Proton AG. Proton Drive is a trademark of Proton AG.*, the MIT License
  (linking to `LICENSE` on GitHub) and the source link.

## Non-goals and anti-goals

- No update check (#524), no release-key fingerprint (you check it before installing, not after).
- **Anti-goal:** diagnostics that leak. They never hold the account email or a file or folder name, and the home folder
  shows as `~`. The last error (which can name a file or folder) is included only when the user ticks
  "Include the last error (it may name a file or folder)", off by default and not remembered.

## Approach

Only the daemon knows which helper it runs (`findHelper()`), so the daemon reports the versions; the app compares them.
The other way, the app running `protondrive-vfs --version` itself, could ask a different helper than the daemon's.

- **Helper:** `protondrive-vfs --version` prints `protondrive-vfs X.Y.Z` and exits 0.
- **Daemon:** `/api/status` adds `version` (the package version, `APP_PACKAGE_VERSION`), `helperVersion` (from running
  the found helper with `--version` once, cached for the daemon's life; `null` when there's no helper, or it fails or
  is too old to answer) and `logDir` (`config.logDir`). `appVersion` stays the Proton API identity, untouched.
- **App:** `Status` gains `version`, `helper_version`, `log_dir`, all optional (older daemons send none). An older
  daemon without `version` counts as a mismatch ("older than 0.1.5"). A missing helper is "not found", with no warning.

## Diagnostics text

One `key: value` line each: app, daemon and helper versions; OS (`PRETTY_NAME` from `/etc/os-release`); desktop
(`XDG_CURRENT_DESKTOP`); install (AppImage when `$APPIMAGE` is set, else a package under `/usr`, else a user install);
layout (virtual or plain) and whether the drive is mounted; sync state; synced item count; last sync time (UTC);
signed in yes/no; session kept in the keyring or a file (never the file's path). With the box ticked, the last error,
with the home folder as `~`.

## Left to the builder

Layout and spacing in the existing card style (`card_heading`, the Settings rows); how the sidebar link scrolls
Settings to the card; the module split (a new `native-gui/src/about.rs` for the card and the pure diagnostics and
mismatch functions is the expected shape).

## Tests

- Helper: `--version` prints the version and exits 0.
- Daemon: the status has `version`, `helperVersion` and `logDir`; a helper that fails `--version` gives `null`; the
  helper is asked once.
- App: diagnostics hold no email, no sync-folder path, no session file path, and `~` for home; the last error only
  when ticked; the mismatch warning shows for a different or missing daemon version and not when they match; the
  sidebar's version opens Settings at the card; the buttons open the logs folder and the issues page.
