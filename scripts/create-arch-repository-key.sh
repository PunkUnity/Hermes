#!/usr/bin/env bash
# Create the key that signs the Arch package repository. Run once, by a
# maintainer, on a computer they trust:
#
#   scripts/create-arch-repository-key.sh <new private directory>
#
# It writes the private parts to that directory, and the public key and its
# fingerprint into this checkout. See docs/versioning.md.
set -euo pipefail

die() { echo "create-arch-repository-key: $*" >&2; exit 1; }

[ "$#" = 1 ] || die "usage: create-arch-repository-key.sh <new private directory>"
repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
public_key="$repo_dir/packaging/linux/arch/hermes-packages.asc"
installer="$repo_dir/scripts/install.sh"
[ ! -e "$public_key" ] || die "there is a key already: $public_key"
grep -qx 'ARCH_REPO_KEY=""' "$installer" || die "scripts/install.sh already names a key"
umask 077
mkdir -- "$1" || die "the private directory must not exist yet"
private="$(cd "$1" && pwd)"
case "$private/" in
  "$repo_dir"/*)
    rmdir -- "$private"
    die "keep the private directory outside the repository" ;;
esac

GNUPGHOME=$(mktemp -d)
export GNUPGHOME
trap 'gpgconf --kill gpg-agent 2>/dev/null || true; rm -rf -- "$GNUPGHOME"' EXIT

# The primary key only certifies and stays offline. GitHub gets the signing
# subkey, which the primary key can revoke and replace.
gpg --batch --quiet --passphrase '' --quick-generate-key 'Hermes package signing' ed25519 cert never
key=$(gpg --batch --with-colons --list-secret-keys | awk -F: '$1 == "fpr" { print $10; exit }')
gpg --batch --quiet --passphrase '' --quick-add-key "$key" ed25519 sign never
gpg --batch --armor --export-secret-keys "$key" > "$private/primary-key-keep-offline.asc"
gpg --batch --armor --export-secret-subkeys "$key" > "$private/ARCH_REPO_SIGNING_KEY.asc"
cp -- "$GNUPGHOME/openpgp-revocs.d/$key.rev" "$private/revocation-certificate.asc"

mkdir -p "$(dirname "$public_key")"
gpg --batch --armor --export "$key" > "$public_key"
chmod 644 "$public_key"
sed -i "s/^ARCH_REPO_KEY=\"\"\$/ARCH_REPO_KEY=\"$key\"/" "$installer"

cat <<EOF
Created key $key.

1. In the Hermes repository on GitHub, open Settings, Rules. Make sure that
   only release maintainers can push to main and create or change v* tags:
   whoever can do that can use the signing key.
2. Open Settings, Environments. Create "arch-repository", and under
   "Deployment branches and tags" allow only the branch main and the tags v*.
3. Add an environment secret named ARCH_REPO_SIGNING_KEY there, with the whole
   content of $private/ARCH_REPO_SIGNING_KEY.asc
4. Move primary-key-keep-offline.asc and revocation-certificate.asc somewhere
   safe and offline, then delete $private.
5. Commit packaging/linux/arch/hermes-packages.asc and scripts/install.sh.
EOF
