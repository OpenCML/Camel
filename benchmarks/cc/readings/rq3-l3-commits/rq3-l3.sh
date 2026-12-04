#!/usr/bin/env bash
# RQ3-L3: how many commits each of the four pipelines asks for, and whether all of them hold.
# Counts only -- no timing anywhere in this script (profile build, shared host, not a quiet window).
set -u
ROOT=/home/zjwei/camel-work/f0800
INST=$ROOT/out/install-Profile-f555a
export CAMEL_HOME=$INST
CAMEL=$INST/bin/camel
PROG=$ROOT/benchmarks/cc/paper-data/training-chain-n4.cml
OUT=/tmp/rq3-l3
rm -rf "$OUT"; mkdir -p "$OUT"
cd "$ROOT" || exit 1   # the program loads benchmarks/artifacts/rq2/*.npy by relative path

echo "META install $INST"
echo "META install_footprint $(grep -m1 footprint "$INST/build-info.json")"
echo "META install_config $(grep -m1 config "$INST/build-info.json")"
echo "META install_revision $(grep -m1 revision "$INST/build-info.json")"
echo "META camel_sha256 $(sha256sum "$CAMEL" | cut -d' ' -f1)"
echo "META program $PROG"
echo "META program_sha256 $(sha256sum "$PROG" | cut -d' ' -f1)"
echo "META load $(cut -d' ' -f1-3 /proc/loadavg)"
echo "META nproc $(nproc)"
echo "META window_start $(date -Is)"

run_case() {
    n=$1; name=$2; shift 2
    for tier in tiered all; do
        tag="p$n-$tier"
        if [ "$tier" = all ]; then
            # shellcheck disable=SC2086
            timeout 900 "$CAMEL" "$PROG" --commit-check all "$@" std::profile commit_check_counts=true std::fvm \
                > "$OUT/$tag.out" 2> "$OUT/$tag.err"
        else
            # shellcheck disable=SC2086
            timeout 900 "$CAMEL" "$PROG" "$@" std::profile commit_check_counts=true std::fvm \
                > "$OUT/$tag.out" 2> "$OUT/$tag.err"
        fi
        rc=$?
        ncount=$(cat "$OUT/$tag.out" "$OUT/$tag.err" 2>/dev/null | grep -c 'commit-check-count')
        echo "RUN p$n tier=$tier rc=$rc counter_lines=$ncount"
        cat "$OUT/$tag.out" "$OUT/$tag.err" 2>/dev/null | grep 'commit-check-count' | sed "s/^/  COUNTER p$n-$tier /"
        if [ $rc -ne 0 ]; then
            cat "$OUT/$tag.out" "$OUT/$tag.err" 2>/dev/null | grep -m1 -E 'error\[' | cut -c1-500 | sed "s/^/  ERROR p$n-$tier /"
        fi
    done
}

echo "=== pipeline 1: std::fvm"
run_case 1 "std::fvm"
echo "=== pipeline 2: std::macro std::fvm"
run_case 2 "std::macro" std::macro
echo "=== pipeline 3: std::macro std::opt std::fvm"
run_case 3 "std::macro std::opt" std::macro std::opt
echo "=== pipeline 4: std::macro jit::compile tiles::compile std::fvm"
run_case 4 "std::macro jit::compile tiles::compile" std::macro jit::compile tiles::compile

echo "META window_end $(date -Is)"
echo "=== program output per case (stdout, first 8 lines)"
for tag in p1-tiered p2-tiered p3-tiered p4-tiered p1-all p2-all p3-all p4-all; do
    echo "OUT $tag: $(head -8 "$OUT/$tag.out" 2>/dev/null | tr '\n' '|' | cut -c1-400)"
done
echo "DONE"
