#!/usr/bin/env bash
# Sign the Arch packages and write the pacman repository database for them.
#
#   ARCH_REPO_SIGNING_KEY=... scripts/arch-repository.sh <name> <package dir> <output dir>
#
# The packages themselves are not copied: a GitHub release already carries
# them, and pacman downloads them, their signatures and the database from that
# same release. <output dir>/signatures belongs there before
# <output dir>/database, which makes the new packages visible.
#
# See docs/versioning.md, "The Arch package repository".
set -euo pipefail

die() { echo "arch-repository: $*" >&2; exit 1; }

[ "$#" = 3 ] || die "usage: arch-repository.sh <name> <package dir> <output dir>"
name=$1 packages=$2 output=$3
[[ "$name" =~ ^[a-z][a-z-]*$ ]] || die "not a repository name: $name"
[ -n "${ARCH_REPO_SIGNING_KEY:-}" ] || die "ARCH_REPO_SIGNING_KEY is empty"
public_key="${ARCH_REPO_PUBLIC_KEY:-$(dirname "${BASH_SOURCE[0]}")/../packaging/linux/arch/hermes-packages.asc}"
[ -s "$public_key" ] || die "$public_key is missing; create the key with scripts/create-arch-repository-key.sh"

shopt -s nullglob
files=("$packages"/hermes-streaming-*.pkg.tar.zst)
[ "${#files[@]}" -gt 0 ] || die "no packages in $packages"
[ ! -e "$output" ] || die "$output already exists"

GNUPGHOME=$(mktemp -d)
export GNUPGHOME
work=$(mktemp -d)
cleanup() {
  gpgconf --kill gpg-agent 2>/dev/null || true
  rm -rf -- "$GNUPGHOME" "$work"
}
trap cleanup EXIT

gpg --batch --quiet --import <<< "$ARCH_REPO_SIGNING_KEY" || die "cannot import ARCH_REPO_SIGNING_KEY"
unset ARCH_REPO_SIGNING_KEY
primary() { awk -F: '$1 == "fpr" { print $10; exit }'; }
key=$(gpg --batch --with-colons --list-secret-keys | primary)
published=$(gpg --batch --with-colons --show-keys "$public_key" | primary)
[ -n "$key" ] && [ "$key" = "$published" ] ||
  die "ARCH_REPO_SIGNING_KEY does not belong to the published key $published"

mkdir -p "$output/signatures" "$output/database"
for file in "${files[@]}"; do
  signature="$output/signatures/${file##*/}.sig"
  gpg --batch --quiet --local-user "$key" --detach-sign --no-armor --output "$signature" "$file"
  # repo-add wants the package and its signature side by side.
  cp -- "$file" "$signature" "$work/"
done
(cd "$work" && repo-add --quiet --sign --key "$key" "$name.db.tar.gz" hermes-streaming-*.pkg.tar.zst)

# repo-add leaves links, which a release cannot hold: store the files they name.
for kind in db files; do
  cp -L -- "$work/$name.$kind" "$output/database/$name.$kind"
  cp -L -- "$work/$name.$kind.sig" "$output/database/$name.$kind.sig"
done

# What pacman will check on every user's computer, against the published key.
rm -rf -- "$work/check"
mkdir -m 700 "$work/check"
gpg --batch --quiet --homedir "$work/check" --import "$public_key"
# gpg --verify also succeeds for a revoked key, which pacman refuses.
verify() {
  gpg --batch --quiet --homedir "$work/check" --trust-model always --status-fd 1 --verify "$1" "$2" 2>/dev/null |
    grep '^\[GNUPG:\] GOODSIG ' >/dev/null || die "pacman would refuse ${2##*/}: its signing key is revoked or expired"
}
for file in "${files[@]}"; do
  verify "$output/signatures/${file##*/}.sig" "$file"
done
for kind in db files; do
  verify "$output/database/$name.$kind.sig" "$output/database/$name.$kind"
done
GNUPGHOME="$work/check" gpgconf --kill gpg-agent 2>/dev/null || true
echo "Repository $name: ${#files[@]} package(s), signed by $key"
