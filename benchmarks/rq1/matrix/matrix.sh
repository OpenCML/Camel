#!/usr/bin/env bash
# The whole matrix of one size: every program on every back end, without and with std::opt.
#   CAMEL_HOME=<build>/out/latest matrix.sh check|bench [id ...] > matrix-<size>.csv
here=$(cd "$(dirname "$0")" && pwd)
size=$1; shift
ids=${*:-$(tail -n +2 "$here/programs.tsv" | cut -f1)}
echo "program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail"
for id in $ids; do for be in nvm fvm jit prl cpp; do for opt in 0 1; do
  "$here/run_cell.sh" "$id" "$be" "$opt" "$size"
done; done; done
