#!/usr/bin/env bash
# Builds this branch and lets it take the place of the installed Hermes for
# three streams: as Hermes is today, with the new changes, and with a restart
# of the sound service. It installs no Hermes package and changes no settings:
# the test version runs from this folder, and the installed one is started
# again at the end.
#
# The build and the streams run as services of your user, so this also works
# over SSH and goes on when the connection drops. Run it again to see where it
# is, or to see the result. "test-new.sh again" repeats the streams.
set -u
here=$(dirname "$(readlink -f "$0")"); cd "$here" || exit 1
say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
die() { printf '\n\033[1;31m==> %s\033[0m\n' "$*"; exit 1; }
bin=$here/test-files/usr/bin/hermes results=$here/results.txt progress=$here/progress.txt tools=$here/build-tools.txt
part=streams

running() { case $(systemctl --user show -P ActiveState "hermes-new-$1.service" 2>/dev/null) in active|activating|deactivating) ;; *) false ;; esac; }
start() { # build or streams, where its output goes, more settings...
  local name=$1 output=$2; shift 2
  systemd-run --user --quiet --collect --unit="hermes-new-$name" -p "StandardOutput=truncate:$output" -p StandardError=inherit \
    "$@" "$here/test-new.sh" "$name" service || die "Could not start the $name service."
}

# ---- The build, as a service ----
build() {
  rm -rf test-package test-files test-files.new; mkdir -p test-package test-files.new
  git submodule update --init --recursive --depth 1 --jobs 8 || exit 1
  PKGDEST=$here/test-package BUILDDIR=$here/test-build MAKEFLAGS=-j$(nproc) makepkg -f --nosign --noconfirm || exit 1
  bsdtar -xf "$(find test-package -name 'hermes-streaming-[0-9]*.pkg.tar*' | head -1)" -C test-files.new usr/bin || exit 1
  mv test-files.new test-files
}

# ---- The three streams, as a service ----
config=${XDG_CONFIG_HOME:-$HOME/.config}/hermes/hermes.conf
port=$(sed -n 's/^[[:space:]]*port[[:space:]]*=[[:space:]]*\([0-9]*\).*/\1/p' "$config" 2>/dev/null | tail -1); port=${port:-47989}
answers() { curl -m 1 -fsS --noproxy '*' "http://127.0.0.1:$port/serverinfo" >/dev/null 2>&1; }
test_pid=
end_test() { [ -n "$test_pid" ] && { kill "$test_pid" 2>/dev/null; wait "$test_pid" 2>/dev/null; }; test_pid=; }

