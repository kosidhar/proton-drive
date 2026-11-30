//! The Activity list's rows: what each entry is (by its action, and for entries from before the daemon told them
//! apart, by its details), the filter, and where its item is on this computer, to show it in Files or open it (#94).

use std::path::{Path, PathBuf};

/// What an activity entry is, as the list shows it
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum ActivityKind {
    Uploaded,
    Downloaded,
    FolderCreated,
    /// Free up space: the local copies went, the items are still in Proton Drive and in Files, online-only
    FreedUp,
    /// Hidden from this computer: the local copy went, the item is still in Proton Drive
    Hidden,
    /// A real removal from this computer: deleted here, or following a delete in Proton Drive
    RemovedLocally,
    MovedToCloudTrash,
    /// Shared with a link or with people (#216)
    Shared,
    Conflict,
    Failed,
    Other,
}

/// The kind of an entry. Free up space and Hide were logged as delete-local before the daemon gave them their own
/// actions: those older entries are told apart by what their details begin with.
pub(crate) fn activity_kind(action: &str, details: &str) -> ActivityKind {
    match action {
        "upload" => ActivityKind::Uploaded,
        "download" => ActivityKind::Downloaded,
        "mkdir" => ActivityKind::FolderCreated,
        "free-up" => ActivityKind::FreedUp,
        "hide" => ActivityKind::Hidden,
        "delete-local" if details.starts_with("Freed up space") => ActivityKind::FreedUp,
        "delete-local" if details.starts_with("Hidden from this computer") => ActivityKind::Hidden,
        "delete-local" => ActivityKind::RemovedLocally,
        "delete-remote" | "trash-remote" => ActivityKind::MovedToCloudTrash,
        "share" => ActivityKind::Shared,
        "conflict" => ActivityKind::Conflict,
        "error" => ActivityKind::Failed,
        _ => ActivityKind::Other,
    }
}

/// The label of a kind's pill
pub(crate) fn kind_label(kind: ActivityKind) -> &'static str {
    match kind {
        ActivityKind::Uploaded => "↑ Uploaded",
        ActivityKind::Downloaded => "↓ Downloaded",
        ActivityKind::FolderCreated => "+ Folder created",
        ActivityKind::FreedUp => "Freed up space",
        ActivityKind::Hidden => "Hidden here",
        ActivityKind::RemovedLocally => "− Removed locally",
        ActivityKind::MovedToCloudTrash => "Trash (Cloud)",
        ActivityKind::Shared => "Shared",
        ActivityKind::Conflict => "! Conflict",
        ActivityKind::Failed => "✕ Failed",
        ActivityKind::Other => "• Synced",
    }
}

/// Whether a kind's pill carries a cloud: the item is still in Proton Drive, online-only
pub(crate) fn shows_cloud(kind: ActivityKind) -> bool {
    matches!(kind, ActivityKind::FreedUp | ActivityKind::Hidden)
}

/// Whether an entry is about something shared with the account (#487): its item isn't in the sync folder, so it has no
/// path. Its row reads the structured `item_name` (falling back to details for legacy rows, #493), and offers no Show
/// in Files (which would show the sync folder) or Open (a name is no path: it could open a file of My files that only
/// has the same name).
pub(crate) fn is_shared_with_me(action: &str, rel_path: &str) -> bool {
    action == "share" && rel_path.is_empty()
}

/// The icon shown beside an Activity entry's name: from the daemon's structured `itemKind` when present (#493),
/// else the legacy heuristic (`mkdir` or taken-away path without a dot).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub(crate) enum EntryIcon {
    Folder,
    File,
    Doc,
    Sheet,
}

pub(crate) fn entry_icon(action: &str, rel_path: &str, item_kind: Option<&str>, taken_away: bool) -> EntryIcon {
    match item_kind {
        Some("folder") => EntryIcon::Folder,
        Some("doc") => EntryIcon::Doc,
        Some("sheet") => EntryIcon::Sheet,
        Some(_) => EntryIcon::File,
        None if action == "mkdir" || (taken_away && !rel_path.contains('.')) => EntryIcon::Folder,
        None => EntryIcon::File,
    }
}

