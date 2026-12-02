#!/usr/bin/env python3
"""Check that Dolphin's overlay-icon plugin is where Qt looks for it, and that Qt can load it (#593).

Dolphin finds KOverlayIconPlugin plugins in the `kf6/overlayicon` folder of each of Qt's library paths: the folders in
QT_PLUGIN_PATH first, then Qt's own plugin folder. This asks Qt for that list (QCoreApplication.libraryPaths()), takes
the first folder that holds protondrive_overlay.so, and loads it from there the way Dolphin does.

Prints one line and exits:
  plugin-ok: <path>      exit 0: the file is there, loads, and is a KOverlayIconPlugin
  plugin-bad: <reason>   exit 1

Needs PyQt6 and KIOCore (the library that holds KOverlayIconPlugin), so run it in a container that has them.

With QT_MAJOR=5 in its environment it checks the Plasma 5 build instead (#617), the way Plasma 5's Dolphin finds it:
with PyQt5, in `kf5/overlayicon`. That needs PyQt5 and KF5's KIOWidgets, where KF5 keeps KOverlayIconPlugin.
"""
import os
import sys

if os.environ.get("QT_MAJOR") == "5":
    from PyQt5.QtCore import QCoreApplication, QPluginLoader

    KF = "kf5"
else:
    from PyQt6.QtCore import QCoreApplication, QPluginLoader

    KF = "kf6"


def main() -> int:
    app = QCoreApplication(sys.argv)  # noqa: F841 (Qt wants one before it loads plugins)
    folders = QCoreApplication.libraryPaths()
    candidates = [os.path.join(f, KF, "overlayicon", "protondrive_overlay.so") for f in folders]
    path = next((c for c in candidates if os.path.isfile(c)), None)
    if path is None:
        print(f"plugin-bad: not in any of Qt's plugin folders: {', '.join(folders)}")
        return 1
    loader = QPluginLoader(path)
    instance = loader.instance()
    if instance is None:
        print(f"plugin-bad: {loader.errorString()}")
        return 1
    if not instance.inherits("KOverlayIconPlugin"):
        print("plugin-bad: not a KOverlayIconPlugin")
        return 1
    print(f"plugin-ok: {path}")
    return 0


if __name__ == "__main__":
    code = main()
    # Leave without Qt's teardown, which prints warnings about timers after the one line this prints
    sys.stdout.flush()
    os._exit(code)
