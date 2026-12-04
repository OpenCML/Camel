#!/bin/bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# Run the CPU and two CUDA MNIST arms and the CUDA HotSpot control.
#
#   bash benchmarks/cc/reproduce/09-gpu-arms.sh [--build <install>] [--out <directory>]
#                                              [--device <ordinal>] [--steps <n>] [--batch <n>]
#
# Use a profile install (`npm run profile`) built with CUDA support. If the toolkit is not detected,
# set CUDAToolkit_ROOT to the CUDA Toolkit directory before building. The run needs a visible NVIDIA
# GPU, a compatible driver and the NVRTC runtime, Node.js, and Python 3.11+ with NumPy and psutil.
# Run on an idle GPU for timing. Inputs are generated locally (allow 1 GiB of temporary disk space).
# Verified on a GeForce RTX 4060 Ti (16 GiB): driver 630.20 (whose UMD reports CUDA 13.4), CUDA Toolkit and NVRTC 12.6 (nvcc V12.6.85).
# The defaults are CUDA ordinal 0, 200 MNIST steps and batch size 128; use --steps 1 for a smoke run.
#
# The output directory must be new (default: tmp/reproduce/gpu-arms). The script prints results.csv
# after validation. The output also includes manifest.json, raw logs, profiles and output comparisons.
# A missing CUDA device produces a SKIP line and exits 0. Other benchmark failures exit nonzero.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
out="$root/tmp/reproduce/gpu-arms"
driver_args=()
while [ $# -gt 0 ]; do
    case $1 in
    --build|--out|--device|--steps|--batch)
        [ $# -ge 2 ] && [[ $2 != --* ]] || { echo "09-gpu-arms: $1 requires a value" >&2; exit 2; }
        case $1 in
        --build) build=$2 ;;
        --out) out=$2 ;;
        *) driver_args+=("$1" "$2") ;;
        esac
        shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --out=*) out=${1#--out=}; shift ;;
    --device=*|--steps=*|--batch=*) driver_args+=("$1"); shift ;;
    -h|--help) sed -n '5,19p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "09-gpu-arms: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "${build:-${CAMEL_HOME:-$root/out/latest}}"
export CAMEL_HOME
CAMEL_HOME=$(to_native "$CAMEL_ROOT")
gpu_info=$(camel_cmd --gpu-info)
probe_status=0
node -e '
    const gpu = JSON.parse(process.argv[1]);
    if (gpu.status === "available" && gpu.device_count > 0) process.exit(0);
    if (gpu.status === "not_built" || (gpu.status === "unavailable" &&
        (gpu.device_count === 0 || /^cannot load (libcuda\.so\.1|nvcuda\.dll);/.test(gpu.reason)))) {
        console.log(`09-gpu-arms: SKIP (CUDA unavailable: ${gpu.reason})`);
        process.exit(77);
    }
    console.error(`09-gpu-arms: CUDA probe failed: ${JSON.stringify(gpu)}`);
    process.exit(1);
' "$gpu_info" || probe_status=$?
case $probe_status in
    0) ;;
    77) exit 0 ;;
    *) exit "$probe_status" ;;
esac

case $CAMEL_EXE in
*.exe) py=python.exe ;;
*) py=python3 ;;
esac
case $out in
    /*) ;;
    [A-Za-z]:[/\\]*)
        if command -v wslpath >/dev/null 2>&1; then out=$(wslpath -u "$out"); fi ;;
    *) out="$PWD/$out" ;;
esac
"$py" -B "$(to_native "$root/benchmarks/rq2/measure_cli_matrix.py")" \
    --camel "$CAMEL_EXE_FOR_CHILD" --out "$(to_native "$out")" "${driver_args[@]}"
echo "09-gpu-arms: validated results ($out/results.csv)"
cat "$out/results.csv"
