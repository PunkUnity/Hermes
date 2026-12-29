#!/bin/sh

# User Service
mkdir -p ~/.config/systemd/user
cp "/app/share/sunshine/systemd/user/sunshine.service" "$HOME/.config/systemd/user/sunshine.service"
echo "Sunshine User Service has been installed."
echo "Use [systemctl --user enable sunshine] once to autostart Sunshine on login."

# Load uhid (DS5 emulation)
UHID=$(cat /app/share/sunshine/modules-load.d/60-hermes.conf)
echo "Enabling DS5 emulation."
flatpak-spawn --host pkexec sh -c "echo '$UHID' > /etc/modules-load.d/60-hermes.conf"
flatpak-spawn --host pkexec modprobe uhid

# Udev rule
echo "Configuring mouse permission."
# Quoted rules would not survive an echo in sh -c; tee reads them from stdin.
flatpak-spawn --host pkexec tee /etc/udev/rules.d/60-hermes.rules > /dev/null < /app/share/sunshine/udev/rules.d/60-hermes.rules
flatpak-spawn --host pkexec tee /etc/udev/rules.d/74-hermes-session-acl.rules > /dev/null < /app/share/sunshine/udev/rules.d/74-hermes-session-acl.rules
echo "Restart computer for mouse permission to take effect."
