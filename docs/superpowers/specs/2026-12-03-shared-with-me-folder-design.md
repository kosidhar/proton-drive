# Shared with me folder in the drive: design

Issue #629. The owner chose this on 2026-12-03: a read-only **Shared with me** folder in the virtual drive, listed live
from Proton (approach A below). It is the "later step" that the Shared with me page's design
(`2026-11-25-shared-with-me-page-design.md`, #487) left out.

## Why

A user asked to see the files and folders others share with them on their computer (#629). Today the app's Shared with
me page lists them and can accept, decline, leave, open on the web and download one file to Downloads. Nothing shared
appears in `~/ProtonDrive`: the sync and the virtual drive cover My files only.

**Success:** someone shares a folder with the owner, who accepts it on the page. Within a minute,
`~/ProtonDrive/Shared with me/<folder>` is there in Files. They browse it to any depth, and a file they open in an app
downloads and opens, as an online-only file of My files does.

## Goals

- A folder named `Shared with me` at the top of the virtual drive, always there while the drive is mounted, even when
  nothing is shared (my call: it's how people find it; a setting to hide it can come later).
- In it: the items shared with the owner that the page lists (files, folders, Docs, Sheets), by their own names.
  Folders browse to any depth.
- Files are online-only. An app's open downloads the file and serves it. Background readers (thumbnailers, indexers)
  are refused as for My files' online-only files, so browsing downloads nothing.
- Docs and Sheets are the read-only placeholders My files has (#430), opening in the browser.
- Read-only, whatever the owner's access.
- A change made in Proton shows within about a minute. Accept, Decline and Leave on the page show at once.

## Non-goals

- **Editing,** for Editor or Admin access: a later issue, with its own design.
- **Plain-folder mode** (full copies) and **Flatpak** (no virtual drive): nothing changes there.
- **Browsing offline** beyond what this daemon run has listed.
- **Sync status icons** in Files for shared items, and **Free up space** on them.
- **Invitations** (accepted on the page), **bookmarks** and **Photos shared with me** (the page says where they are).
- **A Show in Files button** on the page's rows: a follow-up issue.

## Anti-goals: a failure even if it works

- **Anything shared reaching My files:** a byte or a name in the backing store, the sync's index or its records would
  be uploaded into the owner's own drive.
- **Any change to a sharer's files** from this computer.
- **A lost share looking like a delete:** a share the owner leaves, or the sharer revokes, removes nothing in My files
  and nothing the sync tracks.
- **Files frozen** for long by a slow listing from Proton.
- **Email addresses** in folder names or the logs.

## Constraints

- CLAUDE.md's data-safety rules. Nothing here may touch the sync engine's index, records, queue or backing store: the
  routing happens before them.
- The drive routes stay on the user-only control socket. The logs go through the redacting logger, as the page's do.
- A download keeps `LOCAL_RESERVE_BYTES` free, as a hydrate does.

## Approaches

- **A. Live listings (chosen).** The daemon asks Proton for a shared folder's children when the drive lists it, and
  keeps each answer in memory for 60 s. No change to the sync engine. A folder takes a moment to open the first time;
  nothing shows offline; changes show within a minute.
- **B. Indexed.** The daemon walks every share into its database and follows each sharer's change events. Instant and
  offline browsing, but it changes the sync engine and is several times the work. It can replace A later if A feels
  slow.
- **C. A second mount** (`~/Proton Drive Shared`). No name clash with My files, but a second helper and mount, and
  harder to find. Dropped.

## Design

### Names

- The top folder is `Shared with me`. If My files has a top-level item of that name, the real item keeps it, as a real
  item keeps its name against a placeholder, and the shared folder becomes `Shared with me (1)`, then `(2)`, and so on
  (my call).
- Inside it, two items with the same name get ` (1)`, ` (2)` before the extension, as Downloads names do
  (`downloadNames`). The order is share date, then uid, so names stay put while the set doesn't change.
- Left out:
  - names that fail the checks My files' names pass (`remoteNameProblem`, #536);
  - items that can't be decrypted.
- The top folder lists exactly the page's items, those inherited from a shared folder above (`canLeave` false)
  included. An item shared on its own that is also inside a shared folder shows in both places, as on the page and the
  web (my call).
- The daemon picks the name. It knows My files' top level, online-only items included, so a My files item named
  `Shared with me` keeps its name whether or not it is downloaded.

### Listing: daemon

- `/vfs/children` for a path inside the shared folder goes to a new daemon service. Every other path goes to
  `engine.vfsChildren` as now. The listing of the top (`''`) gains the shared folder's entry, marked `shared: true`.
  The helper takes the subtree under the top entry so marked as the shared folder (my call). With the daemon down, or
  signed out, there is no such entry, so the folder isn't there, as online-only items aren't.
- The engine's index, records, queue and backing store are untouched. Its one change: on `SharedWithMeUpdated`
  (`syncEngine.ts`, where it now only reconciles), it also tells the service (my call).
- The service:
  - finds a path's folder by walking names from the top item, with the full SDK instance the sync uses
    (`loadSharedWithMe`, then `iterateFolderChildren`; the CLI's `protondrive ls /shared-with-me/…` already walks
    shared folders this way, `src/sdk/paths.ts`);
  - keeps each folder's listing in memory for 60 s, keyed by node uid;
  - lists one folder once at a time, so concurrent asks share one fetch;
  - on a failed fetch, answers with the last good listing from this run, else the error. The helper shows the folder
    empty, as it does when the daemon is down.
- Each entry has:
  - the item's kind;
  - its size and time (from the active revision, which the listing's nodes carry: no fetch per file);
  - `local` when the cache holds its current revision;
  - placeholder bytes for Docs and Sheets, made as My files' are.
- Accept, Decline and Leave on the page, and Proton's `SharedWithMeUpdated` event, drop the top listing and send the
  helper a `Changed` event for the shared folder, so Files updates at once.

### Listing: helper

- Paths inside the shared folder wait up to 20 s for a listing, not 3 s (my call), because the first fetch is live.
  The helper's 1 s listing cache and the kernel's 1 s cache stay as they are: the daemon answers repeats from memory.

### Opening a file

- `/vfs/hydrate` for a shared path downloads into a cache folder of its own,
  `~/.local/share/proton-drive-ubuntu/shared-cache/`. That folder is never inside the backing store or the sync
  folder.
- Cache files are named by node uid and revision uid, never by item name. A download goes to a temp file there, then
  is renamed into place.
- For a shared path, `/vfs/hydrate` answers `{ ok: true, path }`: the cached file's path (my call: one route, a
  richer answer). The helper:
  - opens that file read-only and keeps the descriptor as a new kind of open handle, which reads and releases like a
    backing file's but is never under the backing store;
  - refuses a path outside the cache folder, which it is given as a new `--shared-cache <dir>` argument (my call:
    defence in depth). An older daemon sends no path; the helper then fails the open with `EIO`. The two ship
    together, so that happens only in a mixed install.
- The checks an open of My files gets apply too: the helper refuses background readers before it asks, and the daemon
  refuses an app in Settings' blocked apps (`blockedApps`, as `engine.hydrate` does).
- A newer revision means a new download at the next open; the old file goes.
- The cache is emptied at sign-out. A file not opened for 30 days goes, checked at daemon start and daily (my call).
- Removing a cache file that an app still has open is fine. The helper holds its descriptor, so the app reads on to
  the end, and the space returns when it closes.

### Read-only

- Everything in the shared folder, the folder itself included, is read-only:
  - its mode bits say so (folders `r-x`, files `r--`);
  - creating, writing, opening for writing, truncating, renaming in, out or within it, deleting, trashing, changing
    attributes, and linking all fail with `EROFS`.
- The daemon's rename, delete and truncate routes refuse shared paths too.

### Docs

- The user guide's "They don't appear in the drive yet" becomes a short paragraph on the folder.
- A changelog line goes under Unreleased.
- Follow-up issues for editing, Show in Files, and status icons.

## Left to the builder

- Module and route names.
- The cache's file layout beyond uid and revision.
- How the shared folder's entry joins the top listing.
- The test split between `bun test` and `cargo test`. Each anti-goal gets a test, including one that a download leaves
  nothing in the backing store.
