#!/usr/bin/env bash
# Deletes the old branches in branches.txt from the PunkUnity forks. Runs on the owner's PC.
# First a full copy of every fork is made in ~/github-backup. A branch goes only if it is
# still at the commit in the list and no open pull request of the main project uses it.
# It can be started again at any time. branches.txt: REPOSITORY BRANCH COMMIT
set -uo pipefail
export GIT_TERMINAL_PROMPT=0 LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
list=$here/branches.txt
read_base=${CLEANUP_READ:-https://github.com/PunkUnity/}
main_base=${CLEANUP_MAIN:-https://github.com/Open-Pantheon/}
backup=${CLEANUP_BACKUP:-$HOME/github-backup}
stop() { printf '\nSTOPPED: %s\n' "$*"; exit 1; }
push_base=${CLEANUP_PUSH:-$(git -C "$HOME/hermes-sign" remote -v 2>/dev/null | grep -ioE '[^[:space:]]*punkunity/' | head -n1)}
[[ -n $push_base ]] || stop 'the folder ~/hermes-sign with your GitHub address was not found'
[[ -s $list ]] || stop 'the list of branches is missing'
mkdir -p "$backup" || stop 'the backup folder could not be made'

mapfile -t repos < <(cut -d' ' -f1 "$list" | sort -u)
echo "Step 1 of 3: full backup into $backup"
for r in "${repos[@]}"; do
    b=$backup/$r.git
    echo "  $r"
    [[ -d $b ]] || git init -q --bare "$b" || stop "no backup of $r"
    # Without --prune: a second run keeps what the first one saved.
    git -C "$b" fetch -q --no-tags "$read_base$r.git" '+refs/heads/*:refs/heads/*' ||
        git -C "$b" fetch -q --no-tags "$read_base$r.git" '+refs/heads/*:refs/heads/*' ||
        stop "the backup of $r failed. Nothing of it was deleted"
done
cp "$list" "$backup/branches.txt" || stop 'the list could not be saved'
while read -r r n h; do
    [[ -n $n && $n != main && $n != master && $h =~ ^[0-9a-f]{40}$ ]] || stop 'the list is damaged'
    # Not there: the branch has changed or is gone. Step 2 does not touch it then.
    git -C "$backup/$r.git" cat-file -e "$h^{tree}" 2>/dev/null || continue
    git -C "$backup/$r.git" update-ref "refs/old/$n" "$h" || stop "$r $n could not be saved"
done < "$list"
echo '  Backup complete.'

echo 'Step 2 of 3: delete old branches'
kept=0
for r in "${repos[@]}"; do
    m=$r; [[ $r != hestia-rs ]] || m=hestia
    now=$(git ls-remote --heads "$read_base$r.git") || stop "$r did not answer"
    main=$(git ls-remote "$main_base$m.git" 'refs/pull/*') || stop "$m of Open-Pantheon did not answer"
    # GitHub keeps a "merge" entry for pull requests that are open.
    used=$(awk '$2 ~ /\/head$/ {split($2,a,"/"); h[a[3]]=$1} $2 ~ /\/merge$/ {split($2,a,"/"); o[a[3]]=1}
        END {for (i in o) print h[i]}' <<< "$main")
    args=() count=0
    send() {
        ((count)) || return 0
        git -C "$backup/$r.git" push -q "$push_base$r.git" "${args[@]}" 2>"$backup/last-error.txt" || {
            tail -n 5 "$backup/last-error.txt"; stop "GitHub did not accept a delete in $r. Start the same command again, or send this output"; }
        args=() count=0
    }
    todo=0
    while read -r lr n h; do
        [[ $lr == "$r" ]] || continue
        at=$(awk -v n="refs/heads/$n" '$2 == n {print $1}' <<< "$now")
        [[ -n $at ]] || continue
        if [[ $at != "$h" ]] || ! git -C "$backup/$r.git" rev-parse -q --verify "refs/old/$n" >/dev/null ||
            grep -qx "$h" <<< "$used"; then
            echo "  kept, in use again: $r $n"; ((kept += 1)); continue
        fi
        args+=("--force-with-lease=refs/heads/$n:$h" ":refs/heads/$n"); ((count += 1, todo += 1))
        ((count < 30)) || send
    done < "$list"
    send
    echo "  $r: $todo deleted"
done

echo 'Step 3 of 3: check'
left=0
for r in "${repos[@]}"; do
    now=$(git ls-remote --heads "$read_base$r.git") || stop "$r did not answer"
    while read -r lr n h; do
        [[ $lr == "$r" ]] || continue
        if grep -q "^$h	refs/heads/$n\$" <<< "$now"; then ((left += 1)); fi
    done < "$list"
    echo "  $r: $(grep -c . <<< "$now") branches left"
done
((left <= kept)) || stop "$left old branches are still there. Start the same command again"
printf '\nBackup: %s (%s)\nCLEANUP-DONE\n' "$backup" "$(du -sh "$backup" | cut -f1)"
