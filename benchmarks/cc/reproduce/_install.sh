#!/bin/bash
# Shared by the scripts in this directory: which build a reproduction reads, and how it is called.
#
#   resolve_install <dir from --build, may be empty>
#
# Sets CAMEL_EXE (the executable as this shell sees it), CAMEL_ROOT (the install root: the directory
# holding bin/, libs/, stdlib/) and CAMEL_EXE_FOR_CHILD (the same executable as a *child process* must
# spell it), from `--build <dir>` first and `CAMEL_HOME` second. A reproduction that cannot find a build
# says how to make one and stops; it never silently measures whatever binary happens to be on PATH.
#
# Sourced, not run: `set -u` is already in effect in the scripts that source it.
resolve_install() {
    dir=${1:-}
    if [ -z "$dir" ]; then dir=${CAMEL_HOME:-}; fi
    if [ -z "$dir" ]; then
        echo "reproduce: no build named: pass --build <install> (the directory holding bin/ and libs/)," >&2
        echo "reproduce: or set CAMEL_HOME. To make one: node scripts/build.js   (or npm run build)" >&2
        return 2
    fi
    for exe in "$dir/bin/camel.exe" "$dir/bin/camel" "$dir/camel.exe" "$dir/camel"; do
        if [ -f "$exe" ]; then
            CAMEL_EXE=$(cd "$(dirname "$exe")" && pwd)/$(basename "$exe")
            CAMEL_ROOT=$(cd "$(dirname "$exe")/.." && pwd)
            CAMEL_EXE_FOR_CHILD=$CAMEL_EXE
            to_native() { printf '%s' "$1"; }
            # A Windows executable run through WSL interop cannot open `/mnt/c/...`: the path has to be
            # the form Windows uses. The readers that take the binary as an argument (the node and python
            # drivers) get that form; a direct run goes through `camel_cmd` below.
            case $CAMEL_EXE in
            *.exe)
                if [ "$(uname -s 2>/dev/null || echo Windows)" != "Windows" ] && command -v wslpath >/dev/null 2>&1; then
                    CAMEL_EXE_FOR_CHILD=$(wslpath -w "$CAMEL_EXE")
                    to_native() { wslpath -w "$1"; }
                fi
                ;;
            esac
            return 0
        fi
    done
    echo "reproduce: $dir holds no bin/camel (or bin/camel.exe); that is not an install" >&2
    return 2
}

# The repository root, from a script's own path (`<root>/benchmarks/cc/reproduce/x.sh`).
reproduce_root() {
    (cd "$(dirname "$1")/../../.." && pwd)
}

# Runs the install's camel with absolute path arguments spelled the way that executable can open them.
camel_cmd() {
    argv=()
    for a in "$@"; do
        case $a in
        /*) a=$(to_native "$a") ;;
        esac
        argv+=("$a")
    done
    "$CAMEL_EXE" "${argv[@]}"
}