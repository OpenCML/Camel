"""C7's counter-check: with the runtime library removed from the install, `run` refuses.

The positive case proves a number comes back; it does not prove the ONNX Runtime computed it. This
case builds a shadow `CAMEL_HOME`: every entry of the real install symlinked except `lib`, which is a
directory of symlinks to every real library *but* `libonnxruntime`, and runs the MLP program under it.
If the runtime is what does the work, `run` answers the error value the module declares
(`ExportUnsupported`, "cannot load") and the program prints `first run failed` -- no fallback computes
a number. If a fallback exists, the same program prints a number and this case says so.

Exit 0 either way: the assertion is on what the program printed, so both directions are legible in the
reading (`counter-check: refused` with the message, or `counter-check: RAN WITHOUT ORT`).
"""

import os
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve()
# The directory that holds `test/cases`, found rather than counted: this program moved once already
# (`test/cases/probe` -> `test/cases/modules/onnx`), and a `parents[3]` here named `test` instead of the
# repository root after that move -- the run then read `test/test/cases/...` and reported "neither shape".
REPO = HERE.parent
while not (REPO / "test" / "cases").is_dir() and REPO != REPO.parent:
    REPO = REPO.parent
CASE = REPO / "test" / "cases" / "modules" / "onnx" / "model_run_mlp.cml"


def shadow_home(home: Path) -> Path:
    """A copy of the install by symlink, with the runtime library left out of `lib`."""
    shadow = Path(tempfile.mkdtemp(prefix="camel-nolib-"))
    for entry in home.iterdir():
        target = shadow / entry.name
        if entry.name == "lib":
            target.mkdir()
            for item in entry.iterdir():
                if item.name.startswith("libonnxruntime"):
                    continue
                os.symlink(item, target / item.name)
        elif entry.name == "bin":
            target.mkdir()
            for item in entry.iterdir():
                os.symlink(item, target / item.name)
        else:
            os.symlink(entry, target)
    return shadow


def main() -> int:
    home = os.environ.get("CAMEL_HOME")
    if not home:
        print("counter-check: CAMEL_HOME is unset, so there is no install to shadow")
        return 1
    real = Path(home)
    if not (real / "lib").is_dir():
        print(f"counter-check: no lib directory under {real}")
        return 1

    shadow = shadow_home(real)
    missing = not any((shadow / "lib").glob("libonnxruntime*")) and not any(
        (shadow / "lib").glob("onnxruntime*")
    )
    print(f"counter-check shadow {shadow} (runtime library absent: {missing})")

    camel = shadow / "bin" / "camel"
    if not camel.exists():
        print(f"counter-check: no launcher at {camel}")
        return 1
    env = dict(os.environ)
    env["CAMEL_HOME"] = str(shadow)
    env.pop("LD_LIBRARY_PATH", None) if not os.environ.get("CAMEL_LD_LIBRARY_PATH") else None
    run = subprocess.run(
        [str(camel), str(CASE)],
        env=env,
        capture_output=True,
        text=True,
        timeout=300,
    )
    out = (run.stdout or "") + (run.stderr or "")
    for line in out.strip().splitlines():
        print(f"counter-check | {line.strip()}")
    if "first run failed" in out and "cannot load" in out:
        print("counter-check: refused, as it must when the runtime is not there")
        return 0
    if "readings printed" in out:
        print("counter-check: RAN WITHOUT ORT -- the number came back with no runtime library")
        return 1
    print(f"counter-check: neither shape (exit {run.returncode})")
    return 1


if __name__ == "__main__":
    sys.exit(main())