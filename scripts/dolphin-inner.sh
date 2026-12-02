#!/usr/bin/env bash
# Runs inside the container of dolphin-screenshot.sh, as an ordinary user: the made-up drive, the fake daemon, Dolphin
# on a virtual screen, and the screenshot.
set -uo pipefail
export HOME=/home/u
DRIVE=/home/u/ProtonDrive
mkdir -p "$DRIVE/Holiday photos" "$HOME/.local/share/dolphin/view_properties/global" "$HOME/.config"
for f in "Taxes 2025.pdf" "Meeting notes.txt" "Family video.mp4" "Budget.xlsx" "Recipe draft.txt" "Plain local note.txt"; do
    echo "made-up $f" >"$DRIVE/$f"
done
touch "$DRIVE/Holiday photos/beach.jpg"
printf '[Dolphin]\nVersion=4\nViewMode=0\nIconSize=96\nPreviewsShown=false\n' >"$DRIVE/.directory"
printf '[Dolphin]\nVersion=4\nViewMode=0\nIconSize=96\nPreviewsShown=false\n' >"$HOME/.local/share/dolphin/view_properties/global/.directory"
printf '[General]\nRememberOpenedTabs=false\nGlobalViewProps=true\n\n[MainWindow]\nWidth=1000\nHeight=640\n' >"$HOME/.config/dolphinrc"

python3 /tmp/fake-daemon.py --i-am-in-a-container "$DRIVE" >/tmp/res/fake-daemon.log 2>&1 &
for _ in $(seq 50); do [[ -S "$XDG_RUNTIME_DIR/protondrive/control.sock" ]] && break; sleep 0.1; done

printf '[Icons]\nTheme=breeze\n\n[General]\nColorScheme=BreezeLight\n' >"$HOME/.config/kdeglobals"

export XDG_CURRENT_DESKTOP=KDE
export QT_DEBUG_PLUGINS=1 QT_LOGGING_RULES="protondrive.overlay.debug=true" QT_QPA_PLATFORM=xcb
export XDG_SESSION_TYPE=x11 KDE_FULL_SESSION=true
xvfb-run -a -s "-screen 0 1000x700x24" dbus-run-session -- bash -c '
    dolphin --new-window "'"$DRIVE"'" >/tmp/res/dolphin.log 2>&1 &
    DPID=$!
    sleep 6
    # No window manager here, so the window is sized and zoomed by hand: wider, then Ctrl+plus for a larger icon size
    WIN=$(xdotool search --onlyvisible --class dolphin | head -n1)
    xdotool windowsize "$WIN" 1000 640; xdotool windowfocus "$WIN"; sleep 1
    xdotool mousemove 700 400 click 1; sleep 0.5
    for _ in 1 2 3 4; do xdotool key ctrl+plus; sleep 0.5; done
    sleep 3
    import -window root /tmp/res/dolphin.png
    kill $DPID 2>/dev/null
'
