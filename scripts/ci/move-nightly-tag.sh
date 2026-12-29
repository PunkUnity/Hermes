#!/usr/bin/env bash
# Point the nightly tag at the commit of this build.
#
# GitHub doesn't let the token of a workflow publish a commit whose workflow
# files differ from those on the default branch. That happens when a workflow
# change is merged while an older commit is still being built. The build of the
# newer commit publishes the nightly then, so this one leaves it alone.
# classify-build-changes.sh makes sure that a newer build does, even for docs.
#
# Writes moved=true or moved=false to GITHUB_OUTPUT.
set -euo pipefail

move_tag() {
    if gh api "repos/${GITHUB_REPOSITORY}/git/ref/tags/nightly" > /dev/null; then
        gh api -X PATCH "repos/${GITHUB_REPOSITORY}/git/refs/tags/nightly" -f sha="$GITHUB_SHA" -F force=true
    else
        gh api -X POST "repos/${GITHUB_REPOSITORY}/git/refs" -f ref=refs/tags/nightly -f sha="$GITHUB_SHA"
    fi
}

for attempt in 1 2 3; do
    if move_tag; then
        echo "moved=true" >> "$GITHUB_OUTPUT"
        exit 0
    fi
    if git fetch --quiet --depth=1 origin main &&
       ! git diff --quiet "$GITHUB_SHA" FETCH_HEAD -- .github/workflows; then
        echo "::notice::A newer commit on main changed the workflows, so its build publishes the nightly instead of this one."
        echo "moved=false" >> "$GITHUB_OUTPUT"
        exit 0
    fi
    if [[ "$attempt" != 3 ]]; then
        sleep "${RETRY_SECONDS:-20}"
    fi
done
echo "::error::Could not move the nightly tag to $GITHUB_SHA."
exit 1
