//! Settings' About & help card (#96): the app's, the daemon's and the drive helper's versions, with a warning when
//! they differ; the logs folder; diagnostics to copy into a bug report; and the notice that this isn't Proton's app.

use std::path::Path;

use crate::ProtonDriveNativeApp;

const RESTART_HINT: &str =
    "Quit Proton Drive from the tray and open it again. If that doesn't help, two installs may be mixed, such as an AppImage and a package.";

/// What the card says when the daemon or the helper isn't the app's version. A daemon that sends no version is older
/// than the card (0.1.5); a helper that gave none (not found, or too old to say) isn't warned about.
pub(crate) fn version_warning(app: &str, daemon: Option<&str>, helper: Option<&str>) -> Option<String> {
    let mut lines = Vec::new();
    match daemon {
        None => lines.push(format!("The background service is older than 0.1.5 but the app is {app}.")),
        Some(daemon) if daemon != app => lines.push(format!("The background service is {daemon} but the app is {app}.")),
        Some(_) => {}
    }
    if let Some(helper) = helper.filter(|helper| *helper != app) {
        lines.push(format!("The drive helper is {helper} but the app is {app}."));
    }
    (!lines.is_empty()).then(|| format!("{} {RESTART_HINT}", lines.join(" ")))
}

/// The system's name, from /etc/os-release's PRETTY_NAME
pub(crate) fn os_name(os_release: &str) -> Option<String> {
    os_release
        .lines()
        .find_map(|line| line.strip_prefix("PRETTY_NAME="))
        .map(|value| value.trim().trim_matches('"').to_string())
        .filter(|name| !name.is_empty())
}

/// How the app was installed, told by where it runs from, without saying the path
pub(crate) fn install_kind(appimage: Option<&str>, exe: &Path, home: &Path) -> &'static str {
    if appimage.is_some_and(|path| !path.is_empty()) {
        "AppImage"
    } else if exe.starts_with("/usr") || exe.starts_with("/opt") {
        "package"
    } else if exe.starts_with(home) {
        "user install"
    } else {
        "other"
    }
}

/// What Copy diagnostics tells. It has no field for the account's email, a file's name or the session file's path.
pub(crate) struct Diagnostics {
    pub app: String,
    pub daemon: Option<String>,
    pub helper: Option<String>,
    pub os: Option<String>,
    pub desktop: Option<String>,
    pub install: &'static str,
    pub layout: Option<String>,
    pub mounted: Option<bool>,
    pub state: String,
    pub files: u64,
    pub folders: u64,
    pub last_sync_at: Option<i64>,
    pub logged_in: bool,
    pub session_storage: Option<String>,
    pub last_error: Option<String>,
}

/// One `key: value` line each. The last error, which may name a file or folder, only when the user ticked it, and then
/// with the home folder as `~`.
pub(crate) fn diagnostics_text(d: &Diagnostics, home: &str, include_error: bool) -> String {
    let known = |value: &Option<String>| value.clone().unwrap_or_else(|| "unknown".into());
    let yes_no = |value: bool| if value { "yes" } else { "no" };
    let mut lines = vec![
        format!("app: {}", d.app),
        format!("background service: {}", d.daemon.as_deref().unwrap_or("unknown (older than 0.1.5)")),
        format!("drive helper: {}", known(&d.helper)),
        format!("system: {}", known(&d.os)),
        format!("desktop: {}", known(&d.desktop)),
        format!("install: {}", d.install),
        format!("layout: {}", known(&d.layout)),
        format!("drive mounted: {}", d.mounted.map_or("unknown", yes_no)),
        format!("state: {}", d.state),
        format!("synced: {} files, {} folders", d.files, d.folders),
        format!("last sync: {}", d.last_sync_at.map_or_else(|| "never".into(), utc_minute)),
        format!("signed in: {}", yes_no(d.logged_in)),
        format!("session: {}", known(&d.session_storage)),
    ];
    if let Some(error) = d.last_error.as_deref().filter(|_| include_error) {
        // The home folder whole (`/home/u/`, not the start of `/home/user2`)
        let home = home.trim_end_matches('/');
        let error = if home.is_empty() { error.to_string() } else { error.replace(&format!("{home}/"), "~/") };
        lines.push(format!("last error: {error}"));
    }
    lines.join("\n") + "\n"
}

/// Epoch milliseconds as `YYYY-MM-DD HH:MM UTC`
fn utc_minute(ms: i64) -> String {
    let minutes = ms.div_euclid(60_000);
    let (days, minute_of_day) = (minutes.div_euclid(1440), minutes.rem_euclid(1440));
    let (year, month, day) = crate::share::civil_from_days(days);
    format!("{year:04}-{month:02}-{day:02} {:02}:{:02} UTC", minute_of_day / 60, minute_of_day % 60)
}

