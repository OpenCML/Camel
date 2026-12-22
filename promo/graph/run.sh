#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Every output the film "The program is the graph" shows, from one build: run.sh <camel> <out dir>.
# A step that fails is recorded with its exit code and the rest still run.

set -u
camel=$1
out=$2
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
: > "$out/exits.txt"

step() {
    local name=$1
    shift
    timeout 60 "$@" > "$out/$name.out" 2> "$out/$name.err"
    echo "$name rc=$? :: $*" >> "$out/exits.txt"
}

"$camel" --version > "$out/version.txt" 2>&1
step graph-source "$camel" "$here/loss.cml" std::gir std::nop
step graph-grad "$camel" "$here/loss.cml" std::macro std::gir std::nop
step graph-opt "$camel" "$here/loss.cml" std::macro std::opt std::gir std::nop
step json-source "$camel" "$here/loss.cml" std::jgir canonical=true std::nop
step json-grad "$camel" "$here/loss.cml" std::macro std::jgir canonical=true std::nop
step json-opt "$camel" "$here/loss.cml" std::macro std::opt std::jgir canonical=true std::nop
step source-grad "$camel" "$here/loss.cml" std::macro std::cml std::nop
step source-opt "$camel" "$here/loss.cml" std::macro std::opt std::cml std::nop
for backend in nvm fvm jit; do
    step "value-$backend" "$camel" "$here/loss.cml" std::macro std::opt "std::$backend"
    step "fit-$backend" "$camel" "$here/fit.cml" std::macro std::opt "std::$backend"
done
if python3 -c 'import torch' 2> /dev/null; then
    step torch env TORCH_LOGS=graph_breaks python3 "$here/huber.py"
else
    echo "torch not installed here" >> "$out/exits.txt"
fi
cat "$out/exits.txt"
