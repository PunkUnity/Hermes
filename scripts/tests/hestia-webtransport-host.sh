#!/usr/bin/env bash
# Exercise paired status and live media with a disposable Hermes profile.
set -euo pipefail
umask 077

if [[ $# -lt 2 || $# -gt 3 ]]; then
    printf 'Usage: %s HERMES PAIRED_STATUS [PAIRED_MEDIA]\n' "$0" >&2
    exit 2
fi
host_binary=$(realpath "$1")
paired_status=$(realpath "$2")
test -x "$host_binary"
test -x "$paired_status"
paired_media=
if [[ $# -eq 3 ]]; then
    paired_media=$(realpath "$3")
    test -x "$paired_media"
fi

fixture=$(mktemp -d)
host_pid=
display_pid=
pulse_pid=
host_id=0a7be626-c706-4081-9a8a-70b6bc129841
http_port=48289
status_port=48443
app_title="Hestia media fixture"
client="$fixture/client"
state="$fixture/host"
mkdir -p "$client" "$state" "$fixture/runtime" "$fixture/data" "$fixture/cache"
export XDG_CONFIG_HOME="$state" XDG_DATA_HOME="$fixture/data"
export XDG_RUNTIME_DIR="$fixture/runtime" XDG_CACHE_HOME="$fixture/cache"

stop_host() {
    if [[ -z $host_pid ]]; then
        return
    fi
    if kill -TERM "$host_pid" 2>/dev/null; then
        for _ in {1..80}; do
            kill -0 "$host_pid" 2>/dev/null || break
            sleep 0.1
        done
        kill -KILL "$host_pid" 2>/dev/null || true
    fi
    wait "$host_pid" 2>/dev/null || true
    host_pid=
}

cleanup() {
    local status=$?
    stop_host
    if [[ -n $display_pid ]]; then
        kill "$display_pid" 2>/dev/null || true
        wait "$display_pid" 2>/dev/null || true
    fi
    if [[ -n $pulse_pid ]]; then
        kill "$pulse_pid" 2>/dev/null || true
        wait "$pulse_pid" 2>/dev/null || true
    fi
    if [[ $status -ne 0 ]]; then
        for log in "$fixture"/host-*.log "$fixture"/media-*.log "$fixture/xvfb.log" "$fixture/pulse.log"; do
            if [[ -f $log ]]; then
                printf '%s\n' "${log##*/}" >&2
                tail -70 "$log" >&2
            fi
        done
    fi
    rm -rf -- "$fixture"
}
trap cleanup EXIT

openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj /CN=hermes-status-fixture \
    -addext subjectAltName=IP:127.0.0.1 \
    -keyout "$state/host.key" -out "$state/host.pem" > /dev/null 2>&1
# A paired client certificate is an end entity, including in the QUIC TLS check.
openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj /CN=hestia-status-fixture \
    -addext basicConstraints=critical,CA:FALSE \
    -keyout "$client/client.key" -out "$client/client.pem" > /dev/null 2>&1
jq -n --rawfile cert "$client/client.pem" --arg id "$host_id" \
    '{root:{uniqueid:$id,
        named_devices:[{name:"Hestia status fixture",uuid:"87135f4d-1023-44c7-97f9-1e5dab3ec091",cert:$cert}]}}' \
    > "$state/hermes_state.json"
jq -n --rawfile cert "$client/client.pem" --rawfile key "$client/client.key" \
    '{unique_id:"0123456789abcdef",certificate_pem:$cert,private_key_pem:$key}' \
    > "$client/identity.json"
jq -n --rawfile cert "$state/host.pem" --argjson http "$http_port" --arg id "$host_id" \
    '{hosts:[{id:$id,name:"Hermes CI",address:"127.0.0.1",
        http_port:$http,https_port:($http-5),server_cert_pem:$cert}]}' \
    > "$client/hosts.json"

jq -n --arg title "$app_title" \
    '{env:{},apps:[{name:$title,"force-virtual-display":true,"virtual-display":false}]}' \
    > "$state/apps.json"

if [[ -n $paired_media ]]; then
    export PULSE_SERVER="unix:$fixture/pulse.sock"
    export PULSE_COOKIE="$fixture/pulse.cookie"
    export PULSE_CONFIG_PATH="$fixture/pulse-config"
    export PULSE_STATE_PATH="$fixture/pulse-state"
    export PULSE_RUNTIME_PATH="$fixture/pulse-runtime"
    mkdir -p "$PULSE_CONFIG_PATH"
    head -c 256 /dev/urandom > "$PULSE_COOKIE"
    cat > "$fixture/pulse.pa" <<EOF
