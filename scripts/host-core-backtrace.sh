#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# The stack of a process that crashed, printed where the crash happened.
#
# A binary that dies on SIGSEGV or SIGABRT leaves a core and an exit status of 128+n, and nothing
# else: the reader of a remote run sees `exit=139` and no frame. This script is run on the host
# right after such a run, finds the core the host's kernel wrote for it, prints one backtrace with
# gdb to stdout, and removes the core it read. The core is never copied anywhere.
#
#   host-core-backtrace.sh <exe> <started-epoch-seconds> [<cwd>] [<pid>]
#
# <exe> is the binary that crashed. <started-epoch-seconds> bounds the search: only a core written
# after it is this run's. <cwd> is the crashed process's working directory, which a relative
# `core_pattern` is resolved against (default: the current directory). <pid> narrows the match
# when the pattern carries `%p`.
#
# How the core is found follows `/proc/sys/kernel/core_pattern`, read now and not assumed:
#   * a file pattern: the directory part and the name, with each `%x` replaced by a glob;
#   * a pipe to systemd-coredump: `coredumpctl` is asked for the newest dump of <exe>;
#   * any other pipe (apport, a site handler): said, because its dump is not a file this can read.
#
# It never fails the caller: every outcome is one or more lines on stdout and exit 0. gdb and
# coredumpctl are bounded by `timeout`, so a debugger that hangs on a huge core cannot hold a run.
set -u

exe="${1:-}"
since="${2:-0}"
cwd="${3:-.}"
pid="${4:-}"
limit="${CAMEL_BACKTRACE_LIMIT_SECONDS:-60}"
tag='[crash backtrace]'

if [ -z "$exe" ]; then
    echo "$tag no binary was named, so there is no core to read"
    exit 0
fi
if ! command -v gdb >/dev/null 2>&1; then
    echo "$tag gdb is not installed on this host: no backtrace for $exe"
    exit 0
fi
exe_path=$(command -v -- "$exe" 2>/dev/null || true)
[ -n "$exe_path" ] || exe_path="$exe"

pattern=$(cat /proc/sys/kernel/core_pattern 2>/dev/null || true)
if [ -z "$pattern" ]; then
    echo "$tag /proc/sys/kernel/core_pattern is unreadable: no backtrace for $exe"
    exit 0
fi

case "$pattern" in
    '|'*)
        if command -v coredumpctl >/dev/null 2>&1 && case "$pattern" in *systemd-coredump*) true ;; *) false ;; esac; then
            echo "$tag core_pattern pipes to systemd-coredump; reading the newest dump of $exe_path"
            timeout -k 5 "$limit" coredumpctl debug --debugger=gdb --debugger-arguments='-batch -ex bt' \
                --since "@$since" "$exe_path" 2>&1 </dev/null | grep -v '^$' | head -200
        else
            echo "$tag core_pattern pipes to a handler this tool cannot read ($pattern): no backtrace for $exe_path"
        fi
        exit 0
        ;;
esac

# A file pattern. Directory: the pattern's own when it has one, else the process's cwd. Name: the
# pattern's last component with every `%x` made a glob (a `%p` is the pid when it is known).
dir=$(dirname -- "$pattern")
name=$(basename -- "$pattern")
case "$pattern" in
    */*) ;;
    *) dir="$cwd" ;;
esac
if [ -n "$pid" ]; then
    name=${name//%p/$pid}
fi
glob=$(printf '%s' "$name" | sed 's/%[a-zA-Z%]/*/g')

core=''
if [ -d "$dir" ]; then
    core=$(find "$dir" -maxdepth 1 -type f -name "$glob" -newermt "@$since" -printf '%T@ %p\n' 2>/dev/null \
        | sort -rn | head -1 | cut -d' ' -f2-)
fi
if [ -z "$core" ]; then
    echo "$tag no core file matching $glob in $dir was written since this run started (core_pattern: $pattern); the process may have run with a core limit of 0"
    exit 0
fi

echo "$tag $exe_path, core $core"
timeout -k 5 "$limit" gdb -batch -ex bt "$exe_path" "$core" 2>&1 </dev/null | grep -v '^\[New LWP\|^\[Thread debugging\|^Using host libthread_db' | head -200
rc=${PIPESTATUS[0]}
if [ "$rc" -eq 124 ] || [ "$rc" -eq 137 ]; then
    echo "$tag gdb did not finish within $limit s; the backtrace above is what it printed"
fi
rm -f -- "$core"
exit 0
