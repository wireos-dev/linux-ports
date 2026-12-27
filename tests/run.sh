#!/bin/bash
# Runs the tests of scripts/port.sh: every function test_* of every
# tests/test-*.sh, or those whose names contain $1.
#
#   tests/run.sh [PATTERN]
#
# Each test runs in a shell and a directory of its own, with git
# repositories made there as upstreams: nothing uses the network, the
# ports of this repository, or its work directory.
set -u

tests=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=/dev/null
. "$tests/lib.sh"
for file in "$tests"/test-*.sh; do
    # shellcheck source=/dev/null
    . "$file"
done

scratch=$(mktemp -d "${TMPDIR:-/tmp}/linux-ports-tests.XXXXXX")
trap 'rm -rf "$scratch"' EXIT

passed=0
failed=0
for name in $(declare -F | cut -d' ' -f3 | grep '^test_' | grep -- "${1:-}"); do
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
