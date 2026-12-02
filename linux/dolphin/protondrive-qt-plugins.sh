# X-Kosidhar-ProtonDrive=true
# Proton Drive (#593): lets Dolphin load its status icons plugin from ~/.local/lib/qt6/plugins.
# Plasma runs this at login (~/.config/plasma-workspace/env), with /bin/sh.
# A package's plugin wins: when one is installed, the folder is left off, so a leftover copy can't shadow it.
# PROTONDRIVE_HOST_ROOT is a test hook, as in AppRun and install.sh.
for _pd_qt in "${PROTONDRIVE_HOST_ROOT-}"/usr/lib/*-linux-gnu/qt6/plugins "${PROTONDRIVE_HOST_ROOT-}"/usr/lib64/qt6/plugins "${PROTONDRIVE_HOST_ROOT-}"/usr/lib/qt6/plugins ""; do
  [ -n "$_pd_qt" ] && [ -e "$_pd_qt/kf6/overlayicon/protondrive_overlay.so" ] && break
done
if [ -z "$_pd_qt" ]; then
  case ":${QT_PLUGIN_PATH-}:" in
    *":$HOME/.local/lib/qt6/plugins:"*) ;;
    *)
      QT_PLUGIN_PATH="${QT_PLUGIN_PATH:+$QT_PLUGIN_PATH:}$HOME/.local/lib/qt6/plugins"
      export QT_PLUGIN_PATH
      ;;
  esac
fi
unset _pd_qt
