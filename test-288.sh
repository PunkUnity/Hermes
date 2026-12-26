#!/usr/bin/env bash
# Builds this branch and lets it take the place of the installed Hermes for
# three short streams. It installs no Hermes package and changes no settings:
# the test version runs from this folder, and the installed one is started
# again at the end.
#
# The build and the streams run as services of your user, so this also works
# over SSH and goes on when the connection drops. Run it again to see where it
# is, or to see the result. "test-288.sh again" repeats the streams.
set -u
here=$(dirname "$(readlink -f "$0")"); cd "$here" || exit 1
say() { printf '\n\033[1;36m==> %s\033[0m\n' "$*"; }
die() { printf '\n\033[1;31m==> %s\033[0m\n' "$*"; exit 1; }
bin=$here/test-files/usr/bin/hermes results=$here/results.txt progress=$here/progress.txt tools=$here/build-tools.txt

running() { case $(systemctl --user show -P ActiveState "hermes-288-$1.service" 2>/dev/null) in active|activating|deactivating) ;; *) false ;; esac; }
start() { # build or streams, where its output goes, more settings...
  local part=$1 output=$2; shift 2
  systemd-run --user --quiet --collect --unit="hermes-288-$part" -p "StandardOutput=truncate:$output" -p StandardError=inherit \
    "$@" "$here/test-288.sh" "$part" || die "Could not start the $part service."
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

# Streams 1 and 2 use a virtual display: that is where a still screen sends
# nothing new. If it doesn't start, they use the monitor.
virtual=yes
round() { # number, question, what to do, settings...
  local n=$1 name=$2 todo=$3 log=$here/round-$1.log start seconds args; shift 3
  while :; do
    rm -f "$log"; args=("$@"); [ "$n" != 3 ] && [ $virtual = yes ] && args+=(headless_mode=enabled)
    "$bin" min_log_level=info "log_path=$log" system_tray=disabled "${args[@]}" > "$here/round-$n.out" 2>&1 & test_pid=$!
    for _ in {1..120}; do answers && break; kill -0 $test_pid 2>/dev/null || break; sleep .5; done
    answers || { tail -20 "$here/round-$n.out"; die "The test version did not start. Send me the lines above."; }
    say "Stream $n of 3: $name"; printf '%s\n' "$todo"
    start=$SECONDS
    until grep -q 'CLIENT CONNECTED' "$log" 2>/dev/null; do
      kill -0 $test_pid 2>/dev/null || die "The test version stopped by itself. Send me $log."
      if [[ "${args[*]}" = *headless_mode* ]] && grep -qE 'Virtual display was requested but|did not activate|Cannot allocate a session output|Nobody is logged' "$log" 2>/dev/null; then
        virtual=no; cp "$log" "$here/virtual-display-failed.log"; end_test
        echo "     The virtual display did not start, so this uses your monitor. Start the stream again in 15 seconds."
        continue 2
      fi
      [ $((SECONDS - start)) -lt 1800 ] || die "Nobody connected for 30 minutes, so the test stopped."
      sleep 1
    done
    start=$SECONDS; echo "     Connected."
    until grep -q 'Session ended:' "$log"; do kill -0 $test_pid 2>/dev/null || break; sleep 1; done
    seconds=$((SECONDS - start)); sleep 4; end_test
    if [ $seconds -lt 20 ]; then
      echo "     That was only $seconds seconds. Please do this one again."
    elif [ "$n" = 1 ] && ! grep -q 'Restarting the encoder' "$log"; then
      echo "     The bitrate never changed. Set Bitrate to Auto in Hestia (and don't use PyroWave), then do this one again."
    else break; fi
  done
  { echo; echo "## Stream $n: $name ($seconds s, ${args[*]})"
    grep -E 'TEST288|Rate control|Settings. Virtual display|Virtual Display created|Restarting the encoder|Bitrate restart|First keyframe|size cap|Pixel path|cursor|Warning:|Error:|Fatal:' "$log" \
      | sed -E 's/^\[[0-9-]+ ([0-9:.]+)\]/\1/; s/([0-9]{1,3}\.){3}[0-9]{1,3}/<address>/g; s/([0-9a-fA-F]{1,4}:){3,}[0-9a-fA-F:]+/<address>/g' | head -200
  } >> "$results"
}

# Median of the five-second medians and of the five-second worst values, from
# the parts where the picture moved.
delay() { sed -nE 's/.*TEST288 .*new ([0-9]+),.*ready ms ([0-9.e-]+)\/([0-9.e-]+)\/([0-9.e-]+),.*/\1 \2 \4/p' "$here/round-$1.log" > "$here/round-$1.all"
  awk '$1>=60' "$here/round-$1.all" > "$here/round-$1.delay"; [ -s "$here/round-$1.delay" ] || awk '$1>0' "$here/round-$1.all" > "$here/round-$1.delay"
  for c in 2 3; do sort -g -k$c,$c "$here/round-$1.delay" | awk -v c=$c '{v[NR]=$c} END{printf "%.1f ", v[int((NR+1)/2)]}'; done; }
# Blank pictures after a bitrate change. The one at the start of a stream is normal.
blank() { cat "$here"/round-[12].log | awk '/CLIENT CONNECTED/{r=0} /Restarting the encoder/{r=1;all++} r&&/TEST288 blank picture sent/{for(i=1;i<NF;i++){if($i=="sent")n+=$(i+1);if($i=="over"&&$(i+1)+0>ms)ms=$(i+1)+0} c++; r=0} END{if(c)printf "YES, after %d of %d bitrate changes, %d black pictures, the longest for %d ms", c,all,n,ms; else printf "no, in %d bitrate changes",all}'; }

streams() {
  trap end_test EXIT; trap 'exit 130' INT TERM HUP
  { echo "Hermes #288 test, $(date '+%F %H:%M')"; pacman -Q hermes-streaming mesa linux-firmware-amdgpu hermes-kms 2>/dev/null; uname -r; } > "$results"
  systemctl --user stop hermes 2>/dev/null
  for _ in {1..20}; do answers || break; sleep .5; done
  answers && die "Hermes is still running after I stopped its service, so I changed nothing."

  local todo="  1. Start the desktop stream on your phone.
  2. Don't touch anything for 20 seconds. Watch if the picture goes black.
  3. Move the pointer in circles for 20 seconds, then disconnect.
     Wait about 15 seconds before you start the next stream."
  round 1 "with the delay setting Hermes has today" "$todo" vaapi_async_depth=1 burst_pacing_multiplier=0
  round 2 "with the delay setting from the pull request" "$todo" vaapi_async_depth=2 burst_pacing_multiplier=0
  round 3 "with the pointer drawn by the phone" "  1. Start the desktop stream on your phone, with touch set to trackpad.
  2. Move the pointer onto buttons and text for 20 seconds. Look if clicks land where it points.
  3. Disconnect." vaapi_async_depth=1 burst_pacing_multiplier=0 cursor_mode=enabled

  local typical1 worst1 typical2 worst2
  read -r typical1 worst1 <<< "$(delay 1)"; read -r typical2 worst2 <<< "$(delay 2)"
  { echo; echo "RESULT"
    grep -q 'Settings. Virtual display on' "$here/round-1.log" && echo "Screen in streams 1 and 2: virtual display" || echo "Screen in streams 1 and 2: monitor"
    echo "1. Black picture after a bitrate change: $(blank)"
    echo "2. Delay on this graphics card, usual / worst: today $typical1 / $worst1 ms, pull request $typical2 / $worst2 ms"
    echo "3. Pointer: was it in the right place, and did it stay visible? Only you can tell."
  } | tee -a "$results"
}

case ${1:-} in build|streams) "$1"; exit ;; ''|again) ;; *) die "Use it without anything after it, or with \"again\"." ;; esac

