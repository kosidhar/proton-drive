# Shared with me folder in the drive Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A read-only `Shared with me` folder at the top of the virtual drive, listing what others share with the
owner, live from Proton, with opened files cached outside the backing store.

**Architecture:**
- A new daemon service, `src/daemon/sharedDrive.ts`, lists shared folders live and caches opened files.
- The drive routes in `controlServer.ts` send paths inside the shared folder to it, and everything else to the engine
  as now.
- The helper learns the shared folder from a `shared` mark on listing entries, opens cached files from a path the
  daemon returns, and refuses every change there with `EROFS`.

**Tech Stack:** Bun/TypeScript (`bun test`), Rust/fuser (`cargo test`).

**Spec:** `docs/superpowers/specs/2026-12-03-shared-with-me-folder-design.md` (issue #629)

## Global Constraints

- **Names:**
  - The folder is `Shared with me`. When the top level already has that name, it becomes `Shared with me (1)`, then
    `(2)`, and so on.
  - Items with the same name inside it are named as Downloads names are (`downloadNames` in `sharedWithMe.ts`):
    `name.ext`, `name (1).ext`, … in order of share date, then uid.
  - Names that fail `remoteNameProblem`, and items that can't be decrypted, are left out.
- **Times:**
  - The daemon keeps a listing in memory for 60 s.
  - The helper waits up to 20 s for a shared listing; My files keeps 3 s.
  - A cache file not opened for 30 days is removed, at daemon start and daily.
- **Cache:**
  - It lives at `path.join(config.appDir, 'shared-cache')`, never inside the backing store or the sync folder.
  - Files are named from the node uid and revision uid. Temp files start with `.proton-drive-tmp-`.
  - A download refuses with `ENOSPC` if it would leave less than `LOCAL_RESERVE_BYTES` free.
  - The cache is emptied at sign-out.
- **Read-only:**
  - Every change inside the shared folder, the folder itself included, fails with `EROFS`, in the helper and in the
    daemon's rename, delete and truncate routes.
  - Modes are folders `0o555` and files `0o444`.
- **Opens:**
  - Background readers are refused as now.
  - An app in `blockedApps` gets `EACCES`, as `engine.hydrate` does.
- **Data safety:**
  - Nothing shared reaches the backing store, the remote index, the records or the journal.
  - The engine's only change is a `SharedWithMeUpdated` callback.
- **Logs:** through `redactingLogger`; no emails.

## Review Focus

1. **A downloaded My files folder named `Shared with me`.** The backing copy wins. The helper never treats a backing
   path as shared, and nothing shared is written there. (Task 4's test.)
2. **Proton slow or offline:**
   - a first listing that fails leaves the folder empty, with no hang past 20 s;
   - a later failure serves the last good listing.

   (Task 1's test.)
3. **A cached file changed in Proton.** After the listing refreshes, the next open downloads the new revision and the
   old file goes. (Task 2's test.)
4. **Two opens at once of an uncached file** cause one download. (Task 2's test.)
5. **The shared folder's name changing** (a My files item takes it): routes find the new name, and the old one stops
   being shared. (Task 3's test.)

---

### Task 1: Shared drive service: names and listings

**Files:**
- Create: `src/daemon/sharedDrive.ts`
- Test: `tests/sharedDrive.test.ts`

**Interfaces:**
- Produces:
  - `export const SHARED_ROOT_NAME = 'Shared with me'`.
  - `export function sharedRootName(taken: ReadonlySet<string>): string`.
  - `export interface SharedEntry extends VfsEntry { shared: true }`.
  - `export interface SharedDriveDeps`:
    - `sdk: Pick<ProtonDriveClient, 'iterateSharedWithMeNodeUids' | 'iterateNodes' | 'iterateFolderChildren'>`;
    - `now(): number`;
    - `cacheDir: string`;
    - `fetchFile(node: NodeEntity, toPath: string): Promise<void>`;
    - `freeBytes(dir: string): Promise<number>`;
    - `blockedApps(): string[]`;
    - `logger: Logger`.
  - `export interface SharedDrive`:
    - `children(rel: string): Promise<SharedEntry[]>`. `rel` is relative to the shared folder; `''` is its top.
    - `hydrate(rel: string, opener?: string): Promise<{ path: string }>` (Task 2).
    - `invalidate(): void`.
    - `clearCache(): Promise<void>` (Task 2).
    - `sweep(): Promise<void>` (Task 2).
  - `export function createSharedDrive(deps: SharedDriveDeps): SharedDrive`.

- [ ] **Step 1: Write the failing tests.** They use a fake SDK whose shared-with-me list, folder children and
  failures the test sets.

```ts
test('the folder is named Shared with me, or numbered when the top level has that name', () => {
    expect(sharedRootName(new Set(['Documents']))).toBe('Shared with me');
    expect(sharedRootName(new Set(['Shared with me']))).toBe('Shared with me (1)');
    expect(sharedRootName(new Set(['Shared with me', 'Shared with me (1)']))).toBe('Shared with me (2)');
});
test('the top lists shared items by name, numbering duplicates by share date then uid, leaving out bad names', async () => {
    // fake: 'Report.pdf' shared 2026-01-02 (uid b), 'Report.pdf' 2026-01-01 (uid a), '..' and an undecryptable node
    const names = (await drive.children('')).map((e) => e.name);
    expect(names.sort()).toEqual(['Report (1).pdf', 'Report.pdf']); // a, the older, keeps the plain name
});
test('a folder lists its children, files with size and time, every entry marked shared', async () => {
    const entries = await drive.children('Team/Plans');
    expect(entries).toContainEqual({ name: 'q1.txt', type: 'file', size: 12, mtimeMs: T, shared: true });
    expect(entries.every((e) => e.shared)).toBe(true);
});
test('a Doc is a read-only placeholder, as in My files', async () => {
    const [doc] = await drive.children('Team');
    expect(doc.name).toBe('Notes.protondoc');
    expect(doc.placeholder?.kind).toBe('doc');
});
test('a listing is reused for 60 s, then fetched again', async () => { /* fake call counts: 1 at t, 1 at t+59 s, 2 at t+61 s */ });
test('concurrent listings of one folder share one fetch', async () => { /* Promise.all of two children('Team') → 1 call */ });
test('a failed fetch serves the last good listing, else throws', async () => { /* first ok, expire, fail → same entries; fresh drive, fail → rejects */ });
test('a path that is not there throws ENOENT', async () => {
    await expect(drive.children('Nope')).rejects.toMatchObject({ code: 'ENOENT' });
});
test('invalidate drops every listing', async () => { /* children(''), invalidate(), children('') → 2 fetches */ });
```

- [ ] **Step 2: Run** `bun test tests/sharedDrive.test.ts`. Expected: FAIL, because the module isn't there.

- [ ] **Step 3: Implement** in `src/daemon/sharedDrive.ts`:
  - The top comes from `loadSharedWithMe(sdk)`, which skips nodes it can't load.
  - Each folder's children come from `iterateFolderChildren`.
  - Names come from `syncableName(node)` and are dropped when `remoteNameProblem` objects.
  - The top's duplicates are numbered with `downloadNames`.
  - Placeholders are `docRecordOf` plus `placeholderName` and `placeholderContent`; a real item holding the name wins.
  - Times are `activeRevision.claimedModificationTime ?? modificationTime`. Sizes are
    `activeRevision.claimedSize ?? 0`.
  - Listings are kept in a `Map` keyed by node uid (`'top'` for the top) as `{ at, children }`, next to a `Map` of
    in-flight fetches.
  - Errors are `DriveOpError` (`ENOENT`, and `EISDIR` / `ENOTDIR` where they apply).
  - No `local` mark is sent, unlike the design's listing. Every open asks the daemon, which answers from the cache at
    once when it holds the revision, so nothing in the helper would read the mark.

- [ ] **Step 4: Run** `bun test tests/sharedDrive.test.ts && bunx tsc --noEmit`. Expected: PASS.

- [ ] **Step 5: Commit:** `feat(daemon): list Shared with me for the drive` (Refs #629).

### Task 2: Shared drive service: opening files, the cache

**Files:**
- Modify: `src/daemon/sharedDrive.ts`
- Test: `tests/sharedDrive.test.ts`

**Interfaces:**
- Consumes: Task 1.
- Produces: `hydrate`, `clearCache` and `sweep`, as declared in Task 1. Also
  `export function cacheFileName(nodeUid: string, revisionUid: string): string`: the sha256 hex of the node uid, `-`,
  then the first 16 hex characters of the revision uid's sha256.

- [ ] **Step 1: Write the failing tests.** The fake `fetchFile` writes the bytes and counts calls, and `cacheDir` is a
  temp folder.

```ts
test('an open downloads into the cache once and answers its path; the backing store is never touched', async () => {
    const { path } = await drive.hydrate('Team/Plans/q1.txt');
    expect(path).toBe(join(cacheDir, cacheFileName('uid-q1', 'rev-1')));
    expect(readFileSync(path, 'utf8')).toBe('hello world\n');
    await drive.hydrate('Team/Plans/q1.txt');
    expect(fetches).toBe(1);
    expect(readdirSync(backing)).toEqual([]); // a backing folder the test made, for the anti-goal
});
test('two opens at once download once', async () => { /* Promise.all → fetches 1, same path */ });
test('a new revision downloads again and removes the old file', async () => { /* rev-1, invalidate, fake now rev-2 → new path, old gone */ });
test('a folder, a Doc, or a blocked app is refused', async () => {
    await expect(drive.hydrate('Team')).rejects.toMatchObject({ code: 'EISDIR' });
    await expect(drive.hydrate('Team/Notes.protondoc')).rejects.toMatchObject({ code: 'EPERM' });
    await expect(drive.hydrate('Team/Plans/q1.txt', 'blocked-app')).rejects.toMatchObject({ code: 'EACCES' });
});
test('a download that would leave less than LOCAL_RESERVE_BYTES free is refused', async () => {
    // freeBytes → LOCAL_RESERVE_BYTES + 5, file size 12
    await expect(drive.hydrate('Team/Plans/q1.txt')).rejects.toMatchObject({ code: 'ENOSPC' });
});
test('a failed download leaves no file, temp or cached', async () => { /* fetchFile throws → readdirSync(cacheDir) empty */ });
test('sweep removes files not opened for 30 days and old temps; clearCache removes everything', async () => { /* utimesSync to set ages */ });
```

- [ ] **Step 2: Run** `bun test tests/sharedDrive.test.ts`. Expected: the new tests FAIL.

- [ ] **Step 3: Implement:**
  - Create the cache folder `0o700` on first use.
  - Download to a `.proton-drive-tmp-shared-<uuid>` temp, then rename into place.
  - Remove the node's other files, those with the same sha256 prefix.
  - Touch the time of a cache hit (`utimes`), so the sweep counts from the last open.
  - Keep a `Map` of in-flight downloads by cache file name.
  - Check `blockedApps` first, before any fetch.

- [ ] **Step 4: Run** `bun test tests/sharedDrive.test.ts && bunx tsc --noEmit`. Expected: PASS.

- [ ] **Step 5: Commit:** `feat(daemon): open Shared with me files from a cache of their own` (Refs #629).

### Task 3: Daemon wiring

**Files:**
- Modify:
  - `src/daemon/controlServer.ts` (`ControlServerOptions`, `driveRoute`);
  - `src/sync/driveOps.ts` (`DriveOpErrorCode` gains `'EROFS'`);
  - `src/sync/syncEngine.ts` (the `SharedWithMeUpdated` branch);
  - `src/daemon/daemonServer.ts`;
  - `src/daemon/vfsSupervisor.ts` (the spawn arguments).
- Test: `tests/controlServer.test.ts`, `tests/vfsSupervisor.test.ts`, and the engine's event tests (find them with
  `DriveEventType.` in `tests/`).

**Interfaces:**
- Consumes: Tasks 1 and 2.
- Produces, for the helper:
  - `/vfs/children?path=` at the top gains `{ name: <root>, type: 'folder', size: 0, mtimeMs, shared: true }`;
  - inside the root, the service's entries;
  - `/vfs/hydrate` of a shared path answers `{ ok: true, path }`;
  - rename, delete or truncate touching a shared path answers 400 `{ code: 'EROFS' }`;
  - the helper is spawned with `--shared-cache <appDir>/shared-cache`.
- Produces, on the engine: `onSharedWithMeUpdated: (() => void) | null`, a public field.
- Option: `ControlServerOptions.sharedDrive?: SharedDrive`.

- [ ] **Step 1: Write the failing tests** in `controlServer.test.ts`, with a fake `SharedDrive`:
  - the top listing gains the shared entry while signed in (the existing `shareSignedIn()`), and not when signed out;
  - `Shared with me/Team` goes to the fake with `rel` `'Team'`;
  - a fake engine whose top has `Shared with me` gives the root `Shared with me (1)`, and `Shared with me/x` then goes
    to the engine;
  - hydrate answers the path;
  - rename into, out of and within, delete and truncate of shared paths answer `EROFS`, and the engine is never
    called;
  - without `sharedDrive`, nothing changes.

  In `vfsSupervisor.test.ts`, the spawn arguments include `--shared-cache` with `join(appDir, 'shared-cache')`. In the
  engine's event tests, a `SharedWithMeUpdated` event calls `onSharedWithMeUpdated`.
- [ ] **Step 2: Run** them. Expected: FAIL.
- [ ] **Step 3: Implement.** The route works out the root on each request with
  `sharedRootName(new Set(engine.vfsChildren('').map((e) => e.name)))`. In `daemonServer.ts`:
  - create the service with `cacheDir = path.join(runtime.config.appDir, 'shared-cache')` and the `fetchFile` the
    Shared with me page uses;
  - its `invalidate` also calls `engine.stateEvents.touchSubtree(<root>)`;
  - wrap the page's `accept`, `decline` and `leave` to invalidate after success;
  - set `engine.onSharedWithMeUpdated = () => drive.invalidate()`;
  - `signOut` awaits `drive.clearCache()`;
  - run `sweep()` at start and every 24 h on an unref'd timer.
- [ ] **Step 4: Run** `bun test tests && bunx tsc --noEmit`. Expected: PASS, apart from the known inotify-limit
  flakes, which pass when run on their own.
- [ ] **Step 5: Commit:** `feat(daemon): serve Shared with me in the drive's routes` (Refs #629).

### Task 4: Helper

**Files:**
- Modify:
  - `native-vfs/src/daemon.rs` (`WireEntry.shared`, `Entry.shared`, `hydrate` returning `Option<PathBuf>`, `EROFS`
    in `errno_of_code`, a `children` timeout per call);
  - `native-vfs/src/listing.rs` (`Entry.shared: bool`);
  - `native-vfs/src/main.rs` (optional `--shared-cache <dir>`);
  - `native-vfs/src/fs.rs`.
- Test: unit tests in those files, using `scripted` in `fs.rs` for the daemon.

**Interfaces:**
- Consumes: Task 3's wire format.
- Produces:
  - `pub const SHARED_CHILDREN_TIMEOUT: Duration = Duration::from_secs(20)`;
  - `Args.shared_cache: Option<PathBuf>`;
  - `DriveFs::new` gains it;
  - `Handle::Cached(Arc<File>)`.

- [ ] **Step 1: Write the failing tests:**
  - `parses_the_optional_shared_cache`.
  - `errno_of_code(Some("EROFS")) == libc::EROFS`.
  - `parse_children` reads `shared: true`; an entry without it is `false`.
  - `hydrate` returns the path when the answer has one, else `None`.
  - In `fs.rs` with `scripted`:
    - `the_shared_folder_is_the_top_entry_marked_shared_and_not_a_backing_one`. When the backing store has a folder of
      that name, the merged entry is local, `is_shared_path` is false, and nothing is refused.
    - `every_change_in_the_shared_folder_is_erofs`. Covers create, mkdir, unlink, rmdir, rename in, out and within,
      setattr, and opening for write or truncate, on the root and below; checked through the refusal function each
      handler calls.
    - `shared_entries_are_read_only`: `attr` perm `0o555` for folders and `0o444` for files.
    - `a_shared_open_reads_the_cache_file_the_daemon_names`.
    - `a_path_outside_the_shared_cache_is_refused_eio`, for a hydrate answering `/etc/passwd`, or answering with no
      path, or with the helper started without `--shared-cache`.
    - `a_shared_open_never_writes_the_backing_store`: the backing folder is unchanged after the open.
    - `shared_listings_wait_up_to_20_s`: the timeout chosen for a shared path.
- [ ] **Step 2: Run** `cd native-vfs && cargo test`. Expected: FAIL, the new tests only.
- [ ] **Step 3: Implement:**
  - `State::shared_root()` is the name of the top listing's entry with `shared && !local`.
  - `is_shared_path(rel)` is true when its first component is that root.
  - `resolve` skips the backing lookup for shared paths and answers from the listing.
  - One `fn shared_refusal(&self, rel: &Path) -> Option<Errno>` is called first by every mutating handler (and by
    `open` for write access), on each path it touches.
  - The `App` open branch for a shared file:
    1. hydrate on a worker;
    2. canonicalize the answered path and require it under the canonical `--shared-cache`;
    3. `File::open` it read-only;
    4. return `Handle::Cached`, which reads as `Handle::File` and releases without the writing notices.
- [ ] **Step 4: Run** `cargo test && cargo clippy --all-targets -- -D warnings`. Expected: PASS, no warnings. Then
  run `PROTONDRIVE_VFS_MOUNT_TESTS=1 cargo test --test mount`. Expected: PASS (nothing in the mount tests should
  change).
- [ ] **Step 5: Commit:** `feat(vfs): a read-only Shared with me folder` (Refs #629).

### Task 5: Docs, and checking it in the real app

**Files:** `docs/USER_GUIDE.md`, `CHANGELOG.md`.

- [ ] **Step 1:**
  - In `USER_GUIDE.md`, replace "They don't appear in the drive yet." with a short paragraph: the folder, read-only,
    opening downloads, and where the cache lives.
  - In `CHANGELOG.md`, add under Unreleased › Added: the drive has a read-only **Shared with me** folder, with what
    others share with you, downloaded when you open it (#629).
- [ ] **Step 2:** Run every check in CLAUDE.md. Expected: all green.
- [ ] **Step 3:** File follow-up issues:
  - editing for Editor access;
  - Show in Files on the page;
  - status icons for shared items;
  - a setting to hide the folder.
- [ ] **Step 4: Commit:** `docs: the Shared with me folder` with `Fixes #629`.
