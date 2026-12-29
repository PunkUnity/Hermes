#!/usr/bin/env bash
# Checks for the container's shell scripts: no container, no compositor. Needs jq, python3 and dbus-send.
set -euo pipefail

repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
container="$repo_dir/packaging/container/rootfs"
workdir="$(mktemp -d -t hermes-container-test.XXXXXX)"
trap 'rm -rf -- "$workdir"' EXIT

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

# Load only the app list clean-up; the rest of the entrypoint starts a session.
# shellcheck source=/dev/null
source <(sed -n '/^sanitize_apps() {$/,/^}$/p' "$container/usr/local/bin/entrypoint.sh")
log() { :; }
warn() { fail "$*"; }

# check APPS EXPECTED: the cleaned app list has to be EXPECTED.
check() {
  APPS_JSON="$workdir/apps.json"
  cp -- "$1" "$APPS_JSON"
  sanitize_apps
  jq -e --argjson expected "$2" '.apps == $expected' "$APPS_JSON" >/dev/null || {
    jq . "$APPS_JSON" >&2
    fail "unexpected app list from $1"
  }
}

# The app list Hermes ships, which volumes from older images still have.
check "$repo_dir/src_assets/linux/assets/apps.json" '[
  {"name": "Desktop", "image-path": "desktop.png", "allow-client-commands": false},
  {"name": "Steam Big Picture", "image-path": "steam-big-picture.png"}
]'

# Commands of the user's own stay, also next to one that has to go. The first
# list is kept, also when another one is cleaned later.
cp -- "$APPS_JSON.before-cleanup" "$workdir/first.json"
cmp -- "$repo_dir/src_assets/linux/assets/apps.json" "$workdir/first.json" || fail "the old app list was not kept"
cat >"$workdir/own.json" <<'EOF'
{"env": {"A": "B"}, "apps": [
  {"name": "Own", "prep-cmd": [
    {"do": "xrandr --auto", "undo": "xrandr --off"},
    {"do": "xrandr --output HDMI-1 --mode 1920x1080", "undo": "xrandr --output HDMI-1 --mode 1920x1200"},
    {"do": "start", "undo": "setsid steam steam://close/bigpicture"},
    {"undo": "stop"}
  ], "detached": ["setsid steam steam://open/bigpicture", "runuser -u steam -- steam steam://rungameid/570"]},
  {"name": "Low Res Desktop", "prep-cmd": [
    {"do": "xrandr --output HDMI-1 --mode 1920x1080", "undo": "xrandr --output HDMI-1 --mode 1920x1200"}
  ], "cmd": "game"},
  {"name": "Low Res Desktop"},
  {"name": "Low Res Desktop", "prep-cmd": [], "detached": [], "scale-factor": 50},
  {"name": "Plain", "cmd": "game"}
]}
EOF
own='[
  {"name": "Own", "prep-cmd": [
    {"do": "xrandr --auto", "undo": "xrandr --off"},
    {"do": "start", "undo": "setsid steam steam://close/bigpicture"},
    {"undo": "stop"}
  ], "detached": ["runuser -u steam -- steam steam://rungameid/570"]},
  {"name": "Low Res Desktop", "cmd": "game"},
  {"name": "Low Res Desktop"},
  {"name": "Low Res Desktop", "prep-cmd": [], "detached": [], "scale-factor": 50},
  {"name": "Plain", "cmd": "game"}
]'
check "$workdir/own.json" "$own"
jq -e '.env == {"A": "B"}' "$APPS_JSON" >/dev/null || fail "the environment of the apps was lost"
cmp -- "$workdir/first.json" "$APPS_JSON.before-cleanup" || fail "the first app list was replaced"

# A list with nothing to remove is not written again.
jq -c . "$APPS_JSON" >"$workdir/clean.json"
check "$workdir/clean.json" "$own"
cmp -- "$workdir/clean.json" "$APPS_JSON" || fail "a clean app list was rewritten"

# A file jq cannot read is left as it is.
printf '{"apps": [xrandr\n' >"$APPS_JSON"
cp -- "$APPS_JSON" "$workdir/broken.json"
warn() { :; }
sanitize_apps 2>/dev/null
cmp -- "$workdir/broken.json" "$APPS_JSON" || fail "a broken app list was changed"

