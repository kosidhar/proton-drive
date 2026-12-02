# X-Kosidhar-ProtonDrive=true
# Proton Drive (#593): lets Dolphin load its status icons plugin from ~/.local/lib/qt6/plugins.
# Plasma runs this at login (~/.config/plasma-workspace/env), with /bin/sh.
case ":${QT_PLUGIN_PATH-}:" in
  *":$HOME/.local/lib/qt6/plugins:"*) ;;
  *)
    QT_PLUGIN_PATH="${QT_PLUGIN_PATH:+$QT_PLUGIN_PATH:}$HOME/.local/lib/qt6/plugins"
    export QT_PLUGIN_PATH
    ;;
esac
