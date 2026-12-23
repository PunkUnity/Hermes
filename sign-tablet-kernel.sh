#!/usr/bin/env bash
# Runs on the owner's PC. Takes the tested tablet work, writes every commit again with the
# owner as author and with the owner's signature, and moves the main branch of the fork
# gts7xl-mainline forward to it. The old work branch and the three review branches are replaced
# by their signed versions, only if they are still what they were when this was prepared.
# Last, the PC's kernel folder is switched to main. The key stays on this PC.
# Our own kernel patches get the owner as author and a sign-off line, and no other name.
# Patches of other people keep their authors and lines.
set -Eeuo pipefail
export LC_ALL=C; GPG_TTY=$(tty || true); export GPG_TTY
from=d9b137fa8f88a6ec32a8c343181c59d2c8e7a5ea
base=258485c
work=claude/wizardly-feynman-udvxf0
review='adsp-heap-no-map=6df707e sound-user-session=8b5ea2b split-vendor=5ead6fd'
ai='claude|anthropic|chatgpt|codex|openai'
stop() { trap - ERR; printf '\nSTOPPED: %s\nNothing was pushed.\n' "$*"; exit 1; }
trap 'stop "error in line $LINENO"' ERR
for l in "$HOME"/gts7xl-kernel-org.*/build/lock; do
    [[ ! -e $l ]] || flock -n "$l" true || stop 'the kernel command is still running. Wait for INSTALL-PASSED, then run this again'
done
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
git fetch -q "$R" 'refs/heads/*:refs/remotes/o/*'
git update-ref refs/m refs/remotes/o/main
git cat-file -e "$from^{commit}" 2>/dev/null || git fetch -q "$R" "$from" || stop 'the tested version is not on GitHub'
base=$(git rev-parse "$base"); main=$(git rev-parse refs/m)
signed=
if [[ $main != "$base" ]]; then
    [[ $(git log -1 --format=%B refs/m) == *"Signed from work commit $from"* ]] || stop 'the main branch has changed since this was prepared'
    signed=1
fi

# An SSH key with a password: ask once, not for every commit.
key=$(git config --type=path user.signingkey || true); key=${key%.pub}
if [[ $(git config gpg.format || true) == ssh && -f $key ]] && ! ssh-keygen -y -P '' -f "$key" >/dev/null 2>&1; then
    eval "$(ssh-agent -s)" >/dev/null; agent=$SSH_AGENT_PID
    ssh-add -q "$key" || stop 'the key was not unlocked'
fi

clean() { git log -1 --format=%B "$1" | sed -E '/^(Co-Authored-By: Claude|Claude-Session:)/Id' | git stripspace; }
export GIT_AUTHOR_NAME=$name GIT_AUTHOR_EMAIL=$mail
if [[ -z $signed ]]; then
declare -A new
mapfile -t all < <(git rev-list --reverse --topo-order "$base..$from")
echo "Signing ${#all[@]} commits"
for c in "${all[@]}"; do
    p=(); for q in $(git log -1 --format=%P "$c"); do p+=(-p "${new[$q]:-$q}"); done
    GIT_AUTHOR_DATE=$(git log -1 --format=%aD "$c"); export GIT_AUTHOR_DATE
    if [[ $c == "$from" ]]; then
        printf 'linux: 0125-0132 keep exactly the lines of their authors\n\nOnly the message part of the eight files changes, not their code.\n' > "$D/m"
    else
        clean "$c" > "$D/m"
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
# The guides name some commits by number, for downloads. Give them the new numbers.
mapfile -t docs < <(git ls-files '*.md')
for c in "${all[@]}"; do
    grep -qF "${c:0:7}" "${docs[@]}" || continue
    sed -i "s/$c/${new[$c]}/g; s/\\b${c:0:7}\\b/${new[$c]:0:7}/g" "${docs[@]}"
