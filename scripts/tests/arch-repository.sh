#!/usr/bin/env bash
# Create a throwaway key, publish two builds of a tiny package through a local
# web server, and let the real pacman install, update and refuse them.
# Needs root (or fakeroot), pacman, gnupg and python3. Changes nothing outside
# its temporary directory.
set -euo pipefail

repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
work="$(mktemp -d)"
server_pid=""
published=0
cleanup() {
  [ -z "$server_pid" ] || kill "$server_pid" 2>/dev/null || true
  gpgconf --homedir "$work/keyring" --kill gpg-agent 2>/dev/null || true
  rm -rf -- "$work"
}
trap cleanup EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

# A copy of the checkout: creating a key writes to it.
mkdir -p "$work/checkout/scripts" "$work/checkout/packaging/linux"
cp "$repo_dir"/scripts/{arch-repository,create-arch-repository-key,install}.sh "$work/checkout/scripts/"
sed -i 's/^ARCH_REPO_KEY=.*/ARCH_REPO_KEY=""/' "$work/checkout/scripts/install.sh"
"$work/checkout/scripts/create-arch-repository-key.sh" "$work/private" >/dev/null
public_key="$work/checkout/packaging/linux/arch/hermes-packages.asc"
key=$(sed -n 's/^ARCH_REPO_KEY="\([0-9A-F]\{40\}\)"$/\1/p' "$work/checkout/scripts/install.sh")
[ -n "$key" ] || fail "the installer did not get the fingerprint"
[ "$(stat -c %a "$work/private/ARCH_REPO_SIGNING_KEY.asc")" = 600 ] || fail "the signing key is readable by others"
! grep -q PRIVATE "$public_key" || fail "the public key file holds a private key"
# GitHub must not get the primary key: gpg marks a missing one with "#".
mkdir -m 700 "$work/secret"
gpg --batch --quiet --homedir "$work/secret" --import "$work/private/ARCH_REPO_SIGNING_KEY.asc"
gpg --batch --homedir "$work/secret" --list-secret-keys | grep -q '^sec#' || fail "the CI key contains the primary key"
gpgconf --homedir "$work/secret" --kill gpg-agent

