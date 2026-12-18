"""C7: two saves of one function write one file, byte for byte.

save_matches_export.cml writes two files from the same function and the same example: one through
`model(fn, example)->save<out: p>` and one through the same save with the function wrapped in a
closure. It reads both files back and reports, in this order: their sizes, their SHA-256, whether the
bytes are equal, and onnx.checker's full check on each.

Usage: python save_matches_export.py   (needs onnx; numpy comes with it)
"""

from __future__ import annotations

import hashlib
import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[4]
sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO_ROOT)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])
PROGRAM = HERE / "save_matches_export.cml"


def camel(cwd: Path) -> str:
    exe = EXE
    env = {**os.environ, "MODEL_DIR": str(cwd)}
    env["CAMEL_HOME"] = INSTALL
    proc = subprocess.run(
        [str(exe), str(PROGRAM), "std::nvm"], cwd=cwd, env=env, capture_output=True, text=True
    )
    if proc.returncode != 0:
        raise SystemExit(f"camel failed:\n{proc.stdout}\n{proc.stderr}")
    return proc.stdout


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main() -> int:
    import onnx

    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        stdout = camel(tmp)
        print(f"program: {stdout.strip()!r}")
        saved = tmp / "via_save.onnx"
        repeated = tmp / "via_repeat.onnx"
        for path in (saved, repeated):
            if not path.is_file():
                raise SystemExit(f"the program wrote no {path.name}")
        saved_bytes, repeated_bytes = saved.read_bytes(), repeated.read_bytes()
        print(f"sizes: save {len(saved_bytes)}, repeat {len(repeated_bytes)}")
        print(f"sha256: save {digest(saved)}, repeat {digest(repeated)}")
        same = saved_bytes == repeated_bytes
        print(f"bytes equal: {same}")
        for name, path in (("save", saved), ("repeat", repeated)):
            model = onnx.load(str(path))
            onnx.checker.check_model(model, full_check=True)
            print(f"onnx.checker full_check ok for {name}: {len(model.graph.node)} node(s)")
        ok = same and len(saved_bytes) > 0
    print("save matches repeat: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