done
git add -u
git commit -q -S -m 'linux: author and sign-off for our own patches' -m "Only the headers of $n patches change, not their code. The guides name the signed commits." -m "Signed from work commit $from"
bad=0
for c in $(git rev-list "$base..HEAD"); do
    git cat-file commit "$c" | sed '/^$/q' | grep -q '^gpgsig' || bad=1
    [[ $(git log -1 --format=%ae/%ce "$c") == "$mail/$mail" ]] || bad=1
    ! git log -1 --format='%an %cn %B' "$c" | grep -qiE "$ai" || bad=1
done
[[ $bad == 0 ]] || stop 'a commit is without your name or signature, or names somebody else'
git push -q "${U}gts7xl-mainline.git" HEAD:refs/heads/main || stop 'GitHub did not accept the push'
echo "ok: $(git rev-list --count "$base..HEAD") commits signed, $n patches signed off, main is now $(git rev-parse --short HEAD)"
git update-ref refs/m HEAD
elif [[ -n $(git grep -lF c1cdb45 refs/m -- '*.md' || true) ]]; then
    # main was signed by the first version of this script, which left the old numbers in the guides
    git checkout -q --detach refs/m
    mapfile -t docs < <(git ls-files '*.md')
    git log --format='%T-%at %H' "$base..refs/m" > "$D/signed"
    for c in $(git rev-list "$base..$from"); do
        grep -qF "${c:0:7}" "${docs[@]}" || continue
        t=$(awk -v k="$(git log -1 --format='%T-%at' "$c")" '$1 == k { print $2 }' "$D/signed")
        [[ ${#t} == 40 ]] || stop "no signed commit for ${c:0:7}"
        sed -i "s/$c/$t/g; s/\\b${c:0:7}\\b/${t:0:7}/g" "${docs[@]}"
    done
    git add -u
    git commit -q -S -m 'docs: name the signed commits' -m "Signed from work commit $from"
    git cat-file commit HEAD | sed '/^$/q' | grep -q '^gpgsig' || stop 'the commit has no signature'
    git push -q "${U}gts7xl-mainline.git" HEAD:refs/heads/main || stop 'GitHub did not accept the push'
    git update-ref refs/m HEAD
    echo 'ok: the guides name the signed commits'
fi
stop() { trap - ERR; printf '\nSTOPPED: %s\nmain is signed. The rest is not finished.\n' "$*"; exit 1; }

if [[ $(git rev-parse -q --verify "refs/remotes/o/$work" || true) == "$from" ]]; then
    git push -q --force-with-lease="refs/heads/$work:$from" "${U}gts7xl-mainline.git" "refs/m:refs/heads/$work" || stop 'the old work branch was not replaced'
    echo 'ok: old work branch replaced by the signed one'
fi
for x in $review; do
    b=review/${x%=*}; old=$(git rev-parse -q --verify "refs/remotes/o/$b" || true)
    if [[ $old != "${x#*=}"* ]]; then echo "skipped: $b is not as it was"; continue; fi
    GIT_AUTHOR_DATE=$(git log -1 --format=%aD "$old"); export GIT_AUTHOR_DATE
    clean "$old" > "$D/m"
    ! grep -qiE "$ai" "$D/m" || stop "$b still names an AI"
    t=$(git commit-tree -S -F "$D/m" -p "$(git log -1 --format=%P "$old")" "$old^{tree}")
    git cat-file commit "$t" | sed '/^$/q' | grep -q '^gpgsig' || stop "$b has no signature"
    git push -q --force-with-lease="refs/heads/$b:$old" "${U}gts7xl-mainline.git" "$t:refs/heads/$b" || stop "$b was not replaced"
    echo "ok: $b signed again"
done
for d in "$HOME"/gts7xl-kernel-org.*/repo; do
    [[ -d $d/.git ]] || continue
    if [[ -n $(git -C "$d" status --porcelain) ]]; then echo "skipped: $d has local changes"; continue; fi
    git -C "$d" fetch -q --depth 200 origin +refs/heads/main:refs/remotes/origin/main
    git -C "$d" config remote.origin.fetch '+refs/heads/main:refs/remotes/origin/main'
    git -C "$d" checkout -q -B main refs/remotes/origin/main
    git -C "$d" branch -q --set-upstream-to=origin/main main
    echo 'ok: the kernel folder on this PC follows main'
done
echo SIGNED-DONE
