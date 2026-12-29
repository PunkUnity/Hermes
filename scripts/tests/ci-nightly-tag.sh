#!/usr/bin/env bash
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"

git init -q -b main origin
git -C origin config user.name "CI Test"
git -C origin config user.email "ci@example.invalid"
commit() {
    mkdir -p "origin/$(dirname "$1")"
    printf '%s\n' "$2" > "origin/$1"
    git -C origin add -- "$1"
    git -C origin commit -qm "$2"
}
commit .github/workflows/build.yml first
built="$(git -C origin rev-parse HEAD)"
git clone -q --depth=1 "file://$tmp/origin" checkout

# A gh that refuses to write the tag as many times as the test says.
mkdir bin
cat > bin/gh <<'GH'
#!/usr/bin/env bash
printf '%s\n' "$*" >> "$CALLS"
if [[ "$*" != *"-X "* ]]; then
    [[ "$TAG_EXISTS" == true ]]
    exit
fi
left="$(cat "$REFUSALS")"
if ((left > 0)); then
    echo "$((left - 1))" > "$REFUSALS"
    exit 1
fi
GH
chmod +x bin/gh

check() {
    local name="$1" tag_exists="$2" refusals="$3" status="$4" output="$5" writes="$6" got=0
    : > output
    : > calls
    echo "$refusals" > refusals
    (cd checkout && PATH="$tmp/bin:$PATH" CALLS="$tmp/calls" REFUSALS="$tmp/refusals" TAG_EXISTS="$tag_exists" RETRY_SECONDS=0 \
        GITHUB_REPOSITORY=example/hermes GITHUB_SHA="$built" GITHUB_OUTPUT="$tmp/output" \
        bash "$root/scripts/ci/move-nightly-tag.sh") > log 2>&1 || got=$?
    if [[ "$got" != "$status" || "$(cat output)" != "$output" || "$(grep -o -- '-X [A-Z]*' calls | sort | uniq -c | xargs)" != "$writes" ]]; then
        printf '%s: status %s, output "%s"\n' "$name" "$got" "$(cat output)" >&2
        cat calls log >&2
        return 1
    fi
}

check "moves the tag" true 0 0 moved=true "1 -X PATCH"
check "creates a missing tag" false 0 0 moved=true "1 -X POST"
check "tries again" true 2 0 moved=true "3 -X PATCH"
check "fails when nothing explains the refusal" true 3 1 "" "3 -X PATCH"
commit src/main.cpp second
check "still fails after an ordinary change on main" true 3 1 "" "3 -X PATCH"
commit .github/workflows/build.yml third
mv origin away
check "tries again without a network" true 2 0 moved=true "3 -X PATCH"
check "fails without a network" true 3 1 "" "3 -X PATCH"
mv away origin
check "leaves the nightly to a build with newer workflows" true 3 0 moved=false "1 -X PATCH"
echo "Nightly tag tests passed"
