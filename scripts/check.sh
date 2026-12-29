#!/bin/sh
# Runs every check: the shell scripts are parsed, and linted if
# ShellCheck is installed; every port is verified to be well formed; and
# the tests of scripts/port.sh are run. None of it uses the network or
# the work directory.
#
#   scripts/check.sh [--images]
#
# With --images, or with PORTS_IMAGE_TESTS=1, the image tests are run
# too. They need podman, bubblewrap, and the network, and take minutes.
set -eu

images=${PORTS_IMAGE_TESTS:-0}
case "${1:-}" in
    "") ;;
    --images) images=1 ;;
    *)
        echo "usage: $0 [--images]" >&2
        exit 2
        ;;
esac

cd "$(dirname "$0")/.."
echo "==> files in the index"
scripts/check-tracked.sh

# The scripts of the repository, and the recipe of each port.
scripts=""
for script in scripts/*.sh scripts/lib/*.sh tests/*.sh ports/*/scripts/build.sh; do
    if [ -f "$script" ]; then
        scripts="$scripts $script"
    fi
done
for script in $scripts; do
    case "$(head -n 1 "$script")" in
        "#!/bin/sh") sh -n "$script" ;;
        *) bash -n "$script" ;;
    esac
done
if command -v shellcheck > /dev/null; then
    for script in $scripts; do
        case "$script" in
            # A file that another sources uses that one's variables and
            # sets variables for it, which ShellCheck cannot see.
            scripts/lib/* | tests/lib.sh | tests/test-* | tests/images-*) shellcheck --exclude=SC2034,SC2154 "$script" ;;
            *) shellcheck "$script" ;;
        esac
    done
else
    echo "shellcheck is not installed: the scripts were parsed, not linted" >&2
fi

scripts/port.sh check
tests/run.sh
if [ "$images" = 1 ]; then
    tests/run.sh --images
    echo "All checks passed."
else
    echo "All checks passed. The image tests were skipped: they need podman and the network; run scripts/check.sh --images."
fi
