"""The ONNX Runtime library the built install carries, by path and size.

C7's first reading is a file question, not a behaviour question: after `collect-out`, does the
install the run will use carry the runtime library at all? `src/stdlib/onnx/ort_library.h` looks in
`$CAMEL_HOME/lib` (and, on Windows, `$CAMEL_HOME/bin`) for `onnxruntime.dll` or `libonnxruntime.so.1`,
so this prints every candidate file it finds there with its size, and the home it looked in.

A red here is a build question and the message says which step is missing: `scripts/collect-out.js`
copies the library out of the installed `onnxruntime` wheel's `capi` directory, and a tree whose build
ran without that wheel has no file to copy.
"""

import glob
import os
import sys

home = os.environ.get("CAMEL_HOME") or ""
print(f"ORTLIB home {home or '(unset)'}")

names = ["onnxruntime.dll"] if sys.platform == "win32" else ["libonnxruntime.so.1", "libonnxruntime.so"]
found = 0
for directory in ("lib", "bin"):
    for name in names:
        path = os.path.join(home, directory, name)
        if os.path.isfile(path):
            print(f"ORTLIB file {path} {os.path.getsize(path)}")
            found += 1

if found == 0:
    print("ORTLIB none: no onnxruntime library under $CAMEL_HOME/lib or $CAMEL_HOME/bin")
    print("ORTLIB missing step: scripts/collect-out.js copies it from the onnxruntime wheel's capi/")
    sys.exit(1)