#!/bin/bash
# Runs one probe program on std::nvm and on std::fvm, printing at most N lines of each run (default 40).
# usage: run.sh <probe>.cml [N]     with the camel to test first on PATH
here=$(cd "$(dirname "$0")" && pwd)
f=$here/$1
for v in nvm fvm; do
    echo "== $v"
    timeout 240 camel "$f" "std::$v" 2>&1 | head -"${2:-40}"
    echo "exit=${PIPESTATUS[0]}"
done