# ---- What you see ----
[ "$(id -u)" != 0 ] || die "Run this as your normal user, not with sudo."
command -v makepkg >/dev/null || die "This test needs Arch or a system based on it."
[ -x /usr/bin/hermes ] || die "Hermes isn't installed here."
systemctl --user show-environment >/dev/null 2>&1 || die "Your user's services can't be reached from here."

if ! running streams; then
  if [ "${1:-}" != again ] && [ -n "$(find "$results" -mmin -720 2>/dev/null)" ] && grep -q '^RESULT' "$results"; then
    say "The test is done. This was the result:"; sed -n '/^RESULT/,$p' "$results"
    echo; echo "To do the three streams again: $here/test-288.sh again"; exit 0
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
    trap 'systemctl --user stop hermes-288-build; exit 130' INT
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

  say "On your phone, open Hestia's settings and set Bitrate to Auto."
  after=(-p RuntimeMaxSec=3h)
  [ -x /usr/bin/hermes-monitor-recovery ] && after+=(-p "ExecStopPost=-/usr/bin/hermes-monitor-recovery")
  systemctl --user is-active -q hermes && after+=(-p "ExecStopPost=/usr/bin/systemctl --user --no-block start hermes")
  rm -f "$results"; : > "$progress"; start streams "$progress" "${after[@]}"
fi

echo; echo "If this connection drops, go on with the streams. Afterwards run this again to see the result."
trap 'systemctl --user stop hermes-288-streams' INT
tail -n +1 -F "$progress" 2>/dev/null & follow=$!
while running streams; do sleep 1; done
sleep 1; kill $follow 2>/dev/null; wait $follow 2>/dev/null
grep -q '^RESULT' "$results" 2>/dev/null && say "All done. A screenshot of the RESULT lines is enough. The details are in $results"
for _ in {1..30}; do systemctl --user is-active -q hermes && { say "Your normal Hermes is running again."; break; }; sleep 1; done