# A setting is added on a line of its own, also when the last line has no break.
# shellcheck source=/dev/null
source <(sed -n -e '/^append_conf_key() {$/,/^}$/p' -e '/^ensure_conf_key() {$/,/^}$/p' -e '/^set_conf_key() {$/,/^}$/p' \
  "$container/usr/local/bin/entrypoint.sh")
HERMES_CONFIG="$workdir/hermes.conf"
for add in ensure_conf_key set_conf_key; do
  printf 'adapter_name = /dev/dri/renderD129' >"$HERMES_CONFIG"
  "$add" upnp enabled
  "$add" headless_mode enabled
  [ "$(cat "$HERMES_CONFIG")" = $'adapter_name = /dev/dri/renderD129\nupnp = enabled\nheadless_mode = enabled' ] ||
    fail "$add damaged the configuration"
done

# UPnP opens ports to the internet: a start never turns it on, and keeps what the user chose.
# shellcheck source=/dev/null
source <(sed -n -e '/^seed_config() {$/,/^}$/p' "$container/usr/local/bin/entrypoint.sh")
LEGACY_HERMES_CONFIG="$workdir/sunshine.conf"
RENDER_NODE="" KMS_ZEROCOPY=false START_PIPEWIRE=false
rm -- "$HERMES_CONFIG"
seed_config
grep -q '^address_family = both$' "$HERMES_CONFIG" || fail "a new configuration was not filled in"
! grep -q upnp "$HERMES_CONFIG" || fail "a new container opens ports by itself"
for value in enabled TRUE yes on 1; do
  printf 'upnp = %s\n' "$value" >"$HERMES_CONFIG"
  seed_config
  [ "$(grep upnp "$HERMES_CONFIG")" = "upnp = $value" ] || fail "the user's UPnP setting was changed"
done

# The focus watcher only acts when Virtual-1 is there without the focus.
mkdir "$workdir/bin"
cat >"$workdir/bin/swaymsg" <<'EOF'
#!/usr/bin/env bash
case "$*" in
  *get_outputs*) printf '%s\n' "$OUTPUTS" ;;
  *subscribe*) ;;
  *) printf '%s\n' "$*" >>"$SWAY_COMMANDS" ;;
esac
EOF
chmod +x "$workdir/bin/swaymsg"
# watch OUTPUTS: prints the commands sway was given for them.
watch() {
  : >"$workdir/commands"
  OUTPUTS="$1" SWAY_COMMANDS="$workdir/commands" PATH="$workdir/bin:$PATH" \
    bash "$container/usr/local/bin/hermes-focus-watch"
  cat "$workdir/commands"
}
[ "$(watch '[{"name": "Virtual-1", "focused": false}, {"name": "HEADLESS-1", "focused": true}]')" = "workspace 1" ] ||
  fail "Virtual-1 did not get the focus back"
[ -z "$(watch '[{"name": "Virtual-1", "focused": true}]')" ] || fail "the workspace changed on a focused Virtual-1"
[ -z "$(watch '[{"name": "HEADLESS-1", "focused": true}]')" ] || fail "the workspace changed without a Virtual-1"

# A restarted container still has the sockets and pid files of the daemons that
# were killed with it. The functions run here with their paths in $workdir.
run="$workdir/run"
mkdir -p "$run/dbus" "$run/avahi-daemon" "$workdir/runtime"
# shellcheck source=/dev/null
source <(sed -n -e '/^start_dbus() {$/,/^}$/p' -e '/^start_avahi() {$/,/^}$/p' -e '/^launch_sway() {$/,/^}$/p' \
  "$container/usr/local/bin/entrypoint.sh" | sed -e "s|/tmp/|$workdir/tmp/|g" -e "s|/run/|$run/|g" -e "s|/var/log/|$workdir/|g")
warn() { fail "$*"; }

