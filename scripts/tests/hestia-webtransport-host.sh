#!/usr/bin/env bash
# Exercise the paired-client status path with a disposable Hermes profile.
set -euo pipefail
umask 077

if [[ $# -ne 2 ]]; then
    printf 'Usage: %s HERMES PAIRED_STATUS\n' "$0" >&2
    exit 2
fi
host_binary=$(realpath "$1")
paired_status=$(realpath "$2")
test -x "$host_binary"
test -x "$paired_status"

fixture=$(mktemp -d)
host_pid=
display_pid=
http_port=48289
status_port=48443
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
    if [[ $status -ne 0 ]]; then
        for log in "$fixture"/host-*.log "$fixture/xvfb.log"; do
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
    -keyout "$state/host.key" -out "$state/host.pem" > /dev/null 2>&1
# A paired client certificate is an end entity, including in the QUIC TLS check.
openssl req -x509 -newkey rsa:2048 -nodes -days 1 -subj /CN=hestia-status-fixture \
    -addext basicConstraints=critical,CA:FALSE \
    -keyout "$client/client.key" -out "$client/client.pem" > /dev/null 2>&1
jq -n --rawfile cert "$client/client.pem" \
    '{root:{uniqueid:"0a7be626-c706-4081-9a8a-70b6bc129841",
        named_devices:[{name:"Hestia status fixture",uuid:"87135f4d-1023-44c7-97f9-1e5dab3ec091",cert:$cert}]}}' \
    > "$state/hermes_state.json"
jq -n --rawfile cert "$client/client.pem" --rawfile key "$client/client.key" \
    '{unique_id:"0123456789abcdef",certificate_pem:$cert,private_key_pem:$key}' \
    > "$client/identity.json"
jq -n --rawfile cert "$state/host.pem" --argjson http "$http_port" \
    '{hosts:[{id:"hermes-ci",name:"Hermes CI",address:"127.0.0.1",
        http_port:$http,https_port:($http-5),server_cert_pem:$cert}]}' \
    > "$client/hosts.json"

Xvfb -nolisten tcp -screen 0 1280x720x24 -displayfd 3 \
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
    report=$(timeout 20s "$paired_status" "$client" hermes-ci)
    printf '%s\n' "$report"
    grep -Fq "$expected" <<< "$report"
    if [[ $port -eq 0 ]]; then
        grep -Fq 'Hermes did not advertise a supported WebTransport endpoint' <<< "$report"
    fi
    stop_host
}

run_status enabled "$status_port" 'Paired WebTransport status ready'
run_status disabled 0 'Paired GameStream status ready'