/// What the File column says of an entry: its path; for one about something shared with the account, its structured
/// `item_name` when the daemon gave one (#493), else the item's name parsed from legacy details, or the details whole.
pub(crate) fn file_column<'a>(
    action: &str,
    rel_path: &'a str,
    item_name: Option<&'a str>,
    details: &'a str,
) -> &'a str {
    if !is_shared_with_me(action, rel_path) {
        return rel_path;
    }
    if let Some(name) = item_name.filter(|n| !n.is_empty()) {
        return name;
    }
    // Legacy rows written before #493 had no itemName column: fall back to the daemon's sentence
    let name = details
        .strip_prefix("Accepted an invitation to ")
        .or_else(|| details.strip_prefix("Declined an invitation to "))
        .or_else(|| details.strip_prefix("Downloaded ").and_then(|rest| rest.strip_suffix(" to Downloads")))
        .or_else(|| details.strip_prefix("Left "));
    name.filter(|n| !n.is_empty()).unwrap_or(details)
}

/// The Activity filter
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub(crate) enum ActivityFilter {
    #[default]
    All,
    Uploads,
    Downloads,
    /// Conflicts and failures
    Problems,
}

pub(crate) const FILTERS: [(ActivityFilter, &str); 4] = [
    (ActivityFilter::All, "All"),
    (ActivityFilter::Uploads, "Uploads"),
    (ActivityFilter::Downloads, "Downloads"),
    (ActivityFilter::Problems, "Problems"),
];

pub(crate) fn in_filter(kind: ActivityKind, filter: ActivityFilter) -> bool {
    match filter {
        ActivityFilter::All => true,
        ActivityFilter::Uploads => kind == ActivityKind::Uploaded,
        ActivityFilter::Downloads => kind == ActivityKind::Downloaded,
        ActivityFilter::Problems => matches!(kind, ActivityKind::Conflict | ActivityKind::Failed),
    }
}

/// Where an entry's item is in the sync folder: "/" or "" is the folder itself. None without a sync folder, or for a
/// path that would leave it.
pub(crate) fn local_path(sync_dir: &str, rel_path: &str) -> Option<PathBuf> {
    if sync_dir.trim().is_empty() || sync_dir.contains('\0') || rel_path.contains('\0') {
        return None;
    }
    let rel = rel_path.trim_matches('/');
    if rel.split('/').any(|part| part == ".." || part == ".") {
        return None;
    }
    let root = Path::new(sync_dir);
    Some(if rel.is_empty() { root.to_path_buf() } else { root.join(rel) })
}

/// What Show in Files shows for an item: the item itself while it is there, else the nearest folder above it that is
/// (an item since deleted or moved is shown quietly by where it was), never above the sync folder. Refuses any path
/// that traverses a symlink escaping the sync folder, or a broken/looping symlink (#556). None when not even the sync
/// folder is there.
pub(crate) fn show_target(sync_dir: &str, rel_path: &str) -> Option<PathBuf> {
    let target = local_path(sync_dir, rel_path)?;
    let root = PathBuf::from(sync_dir);
    let real_root = root.canonicalize().ok()?;
    let rel = target.strip_prefix(&root).ok()?;
    let mut cur = root.clone();
    let mut last_existing = root;
    for comp in rel.components() {
        cur.push(comp);
        let Ok(meta) = cur.symlink_metadata() else {
            break;
        };
        if meta.file_type().is_symlink() {
            let real = cur.canonicalize().ok()?;
            if !real.starts_with(&real_root) {
                return None;
            }
        }
        last_existing = cur.clone();
        if !meta.file_type().is_dir() && !meta.file_type().is_symlink() {
            break;
        }
    }
    Some(last_existing)
}

/// What Open opens: the item, when it is a file there now (opening an online-only one in the virtual drive downloads
/// it, as opening it in Files does). None otherwise, so a path that is gone offers no Open; and none for a link, or a
/// path through a linked folder, that leads out of the sync folder: Open never launches anything from elsewhere.
pub(crate) fn open_target(sync_dir: &str, rel_path: &str) -> Option<PathBuf> {
    let path = local_path(sync_dir, rel_path)?;
    if !path.symlink_metadata().ok()?.file_type().is_file() {
        return None;
    }
    let root = Path::new(sync_dir).canonicalize().ok()?;
    path.canonicalize().ok().filter(|real| real.starts_with(&root)).map(|_| path)
}

