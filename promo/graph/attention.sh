#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The graph and the output of attention.cml, from one build: attention.sh <camel> <out dir>.
set -u
camel=$1
out=$2
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
: > "$out/exits.txt"
step() {
    local name=$1
    shift
    timeout 60 "$camel" "$here/attention.cml" "$@" > "$out/$name.out" 2> "$out/$name.err"
    echo "$name rc=$? :: $*" >> "$out/exits.txt"
}
step dot std::gir std::nop &
step json std::jgir canonical=true std::nop &
step json-opt std::macro std::opt std::jgir canonical=true std::nop &
step value std::nvm &
wait
cat "$out/exits.txt"