# All of them use a virtual display: EVDI if this PC has it, because the display
# change is for that one, else the one from your settings. If it doesn't start,
# they use the monitor.
virtual=yes backend=()
modinfo evdi >/dev/null 2>&1 && ldconfig -p | grep -q libevdi && backend=(virtual_display_backend=evdi)
beep() { # One short tone a second, until stopped.
  perl -e '$r=48000; $d=pack("v*",map{my$t=$_/$r; $t<.12?(int(6000*sin(6.2832*660*$t))&65535):0} 0..$r-1); print "RIFF".pack("V",36+length$d)."WAVEfmt ".pack("VvvVVvv",16,1,1,$r,2*$r,2,16)."data".pack("V",length$d).$d' > "$here/beep.wav"
  while :; do pw-play "$here/beep.wav" 2>/dev/null || sleep 1; done
}
sound_service() { for s in pipewire-pulse pulseaudio; do systemctl --user is-active -q $s && { echo $s; return; }; done; }
round() { # number, name, what to do, shortest time in seconds, new or old
  local n=$1 name=$2 todo=$3 shortest=$4 log=$here/round-$1.log start seconds args beeper="" service vars=(); [ "$5" = new ] && vars=(HERMES_TEST_NEW=1)
  while :; do
    rm -f "$log"; args=("${backend[@]}"); [ $virtual = yes ] && args+=(headless_mode=enabled)
    env "${vars[@]}" "$bin" min_log_level=info "log_path=$log" system_tray=disabled "${args[@]}" > "$here/round-$n.out" 2>&1 & test_pid=$!
    for _ in {1..120}; do answers && break; kill -0 $test_pid 2>/dev/null || break; sleep .5; done
    answers || { tail -20 "$here/round-$n.out"; die "The test version did not start. Send me the lines above."; }
    say "Stream $n of 3: $name"; printf '%s\n' "$todo"
    start=$SECONDS
    until grep -q 'CLIENT CONNECTED' "$log" 2>/dev/null; do
      kill -0 $test_pid 2>/dev/null || die "The test version stopped by itself. Send me $log."
      if [ $virtual = yes ] && grep -qE 'Virtual display was requested but|did not activate|Cannot allocate a session output|Nobody is logged' "$log" 2>/dev/null; then
        virtual=no; cp "$log" "$here/virtual-display-failed.log"; end_test
        echo "     The virtual display did not start, so this uses your monitor. Start the stream again in 15 seconds."
        continue 2
      fi
      [ $((SECONDS - start)) -lt 3600 ] || die "Nobody connected for an hour, so the test stopped."
      sleep 1
    done
    start=$SECONDS; echo "     Connected."; service=
    [ "$n" = 3 ] && { sleep 3; beep & beeper=$!; }
    until grep -q 'Session ended:' "$log"; do
      kill -0 $test_pid 2>/dev/null || break
      if [ "$n" = 3 ] && [ -z "$service" ] && [ $((SECONDS - start)) -ge 20 ]; then
        service=$(sound_service); service=${service:-none}
        echo "restart of $service at $(date +%T)" > "$here/sound.txt"
        [ "$service" = none ] || systemctl --user restart "$service"
        echo "     The sound service was restarted. The tone should come back within about 10 seconds."
      fi
      [ $((SECONDS - start)) -ge "$shortest" ] && [ "$shortest" -gt 0 ] && { echo "     That is long enough. You can disconnect."; shortest=0; }
      sleep 1
    done
    seconds=$((SECONDS - start)); [ -n "$beeper" ] && { kill $beeper 2>/dev/null; wait $beeper 2>/dev/null; pkill -f "pw-play $here/beep.wav"; }
    sleep 4; end_test
    [ "$shortest" = 0 ] && break
    echo "     That was only $seconds seconds. Please do this one again."
  done
  { echo; echo "## Stream $n: $name ($seconds s, ${args[*]} ${vars[*]})"; [ "$n" = 3 ] && cat "$here/sound.txt"
    grep -E 'TESTAB|Settings. Virtual display|Virtual Display created|Pixel path|[Ss]ound|[Aa]udio|Warning:|Error:|Fatal:' "$log" \
      | sed -E 's/^\[[0-9-]+ ([0-9:.]+)\]/\1/; s/([0-9]{1,3}\.){3}[0-9]{1,3}/<address>/g; s/([0-9a-fA-F]{1,4}:){3,}[0-9a-fA-F:]+/<address>/g' | head -250
  } >> "$results"
}

# The usual 5 %, 50 % and 95 % time between two pictures, from the parts where
# the picture moved.
pictures() { sed -nE 's#.*TESTAB evdi [a-z]+ grabs ([0-9]+) gap ms ([0-9.e+-]+)/([0-9.e+-]+)/([0-9.e+-]+)/.*#\1 \2 \3 \4#p' "$here/round-$1.log" | awk '$1>=100' > "$here/round-$1.gaps"
  [ -s "$here/round-$1.gaps" ] || { echo "no numbers"; return; }
  for c in 2 3 4; do sort -g -k$c,$c "$here/round-$1.gaps" | awk -v c=$c '{v[NR]=$c} END{printf "%.1f ", v[int((NR+1)/2)]}'; done; echo "ms ($(wc -l < "$here/round-$1.gaps") parts)"; }

take_over() {
  trap end_test EXIT; trap 'exit 130' INT TERM HUP
  systemctl --user stop hermes 2>/dev/null
  for _ in {1..20}; do answers || break; sleep .5; done
  answers && die "Hermes is still running after I stopped its service, so I changed nothing."
}

streams() {
  { echo "Hermes test, today and new, $(date '+%F %H:%M')"; pacman -Q hermes-streaming evdi-dkms pipewire pipewire-pulse kwin 2>/dev/null; uname -r; } > "$results"
  take_over
  local todo="  1. Start the desktop stream on your phone.
  2. Play a video in it for about 4 minutes.
  3. Disconnect, and save Hestia's stream report.
     Wait about 15 seconds before you start the next stream."
  round 1 "Hermes as it is today" "$todo" 200 old
  round 2 "with the new changes" "$todo" 200 new
  round 3 "does the sound come back?" "  1. Start the desktop stream on your phone. You hear a short tone every second.
  2. After 20 seconds the tone stops. Listen if it comes back.
  3. Disconnect after about a minute." 45 new
  { echo; echo "RESULT"
    [ $virtual = yes ] && echo "Screen: virtual display" || echo "Screen: monitor"
    if grep -q 'TESTAB evdi' "$here"/round-[12].log; then
      echo "Time between pictures (5 % / usual / 95 %), today: $(pictures 1)"
      echo "Time between pictures (5 % / usual / 95 %), new:   $(pictures 2)"
    else echo "Display change: not used here, it is only for EVDI displays."; fi
    echo "Sound: did the tone come back in stream 3? Only you can tell."
  } | tee -a "$results"
}

