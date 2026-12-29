# The desktop starts by itself on the phone's screen (inittab logs "phone" in on tty1). Logins over USB are not affected.
if [ "$(tty)" = /dev/tty1 ] && [ "$(id -u)" != 0 ] && [ -z "$DISPLAY" ]; then
    startx /etc/old-phone/session -- vt1 -nolisten tcp >"$HOME/.desktop.log" 2>&1
    # Only reached when the desktop has ended. The pause keeps a broken desktop from restarting in a fast loop.
    echo "The desktop has ended. Its messages are in $HOME/.desktop.log. It starts again in 10 seconds."
    sleep 10
    exit
fi
