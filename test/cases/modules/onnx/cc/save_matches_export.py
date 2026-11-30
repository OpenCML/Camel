"""C7: `save` and `export_model` write one file, byte for byte.

save_matches_export.cml writes two files from the same function and the same example: one through
`model(fn, example)->save<out: p>` (the function form the program uses) and one through
`export_model<out: p>(fn, example)` (the export stage). This script runs the program, then reads
both files back and reports, in this order: their sizes, their SHA-256, whether the bytes are equal,
and onnx.checker's full check on each.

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
PROGRAM = HERE / "save_matches_export.cml"


def camel(cwd: Path) -> str:
    exe = REPO_ROOT / "out" / "latest" / "bin" / ("camel.exe" if os.name == "nt" else "camel")
    env = {**os.environ, "MODEL_DIR": str(cwd)}
    env.setdefault("CAMEL_HOME", str(REPO_ROOT / "out" / "latest"))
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
        exported = tmp / "via_export.onnx"
        for path in (saved, exported):
            if not path.is_file():
                raise SystemExit(f"the program wrote no {path.name}")
        saved_bytes, exported_bytes = saved.read_bytes(), exported.read_bytes()
        print(f"sizes: save {len(saved_bytes)}, export_model {len(exported_bytes)}")
        print(f"sha256: save {digest(saved)}, export_model {digest(exported)}")
        same = saved_bytes == exported_bytes
        print(f"bytes equal: {same}")
        for name, path in (("save", saved), ("export_model", exported)):
            model = onnx.load(str(path))
            onnx.checker.check_model(model, full_check=True)
            print(f"onnx.checker full_check ok for {name}: {len(model.graph.node)} node(s)")
        ok = same and len(saved_bytes) > 0
    print("save matches export_model: " + ("PASS" if ok else "FAIL"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
