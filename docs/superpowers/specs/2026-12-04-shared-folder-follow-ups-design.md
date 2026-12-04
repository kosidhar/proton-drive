# Shared with me folder follow-ups: design

Issues #638, #636 and #637, follow-ups to the read-only Shared with me folder in the drive (#629, spec
`2026-12-03-shared-with-me-folder-design.md`). The owner approved these short designs on 2026-12-04. One PR each, in
this order: the switch changes how the folder appears, and the other two build on it.

## Why

The folder shipped without three things its users will look for: a way to hide it (#638), a way to get from the app's
Shared with me page to the item in Files (#636), and the status icons My files has (#637).

## Anti-goals (from #629, unchanged)

Nothing shared reaches the backing store, the sync's index or its records. No email addresses in names or logs. File
managers never wait on Proton.

## Approaches

Each has one sensible way, which the owner approved:
- #638: a setting the daemon's routing reads. A helper flag was dropped, because the daemon already decides whether the
  folder is listed.
- #636: the daemon gives each page row its path in the drive. Having the app work out the names was dropped, because it
  would repeat the daemon's numbering of duplicates.
- #637: the daemon answers `/fm/states` for shared folders from its listings in memory. A new route for the extensions
  was dropped, because both extensions already ask `/fm/states`.

## #638: Show Shared with me in the drive

- A setting `sharedInDrive`, true unless turned off, saved and validated like `startAtLogin`.
- When it is off:
  - the top listing has no shared folder;
  - every route treats paths as My files', as when signed out (`sharedRouting` answers null);
  - a My files item named `Shared with me` keeps its name.
- Changing it touches the folder's path (and so the top), so the helper and file managers update at once.
- Turning it off empties the shared cache and listings (`clearCache`), since nothing opens from them any more (my call).
- Settings: a switch **Show Shared with me in the drive**, under the virtual drive switch, shown while the drive is on.
  Its description: *Files and folders others share with you, read-only, in a folder at the top of the drive.*

## #636: Show in Files on the Shared with me page

- The page's listing gains `drivePath` for each item that the folder shows: the item's path relative to the sync folder,
  for example `Shared with me/Report (1).pdf`. The name is the folder's own, numbered the same way.
- `drivePath` is absent while the drive isn't mounted, while the folder is hidden (#638), or for an item the folder
  leaves out (a bad name).
- The row's ⋯ menu gains **Show in Files**, when the row has a `drivePath`. It opens Files with the item selected, as
  Activity's Show in Files does.
- The names come from the folder's top listing in memory, fetched if there is none. A failed fetch leaves `drivePath`
  out; it never fails the page.

## #637: status icons in the folder

- `/fm/states` for the shared folder or a folder in it answers from the shared drive's listings in memory, never
  fetching. A folder not listed yet answers 404, as an unknown folder does now, so the extension shows no emblems.
- A file is `downloaded` when the cache holds its current revision, else `online-only`. The transfer is always null.
- Folders, Docs and Sheets have no emblem (null), and nor does the folder itself.
- At the top, the shared folder has no emblem, as now.
- A download that finishes touches the file's path, so its emblem changes at once. A sweep that removes anything touches
  the whole folder.

## Left to the builder

Names of functions and fields beyond those above, and the split of tests between `bun test` and `cargo test`.