# leftover PATH...: sockets nothing listens on any more.
leftover() {
  python3 -c 'import socket, sys
for path in sys.argv[1:]: socket.socket(socket.AF_UNIX).bind(path)' "$@"
}
dbus-uuidgen() { :; }
dbus-daemon() { [ ! -e "$run/dbus/pid" ] && touch "$workdir/dbus-started"; }
export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$run/dbus/system_bus_socket"
leftover "$run/dbus/system_bus_socket"
touch "$run/dbus/pid"
start_dbus
[ -e "$workdir/dbus-started" ] || fail "the system bus did not start after a restart"

# A bus passed in from the host stays, also one that turns the container away.
rm -f "$workdir/dbus-started" "$run/dbus/system_bus_socket"
python3 -c 'import socket, sys
s = socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.listen()
while True: s.accept()[0].close()' "$run/dbus/system_bus_socket" &
trap 'kill $(jobs -p) 2>/dev/null || true; rm -rf -- "$workdir"' EXIT
for _ in $(seq 1 50); do [ -S "$run/dbus/system_bus_socket" ] && break; sleep 0.1; done
start_dbus
[ -S "$run/dbus/system_bus_socket" ] && [ ! -e "$workdir/dbus-started" ] || fail "a running system bus was replaced"

pgrep() { return 1; }
avahi-daemon() { [ ! -e "$run/avahi-daemon/pid" ]; }
touch "$run/avahi-daemon/pid"
start_avahi

# Like sway: takes the first Wayland socket whose lock is free.
cat >"$workdir/bin/sway" <<'EOF'
#!/usr/bin/env python3
import fcntl, os, socket, sys, time
if os.environ.get("SWAY_FAILS"): sys.exit(1)
time.sleep(0.5)
run = os.environ["XDG_RUNTIME_DIR"]
def listen(path):
    if os.path.exists(path): os.unlink(path)
    s = socket.socket(socket.AF_UNIX); s.bind(path); s.listen()
    return s
for n in range(1, 9):
    lock = open(f"{run}/wayland-{n}.lock", "w")
    try: fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError: continue
    display = listen(f"{run}/wayland-{n}")
    break
time.sleep(0.2)
ipc = listen(f"{run}/sway-ipc.{os.getuid()}.{os.getpid()}.sock")
time.sleep(30)
EOF
chmod +x "$workdir/bin/sway"
export PATH="$workdir/bin:$PATH" XDG_RUNTIME_DIR="$workdir/runtime"
SWAY_CONFIG=/dev/null PIDS=()
# listens PATH: succeeds when something answers on the socket.
listens() {
  python3 -c 'import socket, sys
socket.socket(socket.AF_UNIX).connect(sys.argv[1])' "$1" 2>/dev/null
}
leftover "$XDG_RUNTIME_DIR/wayland-1" "$XDG_RUNTIME_DIR/sway-ipc.0.1.sock"
touch "$XDG_RUNTIME_DIR/wayland-1.lock"
# An X display that was passed in, or one that runs, stays.
mkdir -p "$workdir/tmp/.X11-unix"
touch "$workdir/tmp/.X0-lock" "$workdir/tmp/.X11-unix/X0"
if DISPLAY=:0 SWAY_FAILS=1 launch_sway; then fail "a sway that did not start was reported as running"; fi
unset DISPLAY
pgrep() { return 0; }
if SWAY_FAILS=1 launch_sway; then fail "a sway that did not start was reported as running"; fi
[ -e "$workdir/tmp/.X0-lock" ] && [ -e "$workdir/tmp/.X11-unix/X0" ] || fail "the X display in use was removed"
pgrep() { return 1; }
if SWAY_FAILS=1 launch_sway; then fail "a sway that did not start was reported as running"; fi
leftover "$XDG_RUNTIME_DIR/wayland-1"
launch_sway || fail "sway did not start after a restart"
listens "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" || fail "WAYLAND_DISPLAY names a dead socket"
listens "$SWAYSOCK" || fail "SWAYSOCK names a dead socket"
[ ! -e "$workdir/tmp/.X0-lock" ] && [ ! -e "$workdir/tmp/.X11-unix/X0" ] || fail "the X display of the old sway stayed"
# The socket of a compositor that runs stays.
if SWAY_FAILS=1 launch_sway; then :; fi
listens "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" || fail "the socket of a running compositor was removed"

echo "Container script tests passed."
