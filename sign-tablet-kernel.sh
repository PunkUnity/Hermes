#!/usr/bin/env bash
# Runs on the owner's PC. Takes the tested tablet work, writes every commit again with the
# owner as author and with the owner's signature, and moves the main branch of the fork
# gts7xl-mainline forward to it. Nothing is forced. The key stays on this PC.
# Our own kernel patches get the owner as author and a sign-off line, and no other name.
# Patches of other people keep their authors and lines.
set -Eeuo pipefail
export LC_ALL=C; GPG_TTY=$(tty || true); export GPG_TTY
from=d9b137fa8f88a6ec32a8c343181c59d2c8e7a5ea
base=258485c
work=claude/wizardly-feynman-udvxf0
stop() { trap - ERR; printf '\nSTOPPED: %s\nNothing was pushed.\n' "$*"; exit 1; }
trap 'stop "error in line $LINENO"' ERR
H=$HOME/hermes-sign
[[ -d $H ]] || stop 'the folder ~/hermes-sign is missing'
U=${SIGN_PUSH:-$(git -C "$H" remote -v | grep -ioE '[^[:space:]]*punkunity/' | head -n1)}
R=${SIGN_READ:-https://github.com/PunkUnity/gts7xl-mainline}
D=$(mktemp -d); agent=
trap 'rm -rf "$D"; [[ -z $agent ]] || kill "$agent"' EXIT
git init -q "$D/r"; cd "$D/r"
for k in user.name user.email user.signingkey gpg.format gpg.program gpg.ssh.program; do
    v=$(git -C "$H" config "$k" || true); [[ -z $v ]] || git config "$k" "$v"
done
name=$(git config user.name); mail=$(git config user.email)
[[ $mail == *@users.noreply.github.com ]] || stop 'your mail in ~/hermes-sign is not the GitHub address'
echo "Author and signature: $name <$mail>"
git fetch -q "$R" "refs/heads/$work:refs/w" refs/heads/main:refs/m
base=$(git rev-parse "$base"); main=$(git rev-parse refs/m)
if [[ $main != "$base" ]]; then
    if [[ $(git log -1 --format=%B refs/m) == *"Signed from work commit $from"* ]]; then
        printf '\nmain is signed already\nSIGNED-DONE\n'; exit 0
    fi
    stop 'the main branch has changed since this was prepared'
fi

# An SSH key with a password: ask once, not for every commit.
key=$(git config --type=path user.signingkey || true); key=${key%.pub}
if [[ $(git config gpg.format || true) == ssh && -f $key ]] && ! ssh-keygen -y -P '' -f "$key" >/dev/null 2>&1; then
    eval "$(ssh-agent -s)" >/dev/null; agent=$SSH_AGENT_PID
    ssh-add -q "$key" || stop 'the key was not unlocked'
fi

declare -A new
mapfile -t all < <(git rev-list --reverse --topo-order "$base..$from")
echo "Signing ${#all[@]} commits"
export GIT_AUTHOR_NAME=$name GIT_AUTHOR_EMAIL=$mail
for c in "${all[@]}"; do
    p=(); for q in $(git log -1 --format=%P "$c"); do p+=(-p "${new[$q]:-$q}"); done
    GIT_AUTHOR_DATE=$(git log -1 --format=%aD "$c"); export GIT_AUTHOR_DATE
    if [[ $c == "$from" ]]; then
        printf 'linux: 0125-0132 keep exactly the lines of their authors\n\nOnly the message part of the eight files changes, not their code.\n' > "$D/m"
    else
        git log -1 --format=%B "$c" | sed -E '/^(Co-Authored-By: Claude|Claude-Session:)/Id' | git stripspace > "$D/m"
    fi
    new[$c]=$(git commit-tree -S -F "$D/m" "${p[@]}" "$c^{tree}")
done
unset GIT_AUTHOR_DATE
tip=${new[$from]}
[[ $(git rev-parse "$tip^{tree}") == $(git rev-parse "$from^{tree}") ]] || stop 'the files are not the same'

git checkout -q --detach "$tip"
n=0
for f in linux-patches/*.patch; do
    grep -qx 'From: Claude <noreply@anthropic.com>' "$f" || continue
    awk -v who="$name <$mail>" '
        !done && $0 == "From: Claude <noreply@anthropic.com>" { print "From: " who; next }
        !done && /^(Co-Authored-By: Claude|Claude-Session:)/ { next }
        !done && $0 == "---" {
            while (k && buf[k] == "") k--
            for (i = 1; i <= k; i++) print buf[i]
            if (buf[k] !~ /^[A-Z][A-Za-z-]+: [^ ]/ && buf[k] !~ /^\[/) print ""
            print "Signed-off-by: " who; print; done = 1; next }
        !done && body { buf[++k] = $0; next }
        !done && $0 == "" { body = 1 }
        { print }' "$f" > "$D/p"
    [[ $(sed '1,/^---$/d' "$f" | sha256sum) == $(sed '1,/^---$/d' "$D/p" | sha256sum) ]] || stop "the code in $f changed"
    grep -qx "Signed-off-by: $name <$mail>" "$D/p" || stop "no sign-off in $f"
    cat "$D/p" > "$f"; n=$((n + 1))
done
git add linux-patches
git commit -q -S -m 'linux: author and sign-off for our own patches' -m "Only the headers of $n patches change, not their code." -m "Signed from work commit $from"
bad=0
for c in $(git rev-list "$base..HEAD"); do
    git cat-file commit "$c" | sed '/^$/q' | grep -q '^gpgsig' || bad=1
    [[ $(git log -1 --format=%ae/%ce "$c") == "$mail/$mail" ]] || bad=1
    ! git log -1 --format='%an %cn %B' "$c" | grep -qiE 'claude|anthropic|chatgpt|codex|openai' || bad=1
done
[[ $bad == 0 ]] || stop 'a commit is without your name or signature, or names somebody else'
git push -q "${U}gts7xl-mainline.git" HEAD:refs/heads/main || stop 'GitHub did not accept the push'
echo "$(git rev-list --count "$base..HEAD") commits signed, $n patches signed off, main is now $(git rev-parse --short HEAD)"
echo SIGNED-DONE
