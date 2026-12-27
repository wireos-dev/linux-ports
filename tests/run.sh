#!/bin/bash
# Runs the tests of scripts/port.sh: every function test_* of every
# tests/test-*.sh, or those whose names contain PATTERN.
#
#   tests/run.sh [--images] [PATTERN]
#
# Each test runs in a shell and a directory of its own, with git
# repositories made there as upstreams: nothing uses the network, the
# ports of this repository, or its work directory.
#
# With --images it runs the image tests instead: every function
# images_* of every tests/images-*.sh. They build images with podman,
# fetch packages and the source of st from the network, start programs
# with bubblewrap, and take minutes.
set -u

prefix=test_
if [ "${1:-}" = --images ]; then
    prefix=images_
    shift
fi
# Where podman keeps its images: a test has a home of its own.
# shellcheck disable=SC2034 # The image tests use it.
real_home=$HOME

tests=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=/dev/null
. "$tests/lib.sh"
for file in "$tests"/test-*.sh "$tests"/images-*.sh; do
    # shellcheck source=/dev/null
    . "$file"
done

scratch=$(mktemp -d "${TMPDIR:-/tmp}/linux-ports-tests.XXXXXX")
trap 'rm -rf "$scratch"' EXIT

passed=0
failed=0
for name in $(declare -F | cut -d' ' -f3 | grep "^$prefix" | grep -- "${1:-}"); do
    (
        set -e
        start_case "$scratch/$name"
        "$name"
    ) > "$scratch/$name.log" 2>&1
    status=$?
    if [ $status = 0 ]; then
        passed=$((passed + 1))
    else
        failed=$((failed + 1))
        echo "FAILED: $name"
        sed 's/^/    /' "$scratch/$name.log"
    fi
done
echo "$passed test(s) passed, $failed failed."
[ "$failed" = 0 ] && [ "$passed" != 0 ]
