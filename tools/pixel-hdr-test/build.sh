#!/usr/bin/env bash
set -euo pipefail

host_repo=$(git -C "$(dirname -- "$0")" rev-parse --show-toplevel)
build_dir="${HERMES_PIXEL_BUILD_DIR:-$HOME/hermes-hdr10-pixel-build}"
mkdir -p "$build_dir"
build_dir=$(cd "$build_dir" && pwd)
packages="$build_dir/packages"

action=${1:-build}
case "$action" in
    install)
        shopt -s nullglob
        driver_packages=("$packages"/hermes-kms-dkms-git-*.pkg.tar.zst)
        host_packages=("$packages"/hermes-streaming-0*.pkg.tar.zst)
        if (( ${#driver_packages[@]} != 1 || ${#host_packages[@]} != 1 )); then
            printf 'Expected one driver package and one Hermes package in %s\n' "$packages" >&2
            exit 1
        fi
        if [[ ! -r "/usr/lib/modules/$(uname -r)/build/Makefile" ]]; then
            printf 'Install the headers for the running kernel %s before installing the DKMS package.\n' "$(uname -r)" >&2
            exit 1
        fi
        sudo pacman -U "${driver_packages[0]}" "${host_packages[0]}"
        printf '\nReboot Haven to load the new driver before testing.\n'
        exit
        ;;
    verify)
        systemctl --user is-active hermes.service
        expected=$(git -C "$host_repo" rev-parse HEAD)
        running=$(journalctl --user -b -u hermes.service --grep 'Hermes version:' -n 1 -o cat)
        printf '%s\n' "$running"
        if [[ "$running" != *"$expected"* ]]; then
            printf 'Expected the running Hermes build to be %s.\n' "$expected" >&2
            exit 1
        fi

        driver=$(pacman -Q hermes-kms-dkms-git)
        printf '%s\n' "$driver"
        if [[ "$driver" != *.g9b4ad47* ]]; then
            printf 'Expected the HDR10 driver package from 9b4ad47.\n' >&2
            exit 1
        fi
        params=/sys/module/hermes_kms/parameters
        hdr=$(cat "$params/hdr_enable")
        depth=$(cat "$params/color_depth")
        printf 'Loaded driver hdr_enable=%s color_depth=%s\n' "$hdr" "$depth"
        if [[ "$hdr" != Y || ( "$depth" != 0 && "$depth" != 10 ) ]]; then
            printf 'The loaded driver needs HDR enabled and automatic or ten-bit depth for this test.\n' >&2
            exit 1
        fi
        exit
        ;;
    build|prepare|apk|apk-tv) ;;
    *)
        printf 'Usage: %s [prepare|build|apk|apk-tv|install|verify]\n' "$0" >&2
        exit 2
        ;;
esac

checkout() {
    local repo=$1 branch=$2 commit=$3 target=$4 actual
    if [[ ! -e "$target" ]]; then
        git clone --depth 1 --single-branch --branch "$branch" "https://github.com/PunkUnity/$repo.git" "$target"
    fi
    actual=$(git -C "$target" rev-parse HEAD)
    if [[ "$actual" != "$commit" ]]; then
        printf '%s is at %s. This test expects %s.\n' "$target" "$actual" "$commit" >&2
        exit 1
    fi
    printf '%s %s\n' "$repo" "$actual"
}

driver_repo="$build_dir/Hermes-KMS"
client_repo="$build_dir/hestia-rs"
checkout Hermes-KMS try/pixel-hdr10-package d85a4cd1157d39eab077ab637b00940976daa83a "$driver_repo"
checkout hestia-rs try/pixel-hdr10-apk-source 261d87eab9c5c58a43cb1b45959e6af7614d70ec "$client_repo"
printf 'Hermes %s\n' "$(git -C "$host_repo" rev-parse HEAD)"

if [[ "$action" == prepare ]]; then
    exit
fi

mkdir -p "$packages" "$build_dir/logs"
if [[ "$action" == build ]]; then
    printf '\nBuilding the Hermes-KMS package\n'
    (
        cd "$driver_repo"
        PKGDEST="$packages" makepkg -sf --noconfirm
    ) 2>&1 | tee "$build_dir/logs/hermes-kms.log"

    printf '\nBuilding Hermes with the Vivid dashboard\n'
    (
        cd "$host_repo"
        PKGDEST="$packages" BRANCH=local COMMIT="$(git rev-parse HEAD)" makepkg -sf --noconfirm
    ) 2>&1 | tee "$build_dir/logs/hermes.log"
fi

test_signing_file=${HESTIA_TEST_KEYSTORE:-}
if [[ -z "$test_signing_file" ]]; then
    for old_checkout in "$HOME/hestia-rs" "$HOME"/hestia-rs-*; do
        candidate="$old_checkout/tools/test-apk/test.keystore"
        if [[ -r "$candidate" && "$(git hash-object "$candidate")" == b945e6c1d18fe7dd4e99738e7e1172c5648b51af ]]; then
            test_signing_file="$candidate"
            break
        fi
    done
fi
if [[ ! -r "$test_signing_file" ]]; then
    printf 'Set HESTIA_TEST_KEYSTORE to the previous local test signing file and rerun this script with apk.\n' >&2
    exit 1
fi

abi=arm64-v8a
if [[ "$action" == apk-tv ]]; then
    abi=armeabi-v7a
fi
printf '\nBuilding Hestia RS (test) for %s\n' "$abi"
(
    cd "$client_repo"
    HESTIA_TEST_VARIANT=test HESTIA_TEST_ABI="$abi" HESTIA_TEST_KEYSTORE="$test_signing_file" \
        JAVA_HOME="${JAVA_HOME_FOR_PIXEL_BUILD:-/usr/lib/jvm/java-17-openjdk}" \
        ANDROID_HOME="${ANDROID_HOME:-$HOME/Android/Sdk}" \
        tools/test-apk/build.sh "$build_dir/apks"
) 2>&1 | tee "$build_dir/logs/hestia-rs-$abi.log"
