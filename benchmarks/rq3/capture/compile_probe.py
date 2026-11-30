# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""What happens to the step-size loop when it is actually compiled, not only traced.

`torch._dynamo.explain` traces and reports without lowering; `torch.compile` also lowers, and on this
machine lowering asks for a C++ compiler. This probe therefore reads two things side by side:

  * the exception `torch.compile` raises with its default backend, in full -- it names what is
    missing, and that is an environment fact, not a statement about the program;
  * the run under `backend="eager"`, which needs no compiler: how many rounds the loop took and how
    many graph-break lines it logged. With those two numbers, "the step size decides the number of
    rounds" can be checked against "the breaks follow the rounds".

Run it with `TORCH_LOGS=graph_breaks` to have the break lines counted; the round count is the port's
own second return value.
"""
import pathlib
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent

PROBE = """
import sys, torch
sys.path.insert(0, {here!r})
import odeint_adaptive as oa
func = lambda t, y: -0.7 * y
next_t = float(sys.argv[1])
backend = sys.argv[2]
state = oa.RKState(torch.tensor(0.0, dtype=torch.float64), torch.ones(1, dtype=torch.float64), 0.125)
compiled = torch.compile(lambda nt: oa.advance(func, state, nt), backend=backend)
y, n = compiled(next_t)
print("RESULT rounds=" + str(n))
"""


def run(next_t, backend, env):
    code = PROBE.format(here=str(HERE))
    proc = subprocess.run(
        [sys.executable, "-c", code, str(next_t), backend],
        capture_output=True,
        text=True,
        cwd=str(HERE),
        env=env,
    )
    lines = (proc.stdout + proc.stderr).splitlines()
    rounds = None
    for line in lines:
        if line.startswith("RESULT rounds="):
            rounds = int(line.split("=")[1])
    breaks = sum(1 for line in lines if "Graph break" in line or "__graph_breaks" in line)
    failure = None
    if rounds is None:
        failure = "\n".join(line for line in lines if "Error" in line or "raise" in line)[-1200:]
    return {"rounds": rounds, "break_log_lines": breaks, "failed": failure}


def main():
    import os

    out = {}
    env_default = dict(os.environ)
    env_default.pop("TORCH_LOGS", None)
    try:
        out["default_backend"] = run(1.0, "inductor", env_default)
    except Exception as exc:
        out["default_backend"] = {"failed": f"{type(exc).__name__}: {exc}"}
    env_logs = dict(env_default)
    env_logs["TORCH_LOGS"] = "graph_breaks"
    out["eager_backend"] = {str(nt): run(nt, "eager", env_logs) for nt in (0.5, 1.0)}
    import json

    print(json.dumps(out, indent=2))


if __name__ == "__main__":
    main()