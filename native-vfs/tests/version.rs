// `protondrive-vfs --version` tells the daemon which helper it runs, for the app's About & help card (#96). No mount.

use std::process::Command;

#[test]
fn version_prints_the_version_and_exits_0() {
    let output = Command::new(env!("CARGO_BIN_EXE_protondrive-vfs")).arg("--version").output().expect("the helper runs");
    assert!(output.status.success(), "exit status {:?}", output.status);
    assert_eq!(String::from_utf8_lossy(&output.stdout), format!("protondrive-vfs {}\n", env!("CARGO_PKG_VERSION")));
}