/// The diagnostics of this app, its daemon and this computer
pub(crate) fn diagnostics(app: &ProtonDriveNativeApp) -> Diagnostics {
    let status = &app.status;
    let home = std::env::var_os("HOME").map(std::path::PathBuf::from).unwrap_or_default();
    let exe = std::env::current_exe().unwrap_or_default();
    Diagnostics {
        app: env!("CARGO_PKG_VERSION").into(),
        daemon: status.version.clone(),
        helper: status.helper_version.clone(),
        os: std::fs::read_to_string("/etc/os-release").ok().as_deref().and_then(os_name),
        desktop: std::env::var("XDG_CURRENT_DESKTOP").ok().filter(|desktop| !desktop.is_empty()),
        install: install_kind(std::env::var("APPIMAGE").ok().as_deref(), &exe, &home),
        layout: status.vfs.as_ref().map(|vfs| vfs.mode.clone()),
        mounted: status.vfs.as_ref().map(|vfs| vfs.mounted),
        state: status.state.clone(),
        files: status.stats.total_files,
        folders: status.stats.total_folders,
        last_sync_at: status.last_sync_at,
        logged_in: status.logged_in,
        session_storage: status.session_storage.clone(),
        last_error: status.last_error.clone(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::Path;

    #[test]
    fn matching_versions_give_no_warning() {
        assert_eq!(version_warning("0.1.5", Some("0.1.5"), Some("0.1.5")), None);
    }

    #[test]
    fn a_daemon_of_another_version_is_named_in_the_warning() {
        let warning = version_warning("0.1.5", Some("0.1.3"), Some("0.1.5")).expect("a warning");
        assert!(warning.contains("background service is 0.1.3") && warning.contains("the app is 0.1.5"), "{warning}");
        assert!(warning.contains("Quit Proton Drive from the tray"), "{warning}");
    }

    #[test]
    fn a_daemon_that_sends_no_version_is_older_than_the_card() {
        let warning = version_warning("0.1.5", None, None).expect("a warning");
        assert!(warning.contains("older than 0.1.5"), "{warning}");
    }

    #[test]
    fn a_helper_of_another_version_is_named_and_a_missing_helper_is_not_warned_about() {
        let warning = version_warning("0.1.5", Some("0.1.5"), Some("0.1.4")).expect("a warning");
        assert!(warning.contains("drive helper is 0.1.4"), "{warning}");
        assert_eq!(version_warning("0.1.5", Some("0.1.5"), None), None);
    }

    #[test]
    fn the_os_is_its_pretty_name() {
        assert_eq!(os_name("NAME=\"Ubuntu\"\nPRETTY_NAME=\"Ubuntu 26.04 LTS\"\nID=ubuntu\n").as_deref(), Some("Ubuntu 26.04 LTS"));
        assert_eq!(os_name("PRETTY_NAME=Fedora\n").as_deref(), Some("Fedora"));
        assert_eq!(os_name("ID=arch\n"), None);
    }

    #[test]
    fn the_install_kind_is_told_by_where_the_app_runs_from() {
        let home = Path::new("/home/u");
        assert_eq!(install_kind(Some("/home/u/Apps/x.AppImage"), Path::new("/tmp/.mount_x/usr/bin/protondrive-gui"), home), "AppImage");
        assert_eq!(install_kind(None, Path::new("/usr/bin/protondrive-gui"), home), "package");
        assert_eq!(install_kind(None, Path::new("/opt/protondrive/protondrive-gui"), home), "package");
        assert_eq!(install_kind(None, Path::new("/home/u/.local/bin/protondrive-gui"), home), "user install");
        assert_eq!(install_kind(None, Path::new("/srv/protondrive-gui"), home), "other");
    }

    fn sample() -> Diagnostics {
        Diagnostics {
            app: "0.1.5".into(),
            daemon: Some("0.1.5".into()),
            helper: None,
            os: Some("Ubuntu 26.04 LTS".into()),
            desktop: Some("ubuntu:GNOME".into()),
            install: "user install",
            layout: Some("virtual".into()),
            mounted: Some(true),
            state: "error".into(),
            files: 1200,
            folders: 80,
            last_sync_at: Some(1_764_633_600_000), // 2025-12-02 00:00 UTC
            logged_in: true,
            session_storage: Some("file".into()),
            last_error: Some("Can't upload /home/u/ProtonDrive/secret.pdf".into()),
        }
    }

    #[test]
    fn diagnostics_leave_out_the_last_error_until_it_is_ticked() {
        let text = diagnostics_text(&sample(), "/home/u", false);
        assert!(text.contains("app: 0.1.5"), "{text}");
        assert!(text.contains("drive helper: unknown"), "{text}");
        assert!(text.contains("last sync: 2025-12-02 00:00 UTC"), "{text}");
        assert!(text.contains("session: file"), "{text}");
        for leak in ["secret", "/home/u", "ProtonDrive", "@"] {
            assert!(!text.contains(leak), "{leak} in {text}");
        }
    }

    #[test]
    fn a_ticked_last_error_shows_home_as_a_tilde() {
        let text = diagnostics_text(&sample(), "/home/u", true);
        assert!(text.contains("last error: Can't upload ~/ProtonDrive/secret.pdf"), "{text}");
        assert!(!text.contains("/home/u") && !text.contains('@'), "{text}");
        let mut other = sample();
        other.last_error = Some("Can't read /home/user2/a".into());
        assert!(diagnostics_text(&other, "/home/u", true).contains("/home/user2/a"), "another home stays whole");
    }
}