if [ "${2:-}" = service ]; then "$1"; exit; fi
case ${1:-} in ''|again) ;; *) die "Use it without anything after it, or with \"again\"." ;; esac

# ---- What you see ----
[ "$(id -u)" != 0 ] || die "Run this as your normal user, not with sudo."
command -v makepkg >/dev/null || die "This test needs Arch or a system based on it."
[ -x /usr/bin/hermes ] || die "Hermes isn't installed here."
systemctl --user show-environment >/dev/null 2>&1 || die "Your user's services can't be reached from here."

if ! running $part; then
  if [[ "$*" != *again* ]] && [ -n "$(find "$results" -mmin -720 2>/dev/null)" ] && grep -q '^RESULT' "$results"; then
    say "The test is done. This was the result:"; sed -n '/^RESULT/,$p' "$results"
    echo; echo "To do it again: $here/test-new.sh again"; exit 0
  fi
  systemctl --user show-environment | grep -qE '^(WAYLAND_DISPLAY|DISPLAY)=' || die "Nobody is logged in to the desktop on this PC, and the streams need that. I changed nothing."

  if [ ! -x "$bin" ] || [ -s "$tools" ] || ! getcap "$bin" | grep -q cap_sys_admin; then
    say "Your password is needed for build tools and for screen capture rights on the test version."
    sudo -v || exit 1
    (while sleep 50; do sudo -n -v 2>/dev/null || exit; kill -0 $$ 2>/dev/null || exit; done) & trap 'kill %1 2>/dev/null' EXIT
  fi
  if [ ! -x "$bin" ]; then
    if ! running build; then
      mapfile -t missing < <(makepkg --printsrcinfo | sed -nE 's/^[[:space:]]*(make)?depends = //p' | xargs -d '\n' pacman -T)
      if [ ${#missing[@]} -gt 0 ]; then
        # Remember exactly what gets installed, to take it away again afterwards.
        pacman -S --print-format %n "${missing[@]}" 2>/dev/null | sort -u | comm -23 - <(pacman -Qq | sort -u) >> "$tools"
        sudo pacman -S --asdeps --needed --noconfirm "${missing[@]}" || die "Could not install the build tools. Update your system first, then run this again."
      fi
      start build "$here/build.log" -E "PATH=$PATH"
    fi
    say "Building. This is the long part. You can close the connection and run this again later."
    trap 'systemctl --user stop hermes-new-build; exit 130' INT
    SECONDS=0; while running build; do printf '\r     %d min %02d s' $((SECONDS / 60)) $((SECONDS % 60)); sleep 1; done; echo
    trap - INT
    [ -x "$bin" ] || { tail -30 build.log; die "The build failed. Send me the lines above."; }
  fi
  getcap "$bin" | grep -q cap_sys_admin || sudo setcap cap_sys_admin,cap_mknod,cap_sys_chroot+p "$bin" || die "Could not give the test version its capture rights."
  if [ -s "$tools" ]; then
    say "Removing the build tools again."
    mapfile -t extra < <(sort -u "$tools" | comm -12 - <(pacman -Qq | sort -u))
    [ ${#extra[@]} -eq 0 ] || sudo pacman -Rn --noconfirm "${extra[@]}" >/dev/null 2>&1 || echo "     Some of them are in use by something else, so I left them: ${extra[*]}"
    rm -f "$tools"
  fi

  after=(-p RuntimeMaxSec=3h)
  [ -x /usr/bin/hermes-monitor-recovery ] && after+=(-p "ExecStopPost=-/usr/bin/hermes-monitor-recovery")
  # It waits 5 seconds before it starts, and counts as "activating" until then.
  [[ $(systemctl --user show -P ActiveState hermes) =~ ^(active|activating|reloading)$ ]] && after+=(-p "ExecStopPost=/usr/bin/systemctl --user --no-block start hermes")
  rm -f "$results"; : > "$progress"; start $part "$progress" "${after[@]}"
fi

echo; echo "If this connection drops, go on with the stream. Afterwards run this again to see the result."
trap 'systemctl --user stop hermes-new-'$part INT
tail -n +1 -F "$progress" 2>/dev/null & follow=$!
while running $part; do sleep 1; done
sleep 1; kill $follow 2>/dev/null; wait $follow 2>/dev/null
grep -q '^RESULT' "$results" 2>/dev/null && say "All done. The details are in $results"
for _ in {1..30}; do systemctl --user is-active -q hermes && { say "Your normal Hermes is running again."; break; }; sleep 1; done