make_package() { # version, output directory
  local tree="$work/tree"
  rm -rf -- "$tree"
  mkdir -p "$tree/usr/share/hermes-test" "$2"
  echo "$1" > "$tree/usr/share/hermes-test/version"
  printf 'pkgname = hermes-streaming\npkgbase = hermes-streaming\npkgver = %s\npkgdesc = test\nurl = https://example.invalid\nbuilddate = 1\npackager = test\nsize = 1\narch = x86_64\nlicense = GPL\n' "$1" > "$tree/.PKGINFO"
  bsdtar -C "$tree" --zstd -cf "$2/hermes-streaming-$1-x86_64.pkg.tar.zst" .PKGINFO usr
}
publish() { # package directory
  rm -rf -- "$work/out" "$work/www"
  mkdir "$work/www"
  ARCH_REPO_SIGNING_KEY="$(< "$work/private/ARCH_REPO_SIGNING_KEY.asc")" \
    "$work/checkout/scripts/arch-repository.sh" hermes-nightly "$1" "$work/out" >/dev/null
  cp "$1"/* "$work/out"/*/* "$work/www/"
  # pacman asks for a database newer than its own, to the second.
  published=$((published + 1))
  touch -d "@$((1800000000 + published))" "$work/www"/*
  [ -z "$(find "$work/out" -type l)" ] || fail "the repository contains links"
}

mkdir -m 700 "$work/keyring"
gpg --batch --quiet --homedir "$work/keyring" --import "$public_key"
echo "$key:6:" | gpg --batch --quiet --homedir "$work/keyring" --import-ownertrust
port=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1])')
mkdir -p "$work/root/var/lib/pacman" "$work/cache" "$work/www"
cat > "$work/pacman.conf" <<EOF
[options]
Architecture = x86_64
[hermes-nightly]
SigLevel = Required
Server = http://127.0.0.1:$port/www
EOF
python3 -m http.server --bind 127.0.0.1 --directory "$work" "$port" >/dev/null 2>&1 &
server_pid=$!
for _ in {1..50}; do (: < "/dev/tcp/127.0.0.1/$port") 2>/dev/null && break; sleep 0.1; done
pac() {
  pacman --noconfirm --config "$work/pacman.conf" --root "$work/root" --dbpath "$work/root/var/lib/pacman" \
    --cachedir "$work/cache" --gpgdir "$work/keyring" --logfile "$work/pacman.log" --hookdir "$work/hooks" "$@"
}
installed() { pac -Q hermes-streaming | cut -d ' ' -f 2; }

# From a build named the old way, whose hash sorts high.
old=0.8.1+9999999-1 first=0.8.1+20261224105536.3220e5b-1 second=0.8.1+20261225090000.0a1b2c3-1
make_package "$old" "$work/old"
pac -U "$work/old"/*.zst >/dev/null
make_package "$first" "$work/first"
publish "$work/first"
pac -Syu >/dev/null
[ "$(installed)" = "$first" ] || fail "pacman -Syu did not replace the old-style version"

make_package "$second" "$work/second"
publish "$work/second"
pac -Syu >/dev/null
[ "$(installed)" = "$second" ] || fail "pacman -Syu did not install the newer nightly"

# A changed package, a changed database and a missing signature are refused.
third=0.8.1+20261226090000.1111111-1
make_package "$third" "$work/third"
for attack in package database unsigned; do
  publish "$work/third"
  rm -rf -- "$work/cache" && mkdir "$work/cache"
  case "$attack" in
    # The same size: pacman already refuses a longer file.
    package) printf changed | dd bs=1 seek=60 conv=notrunc status=none of="$work/www/hermes-streaming-$third-x86_64.pkg.tar.zst" ;;
    database) cp "$work/www/hermes-nightly.files" "$work/www/hermes-nightly.db" ;;
    unsigned) rm "$work/www/hermes-nightly.db.sig" ;;
  esac
  rm -rf -- "$work/root/var/lib/pacman/sync"
  if pac -Syu >"$work/log" 2>&1; then fail "pacman accepted an attack: $attack"; fi
  grep -Eq 'invalid|corrupted|missing required signature|404' "$work/log" || { cat "$work/log" >&2; fail "$attack failed for another reason"; }
  [ "$(installed)" = "$second" ] || fail "attack installed a package: $attack"
done

refused_because() { # reason, for a signing key that must not be used
  if ARCH_REPO_SIGNING_KEY="$(< "$work/private/ARCH_REPO_SIGNING_KEY.asc")" \
    "$work/checkout/scripts/arch-repository.sh" hermes-nightly "$work/third" "$work/refused" >"$work/log" 2>&1; then
    fail "signed although: $1"
  fi
  grep -q "$1" "$work/log" || { cat "$work/log" >&2; fail "refused for another reason than: $1"; }
  rm -rf -- "$work/refused"
}

# The subkey was revoked, but the secret still holds it.
mkdir -m 700 "$work/revoke"
gpg --batch --quiet --homedir "$work/revoke" --import "$work/private/primary-key-keep-offline.asc"
printf 'key 1\nrevkey\ny\n0\n\ny\nsave\n' |
  gpg --quiet --no-tty --homedir "$work/revoke" --command-fd 0 --edit-key "$key" >/dev/null 2>&1
gpg --batch --armor --homedir "$work/revoke" --export "$key" > "$public_key"
gpgconf --homedir "$work/revoke" --kill gpg-agent
refused_because "revoked or expired"

# A signing key that is not the published one must not sign a release.
rm "$public_key"
sed -i 's/^ARCH_REPO_KEY=.*/ARCH_REPO_KEY=""/' "$work/checkout/scripts/install.sh"
"$work/checkout/scripts/create-arch-repository-key.sh" "$work/other" >/dev/null
refused_because "does not belong to the published key"

echo "Arch repository test passed."