/// A file:// URI for a path, as the file manager's ShowItems takes it
pub(crate) fn file_uri(path: &Path) -> String {
    use std::os::unix::ffi::OsStrExt;
    let mut uri = String::from("file://");
    for &byte in path.as_os_str().as_bytes() {
        if byte.is_ascii_alphanumeric() || b"/-._~".contains(&byte) {
            uri.push(byte as char);
        } else {
            uri.push_str(&format!("%{byte:02X}"));
        }
    }
    uri
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn free_up_and_hide_never_read_as_a_delete_old_entries_included() {
        assert_eq!(activity_kind("free-up", "Freed up space (removed the local copies; kept in Proton Drive)"), ActivityKind::FreedUp);
        assert_eq!(activity_kind("hide", "Hidden from this computer (removed the local copy; kept in Proton Drive)"), ActivityKind::Hidden);
        // As the daemon logged them before
        assert_eq!(activity_kind("delete-local", "Freed up space (removed the local copies; kept in Proton Drive)"), ActivityKind::FreedUp);
        assert_eq!(activity_kind("delete-local", "Hidden from this computer (removed the local copy; kept in Proton Drive)"), ActivityKind::Hidden);
        // Real removals keep their label
        for details in ["Deleted on this computer", "Removed local item after it was deleted on Proton Drive"] {
            assert_eq!(activity_kind("delete-local", details), ActivityKind::RemovedLocally);
        }
        assert_eq!(kind_label(ActivityKind::FreedUp), "Freed up space");
        assert_eq!(kind_label(ActivityKind::RemovedLocally), "− Removed locally");
        assert_eq!(kind_label(ActivityKind::Shared), "Shared");
        assert!(shows_cloud(ActivityKind::FreedUp) && shows_cloud(ActivityKind::Hidden));
        assert!(!shows_cloud(ActivityKind::RemovedLocally));
        for (action, kind) in [
            ("upload", ActivityKind::Uploaded),
            ("download", ActivityKind::Downloaded),
            ("mkdir", ActivityKind::FolderCreated),
            ("trash-remote", ActivityKind::MovedToCloudTrash),
            ("share", ActivityKind::Shared),
            ("conflict", ActivityKind::Conflict),
            ("error", ActivityKind::Failed),
            ("sync", ActivityKind::Other),
            ("auth", ActivityKind::Other),
        ] {
            assert_eq!(activity_kind(action, ""), kind, "{action}");
        }
    }

    #[test]
    fn the_filter_keeps_uploads_downloads_or_conflicts_and_failures() {
        use ActivityKind::*;
        let kinds = [Uploaded, Downloaded, FolderCreated, FreedUp, Hidden, RemovedLocally, MovedToCloudTrash, Shared, Conflict, Failed, Other];
        let kept = |f| kinds.iter().copied().filter(|k| in_filter(*k, f)).collect::<Vec<_>>();
        assert_eq!(kept(ActivityFilter::All), kinds.to_vec());
        assert_eq!(kept(ActivityFilter::Uploads), vec![Uploaded]);
        assert_eq!(kept(ActivityFilter::Downloads), vec![Downloaded]);
        assert_eq!(kept(ActivityFilter::Problems), vec![Conflict, Failed]);
    }

    #[test]
    fn show_and_open_find_the_item_or_quietly_where_it_was() {
        let dir = std::env::temp_dir().join(format!("pd-activity-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(dir.join("Docs")).unwrap();
        std::fs::write(dir.join("Docs/a.txt"), "a").unwrap();
        let root = dir.to_str().unwrap();

        assert_eq!(show_target(root, "Docs/a.txt"), Some(dir.join("Docs/a.txt")));
        assert_eq!(open_target(root, "Docs/a.txt"), Some(dir.join("Docs/a.txt")));
        // Gone: shown by the folder it was in, and no Open
        assert_eq!(show_target(root, "Docs/Gone/b.txt"), Some(dir.join("Docs")));
        assert_eq!(open_target(root, "Docs/Gone/b.txt"), None);
        // A folder is shown, not opened as a file; the whole drive is the folder itself
        assert_eq!(open_target(root, "Docs"), None);
        assert_eq!(show_target(root, "/"), Some(dir.clone()));
        // No Open for a link, nor for a file reached through a linked folder that leads out of the sync folder
        let outside = std::env::temp_dir().join(format!("pd-activity-outside-{}", std::process::id()));
        std::fs::create_dir_all(&outside).unwrap();
        std::fs::write(outside.join("secret.sh"), "x").unwrap();
        std::os::unix::fs::symlink(outside.join("secret.sh"), dir.join("Docs/link.sh")).unwrap();
        std::os::unix::fs::symlink(&outside, dir.join("Elsewhere")).unwrap();
        assert_eq!(open_target(root, "Docs/link.sh"), None);
        assert_eq!(open_target(root, "Elsewhere/secret.sh"), None);
        std::fs::remove_dir_all(&outside).unwrap();
        // Never outside the sync folder, and nothing without one
        assert_eq!(show_target(root, "../etc/passwd"), None);
        assert_eq!(show_target("", "Docs/a.txt"), None);
        std::fs::remove_dir_all(&dir).unwrap();
        assert_eq!(show_target(root, "Docs/a.txt"), None, "not even the sync folder is there");
    }

    // #556: Activity's Show in Files must refuse paths that traverse a symlink escaping sync_dir (including broken/looping symlinks)
    #[test]
    fn show_target_refuses_symlinks_escaping_sync_dir_and_broken_or_looping_links() {
        let base = std::env::temp_dir().join(format!("pd-activity-symlink-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&base);
        let real_sync = base.join("ProtonDrive");
        let sibling_sync = base.join("ProtonDrive2");
        let link_sync = base.join("LinkDrive");
        let outside = base.join("outside");
        std::fs::create_dir_all(real_sync.join("Docs")).unwrap();
        std::fs::create_dir_all(&sibling_sync).unwrap();
        std::fs::create_dir_all(&outside).unwrap();
        std::fs::write(real_sync.join("Docs/ok.txt"), "ok").unwrap();
        std::fs::write(sibling_sync.join("sibling.txt"), "s").unwrap();
        std::fs::write(outside.join("secret.sh"), "x").unwrap();

        std::os::unix::fs::symlink(&real_sync, &link_sync).unwrap();
        std::os::unix::fs::symlink(&outside, real_sync.join("Elsewhere")).unwrap();
        std::os::unix::fs::symlink(&sibling_sync, real_sync.join("Sibling")).unwrap();
        std::os::unix::fs::symlink(outside.join("secret.sh"), real_sync.join("Docs/link.sh")).unwrap();
        std::os::unix::fs::symlink(base.join("missing-target"), real_sync.join("Broken")).unwrap();
        std::os::unix::fs::symlink(real_sync.join("LoopA"), real_sync.join("LoopB")).unwrap();
        std::os::unix::fs::symlink(real_sync.join("LoopB"), real_sync.join("LoopA")).unwrap();
        std::os::unix::fs::symlink(real_sync.join("Docs/ok.txt"), real_sync.join("Docs/internal-link.txt")).unwrap();
        std::os::unix::fs::symlink(real_sync.join("Docs"), real_sync.join("DocsLink")).unwrap();

        let root = real_sync.to_str().unwrap();
        let link_root = link_sync.to_str().unwrap();
        // Escaping directory symlink (itself, existing child, nonexistent child, sibling prefix, and via symlinked root)
        assert_eq!(show_target(root, "Elsewhere"), None);
        assert_eq!(show_target(root, "Elsewhere/secret.sh"), None);
        assert_eq!(show_target(root, "Elsewhere/missing/file.txt"), None);
        assert_eq!(show_target(root, "Sibling/sibling.txt"), None);
        assert_eq!(show_target(link_root, "Elsewhere/secret.sh"), None);
        // Escaping file symlink (direct and through an in-root directory symlink)
        assert_eq!(show_target(root, "Docs/link.sh"), None);
        assert_eq!(show_target(root, "DocsLink/link.sh"), None);
        // Broken and looping symlinks
        assert_eq!(show_target(root, "Broken"), None);
        assert_eq!(show_target(root, "Broken/child.txt"), None);
        assert_eq!(show_target(root, "LoopA"), None);
        assert_eq!(show_target(root, "LoopA/child.txt"), None);
        // NUL or `.` segments refused
        assert_eq!(show_target(root, "Docs/bad\0name"), None);
        assert_eq!(show_target("/tmp/\0pd", "Docs/ok.txt"), None);
        assert_eq!(show_target(root, "."), None);
        assert_eq!(show_target(root, "Docs/./ok.txt"), None);
        assert_eq!(show_target(root, "Docs/."), None);
        // Symlinked sync root, in-root symlinks, non-dir intermediate file, and trailing slashes remain allowed
        assert_eq!(show_target(link_root, "Docs/ok.txt"), Some(link_sync.join("Docs/ok.txt")));
        assert_eq!(show_target(root, "Docs/internal-link.txt"), Some(real_sync.join("Docs/internal-link.txt")));
        assert_eq!(show_target(root, "DocsLink/ok.txt"), Some(real_sync.join("DocsLink/ok.txt")));
        assert_eq!(show_target(root, "Docs/ok.txt/child"), Some(real_sync.join("Docs/ok.txt")));
        assert_eq!(show_target(&format!("{root}/"), "Docs/"), Some(real_sync.join("Docs")));

        std::fs::remove_dir_all(&base).unwrap();
    }

    #[test]
    fn a_shared_with_me_entry_reads_structured_name_and_kind_and_falls_back_for_legacy_rows() {
        // Structured item_name wins regardless of details wording (#493)
        for (item_name, item_kind, details, expected_icon) in [
            ("Trip photos", "folder", "Accepted an invitation to Trip photos", EntryIcon::Folder),
            ("Budget.xlsx", "sheet", "Declined an invitation to Budget.xlsx", EntryIcon::Sheet),
            ("Design review", "folder", "Custom future sentence", EntryIcon::Folder),
            ("Roadmap", "doc", "Accepted an invitation to Roadmap", EntryIcon::Doc),
            ("report.pdf", "file", "Downloaded report.pdf to Downloads", EntryIcon::File),
        ] {
            assert_eq!(file_column("share", "", Some(item_name), details), item_name, "{details}");
            assert_eq!(entry_icon("share", "", Some(item_kind), false), expected_icon, "{item_kind}");
        }
        // Legacy rows without item_name still fall back to sentence parsing
        for (details, name) in [
            ("Accepted an invitation to Trip photos", "Trip photos"),
            ("Declined an invitation to Budget.xlsx", "Budget.xlsx"),
            ("Left Design review", "Design review"),
            ("Downloaded report.pdf to Downloads", "report.pdf"),
            ("Downloaded Copied to Downloads to Downloads", "Copied to Downloads"),
            // Worded otherwise: the details, whole
            ("Something else happened", "Something else happened"),
            ("Left ", "Left "),
        ] {
            assert_eq!(file_column("share", "", None, details), name, "{details}");
        }
        // An item shared from My files keeps its path; other entries keep legacy icon heuristics
        assert_eq!(file_column("share", "Docs/a.txt", Some("Ignored"), "Shared with a link"), "Docs/a.txt");
        assert_eq!(file_column("upload", "", Some("Ignored"), "Uploaded"), "");
        assert_eq!(entry_icon("mkdir", "Docs", None, false), EntryIcon::Folder);
        assert_eq!(entry_icon("upload", "Docs/a.txt", None, false), EntryIcon::File);
        assert_eq!(entry_icon("free-up", "Photos", None, true), EntryIcon::Folder);
        assert!(is_shared_with_me("share", ""));
        assert!(!is_shared_with_me("share", "Docs/a.txt") && !is_shared_with_me("upload", ""));
    }

    #[test]
    fn file_uris_escape_what_a_uri_cannot_hold() {
        assert_eq!(file_uri(Path::new("/home/u/ProtonDrive/My file #1.txt")), "file:///home/u/ProtonDrive/My%20file%20%231.txt");
        assert_eq!(file_uri(Path::new("/home/u/é")), "file:///home/u/%C3%A9");
    }
}
