#!/usr/bin/env bash
# Build an in-place update of the installed Hermes package on Arch/CachyOS.
# Usage: tools/haven/build-arch-update.sh [--install]
# HERMES_SOURCE_DIR selects a different Hermes checkout.
set -euo pipefail

case "${1:-}" in
    ""|--install) ;;
    *) echo "Usage: $0 [--install]" >&2; exit 2 ;;
esac

here=$(cd "$(dirname "$0")" && pwd)
cd "${HERMES_SOURCE_DIR:-$here/../..}"
exec 9>"$(git rev-parse --git-path haven-arch-update.lock)"
flock 9
base=$(<VERSION)
commit=$(git rev-parse HEAD)
stamp=$(date -u +%Y%m%d%H%M%S)
installed=$(pacman -Q hermes-streaming 2>/dev/null || :)
installed_version=${installed#hermes-streaming }
if [[ -n $installed_version ]]; then
    installed_base=${installed_version%%+*}
    installed_base=${installed_base%-*}
    if [[ $(vercmp "$base" "$installed_base") -lt 0 ]]; then
        printf 'Source version %s is older than the installed Hermes %s.\n' "$base" "$installed_version" >&2
        exit 1
    fi
    if [[ $installed_version =~ ^([0-9]+\.[0-9]+\.[0-9]+)\+([0-9]{14})\.local\. && ${BASH_REMATCH[1]} == "$base" ]]; then
        last_stamp=${BASH_REMATCH[2]}
        if (( 10#$stamp <= 10#$last_stamp )); then
            stamp=$((10#$last_stamp + 1))
        fi
    fi
fi
version="$base+$stamp.local.${commit:0:7}"

# Give makepkg a stamped copy. Its start directory stays the source checkout.
recipe=$(mktemp "$PWD/.PKGBUILD.local.XXXXXX")
trap 'rm -f -- "$recipe"' EXIT
sed "s/^pkgver=.*/pkgver=$version/" PKGBUILD > "$recipe"
export BRANCH=local BUILD_VERSION="$version" COMMIT="$commit"
makepkg -sf -p "$recipe"

package=
paths=$(makepkg --packagelist -p "$recipe")
while IFS= read -r path; do
    case "${path##*/}" in
        "hermes-streaming-$version-"*.pkg.tar.*)
            package=$path
            break
            ;;
    esac
done <<< "$paths"
if [[ -z $package || ! -f $package ]]; then
    echo "makepkg did not produce the expected Hermes package." >&2
    exit 1
fi
metadata=$(pacman -Qp "$package")
package_version=${metadata#hermes-streaming }
if [[ $metadata != "hermes-streaming $version-"* ]]; then
    echo "The package metadata does not match this Hermes build." >&2
    exit 1
fi

installed=$(pacman -Q hermes-streaming 2>/dev/null || :)
if [[ -n $installed && $(vercmp "$package_version" "${installed#hermes-streaming }") -le 0 ]]; then
    echo "The built package is not newer than the installed Hermes." >&2
    exit 1
fi
printf 'Package: %s\n' "$package"
if [[ ${1:-} == --install ]]; then
    sudo pacman -U -- "$package"
fi
