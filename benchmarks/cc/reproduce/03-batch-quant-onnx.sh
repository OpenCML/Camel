#!/bin/bash
# Table 3 of the paper, the part that is not a test plan: the ONNX road against the direct call, run
# straight from the driver rather than through `test/plans` -- the exported model's logits are compared
# with the direct computation's, cell by cell, and the count is printed either as "N/N agree" or as the
# list of cells that do not.
#
#   benchmarks/cc/reproduce/03-batch-quant-onnx.sh [--build <install>] [--out <dir>] [--no-onnx]
#
#   --out <dir>     where the driver writes its CSV and summary (default: tmp/reproduce/table3).
#   --no-onnx       do not export or run the ONNX model; the onnx cell is written `not_measured` with the
#                   reason (a reading with no device/library, not a passing one).
#
# The driver is `benchmarks/cc/paper-data/rq2-3-consistency.py`: for each cumulative configuration it
# compares every printed key of C0 (and the arrays the sections hand each other, and for C3 the exported
# model's logits), leaves out the one span that is a wall clock, and writes `not_measured` with a reason
# where a key is absent. The verdict printed here is the driver's own: this script counts its rows and
# lists what it called different; it does not interpret anything.
#
# Needs: a built tree, python3, onnxruntime for the C3 cell (the driver says so itself when it cannot
# import it), the training programme's own sections -- minutes, not seconds.
# Exit: 0 every compared cell agrees; 1 a cell differs or the driver failed; 2 usage.
set -u

here=$(cd "$(dirname "$0")" && pwd)
. "$here/_install.sh"
root=$(reproduce_root "$0")

build=""
out=""
no_onnx=0

while [ $# -gt 0 ]; do
    case $1 in
    --build)   [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --build needs a directory" >&2; exit 2; }; build=$2; shift 2 ;;
    --build=*) build=${1#--build=}; shift ;;
    --out)     [ $# -ge 2 ] || { echo "03-batch-quant-onnx: --out needs a directory" >&2; exit 2; }; out=$2; shift 2 ;;
    --out=*)   out=${1#--out=}; shift ;;
    --no-onnx) no_onnx=1; shift ;;
    -h|--help) sed -n '2,25p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "03-batch-quant-onnx: unknown argument: $1 (try --help)" >&2; exit 2 ;;
    esac
done

resolve_install "$build" || exit 2
driver="$root/benchmarks/cc/paper-data/rq2-3-consistency.py"
[ -f "$driver" ] || { echo "03-batch-quant-onnx: $driver is missing" >&2; exit 2; }
if command -v python3 >/dev/null 2>&1; then py=python3; else py=python; fi
command -v "$py" >/dev/null 2>&1 || { echo "03-batch-quant-onnx: python3 is not on PATH" >&2; exit 2; }

[ -n "$out" ] || out="$root/tmp/reproduce/table3"
mkdir -p "$out" || exit 2
log="$out/consistency.log"

echo "03-batch-quant-onnx: install  $CAMEL_EXE"
echo "03-batch-quant-onnx: driver   $driver"
echo "03-batch-quant-onnx: out      $out"
echo

args=(--camel "$CAMEL_EXE_FOR_CHILD" --out "$out")
[ "$no_onnx" -eq 1 ] && args+=(--no-onnx)

# The driver's own text is the reading: echoed and kept, never filtered down to a verdict.
"$py" "$driver" "${args[@]}" 2>&1 | tee "$log"
driver_status=${PIPESTATUS[0]:-0}

echo
echo "03-batch-quant-onnx: files written"
for f in "$out"/*; do [ -f "$f" ] && echo "  $(basename "$f")  ($(wc -l < "$f" | tr -d ' ') line(s))"; done

# The cells the driver called different, named from its own lines; `not_measured` is a fact about the
# reading (no device, no library), not an agreement, so it is counted apart.
diff_lines=$(grep -E 'different' "$log" | grep -v 'not_measured' | head -20 || true)
not_measured=$(grep -c 'not_measured' "$log" || true)
echo "03-batch-quant-onnx: not_measured: ${not_measured:-0} line(s) (see above for the reason of each)"

if [ "$driver_status" -ne 0 ]; then
    echo "03-batch-quant-onnx: the driver exited $driver_status; its own message is above" >&2
    exit 1
fi
if [ -n "$diff_lines" ]; then
    echo "03-batch-quant-onnx: FAILED -- cells that differ:" >&2
    printf '%s\n' "$diff_lines" | sed 's/^/  /' >&2
    exit 1
fi
echo "03-batch-quant-onnx: OK -- the driver reported no differing cell"
exit 0