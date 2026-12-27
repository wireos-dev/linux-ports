#!/bin/sh
# Runs every check: the shell scripts are parsed, and linted if
# ShellCheck is installed; every port is verified to be well formed; and
# the tests of scripts/port.sh are run. None of it uses the network or
# the work directory.
set -eu

cd "$(dirname "$0")/.."

# The scripts of the repository, and the recipe of each port.
scripts=""
for script in scripts/*.sh scripts/lib/*.sh tests/*.sh ./*/scripts/build.sh; do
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
            scripts/lib/* | tests/lib.sh | tests/test-*) shellcheck --exclude=SC2034,SC2154 "$script" ;;
            *) shellcheck "$script" ;;
        esac
    done
else
    echo "shellcheck is not installed: the scripts were parsed, not linted" >&2
fi

scripts/port.sh check
tests/run.sh
echo "All checks passed."