.fail
load-module module-native-protocol-unix socket=$fixture/pulse.sock auth-cookie=$PULSE_COOKIE
load-module module-null-sink sink_name=fixture rate=48000 channels=2
set-default-sink fixture
EOF
    pulseaudio --daemonize=no --use-pid-file=no --exit-idle-time=-1 \
        -nF "$fixture/pulse.pa" > "$fixture/pulse.log" 2>&1 &
    pulse_pid=$!
    for _ in {1..100}; do
        [[ -S $fixture/pulse.sock ]] && break
        kill -0 "$pulse_pid"
        sleep 0.1
    done
    [[ -S $fixture/pulse.sock ]]
fi

Xvfb -noreset -nolisten tcp -screen 0 1920x1080x24 -displayfd 3 \
    3>"$fixture/display" > "$fixture/xvfb.log" 2>&1 &
display_pid=$!
for _ in {1..100}; do
    [[ -s $fixture/display ]] && break
    kill -0 "$display_pid"
    sleep 0.1
done
read -r display < "$fixture/display"
[[ $display =~ ^[0-9]+$ ]]
export DISPLAY=":$display"

run_media() {
    local port=$1
    local app_id
    local report
    app_id=$(curl --noproxy 127.0.0.1 --max-time 5 -fsS \
        --cacert "$state/host.pem" --cert "$client/client.pem" --key "$client/client.key" \
        "https://127.0.0.1:$((http_port - 5))/applist?uniqueid=0123456789abcdef" |
        python3 -c '
import sys
from xml.etree import ElementTree

root = ElementTree.parse(sys.stdin).getroot()
matches = [app.findtext("ID") for app in root.findall("App") if app.findtext("AppTitle") == sys.argv[1]]
if len(matches) != 1 or not matches[0] or not matches[0].isdecimal():
    raise SystemExit("Hestia media fixture app was not listed exactly once")
print(matches[0])
' "$app_title")
    report=$(timeout 25s "$paired_media" "$client" "$host_id" "$app_id" 3 |
        tee "$fixture/media-$port.log")
    printf '%s\n' "$report"
    grep -Fxq 'launch_resumed=false' <<< "$report"
    grep -Fxq 'gamestream_closed_early=false' <<< "$report"
    grep -Eq '^gamestream_video_sample_units=[1-9][0-9]*$' <<< "$report"
    grep -Eq '^gamestream_opus_sample_units=[1-9][0-9]*$' <<< "$report"
    if [[ $port -eq 0 ]]; then
        grep -Fxq 'webtransport_status=no offer' <<< "$report"
        grep -Fxq 'webtransport_video_units=0' <<< "$report"
        grep -Fxq 'webtransport_opus_units=0' <<< "$report"
    else
        grep -Fxq 'webtransport_status=attached' <<< "$report"
        grep -Fxq 'webtransport_closed_early=false' <<< "$report"
        grep -Fxq 'webtransport_invalid_datagrams=0' <<< "$report"
        grep -Eq '^webtransport_video_sample_units=[1-9][0-9]*$' <<< "$report"
        grep -Eq '^webtransport_opus_sample_units=[1-9][0-9]*$' <<< "$report"
    fi
}

run_status() {
    local name=$1
    local port=$2
    local expected=$3
    local config="$fixture/$name.conf"
    local log="$fixture/host-$name.log"
    cat > "$config" <<EOF
port = $http_port
address_family = ipv4
capture = x11
encoder = software
upnp = disabled
enable_discovery = disabled
cert = $state/host.pem
pkey = $state/host.key
file_state = $state/hermes_state.json
file_apps = $state/apps.json
hestia_webtransport_port = $port
EOF
    "$host_binary" "$config" > "$log" 2>&1 &
    host_pid=$!

    local ready=false
    for _ in {1..80}; do
        if curl --noproxy 127.0.0.1 --max-time 1 -fsS "http://127.0.0.1:$http_port/serverinfo" > /dev/null 2>&1; then
            ready=true
            break
        fi
        kill -0 "$host_pid"
        sleep 0.25
    done
    [[ $ready == true ]]
    if [[ $port -ne 0 ]]; then
        for _ in {1..80}; do
            grep -Fq "Hestia WebTransport status listening on UDP $port" "$log" && break
            kill -0 "$host_pid"
            sleep 0.1
        done
        grep -Fq "Hestia WebTransport status listening on UDP $port" "$log"
    fi
    local report
    report=$(timeout 20s "$paired_status" "$client" "$host_id")
    printf '%s\n' "$report"
    grep -Fq "$expected" <<< "$report"
    if [[ $port -eq 0 ]]; then
        grep -Fq 'Hermes did not advertise a supported WebTransport endpoint' <<< "$report"
    fi
    if [[ -n $paired_media ]]; then
        run_media "$port"
    fi
    stop_host
}

run_status enabled "$status_port" 'Paired WebTransport status ready'
run_status disabled 0 'Paired GameStream status ready'
