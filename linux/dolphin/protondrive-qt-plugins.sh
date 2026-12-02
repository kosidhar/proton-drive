# X-Kosidhar-ProtonDrive=true
# Proton Drive (#593, #617): lets Dolphin load its status icons plugin from ~/.local/lib/qt6/plugins (Plasma 6) and
# ~/.local/lib/qt5/plugins (Plasma 5). Plasma runs this at login (~/.config/plasma-workspace/env), with /bin/sh.
# A package's plugin wins: when one is installed, that version's folder is left off, so a leftover copy can't shadow it.
# The Plasma 5 folder is added only while the Plasma 5 copy is there, so a Plasma 6 system gets what it always did.
# PROTONDRIVE_HOST_ROOT is a test hook, as in AppRun and install.sh.
for _pd_v in 6 5; do
  for _pd_qt in "${PROTONDRIVE_HOST_ROOT-}"/usr/lib/*-linux-gnu/qt$_pd_v/plugins "${PROTONDRIVE_HOST_ROOT-}"/usr/lib64/qt$_pd_v/plugins "${PROTONDRIVE_HOST_ROOT-}"/usr/lib/qt$_pd_v/plugins ""; do
    [ -n "$_pd_qt" ] && [ -e "$_pd_qt/kf$_pd_v/overlayicon/protondrive_overlay.so" ] && break
  done
  if [ -z "$_pd_qt" ] && { [ "$_pd_v" = 6 ] || [ -e "$HOME/.local/lib/qt5/plugins/kf5/overlayicon/protondrive_overlay.so" ]; }; then
    case ":${QT_PLUGIN_PATH-}:" in
      *":$HOME/.local/lib/qt$_pd_v/plugins:"*) ;;
      *)
        QT_PLUGIN_PATH="${QT_PLUGIN_PATH:+$QT_PLUGIN_PATH:}$HOME/.local/lib/qt$_pd_v/plugins"
        export QT_PLUGIN_PATH
        ;;
    esac
  fi
done
unset _pd_qt _pd_v
