#!/usr/bin/env python3
"""Check that Dolphin's overlay-icon plugin is where Qt looks for it, and that Qt can load it (#593).

Dolphin finds KOverlayIconPlugin plugins in the `kf6/overlayicon` folder of Qt's plugin path. This asks Qt itself where
that path is, then loads protondrive_overlay.so from there the way Dolphin does.

Prints one line and exits:
  plugin-ok: <path>      exit 0: the file is there, loads, and is a KOverlayIconPlugin
  plugin-bad: <reason>   exit 1

Needs PyQt6 and KIOCore (the library that holds KOverlayIconPlugin), so run it in a container that has them.
"""
import os
import sys

from PyQt6.QtCore import QCoreApplication, QLibraryInfo, QPluginLoader


def main() -> int:
    app = QCoreApplication(sys.argv)  # noqa: F841 (Qt wants one before it loads plugins)
    plugins = QLibraryInfo.path(QLibraryInfo.LibraryPath.PluginsPath)
    path = os.path.join(plugins, "kf6", "overlayicon", "protondrive_overlay.so")
    if not os.path.isfile(path):
        print(f"plugin-bad: {path} is missing")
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
