# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The torch column: hand a port to `torch.compile` and report what was captured.

Two readings, because a break count alone does not say whether the loop is in the graph:

  graph_break_count   how many graphs the trace was cut into;
  op_count / graph_count at two sizes (n and 2n of the loop's own length) -- if the graph count stays
                      and the op count doubles, the loop was unrolled in Python and only one
                      iteration is compiled; if the op count holds, the loop itself was captured.

`form` says which program was handed over (`original`), so a reading of a rewritten program never
stands in an original cell.
"""
import re

import torch

torch._dynamo.config.suppress_errors = False

import fairseq_beam
import mingpt_generate
import odeint_adaptive
import reinforce_loop

OP_COUNT = re.compile(r"Op Count: (\d+)")
GRAPH_COUNT = re.compile(r"Graph Count: (\d+)")


def _measure(fn, args):
    # `explain(fn)` is the report object and `explain(fn)(*args)` runs it; the one-call form
    # `explain(fn, *args)` treats a call with no arguments as a decorator and returns a function.
    explanation = torch._dynamo.explain(fn)(*args)
    text = str(explanation)
    ops = OP_COUNT.search(text)
    graphs = GRAPH_COUNT.search(text)
    return {
        "graph_break_count": explanation.graph_break_count,
        "graph_count": int(graphs.group(1)) if graphs else None,
        "op_count": int(ops.group(1)) if ops else None,
        "break_reasons": [str(r) for r in getattr(explanation, "break_reasons", [])],
        "explain": text,
    }


def _reinforce(n):
    policy = reinforce_loop.Policy()
    optimizer = torch.optim.Adam(policy.parameters(), lr=1e-2)
    return lambda: reinforce_loop.episode(policy, optimizer, n), ()


def _generate(n):
    model = mingpt_generate.TinyModel()
    idx = torch.zeros((1, 2), dtype=torch.long)
    return lambda: mingpt_generate.generate(model, idx, n, do_sample=False), ()


def _odeint(dt0):
    func = lambda t, y: -0.7 * y
    state = odeint_adaptive.RKState(
        torch.tensor(0.0, dtype=torch.float64), torch.ones(1, dtype=torch.float64), dt0
    )
    # The two runs differ in the starting step, not in how far they integrate: the loop's length is
    # the error estimate's, so a smaller starting step means more rounds to the same `next_t`.
    return lambda: odeint_adaptive.advance(func, state, 1.0), ()


def _fairseq(max_len):
    # The loop's length is the length bound's here, so the size that moves the rounds is `max_len`.
    return lambda: fairseq_beam.generate_beam(bsz=1, beam_size=2, max_len=max_len, eos=-1), ()


BUILDERS = {"reinforce": _reinforce, "generate": _generate, "odeint": _odeint, "fairseq": _fairseq}
SIZES = {"reinforce": (8, 16), "generate": (4, 8), "odeint": (0.125, 0.0625), "fairseq": (8, 16)}


def read(name):
    out = {"torch": torch.__version__, "form": "original", "sizes": list(SIZES[name])}
    readings = {}
    for n in SIZES[name]:
        try:
            fn, args = BUILDERS[name](n)
            readings[n] = _measure(fn, args)
        except Exception as exc:  # the diagnosis is the reading
            readings[n] = {"failed": True, "error": f"{type(exc).__name__}: {exc}"}
    out["readings"] = readings
    first = readings[out["sizes"][0]]
    if "graph_break_count" in first:
        out["graph_break_count"] = first["graph_break_count"]
        out["graph_count"] = first["graph_count"]
        out["explain"] = first["explain"]
    # The verdict says one of three things and is computed from the raw numbers alone: a break count
    # that follows the size, an op count that follows it, or neither -- which is left unexplained
    # rather than guessed. The three counts stay in the row so a reader can disagree with the verdict.
    before, after = (readings[n] for n in out["sizes"])
    if before.get("failed") or after.get("failed"):
        out["verdict"] = "unexplained: a reading failed"
    elif after["graph_break_count"] > before["graph_break_count"]:
        out["verdict"] = "a graph break every round (the break count follows the size)"
    elif after.get("op_count") and before.get("op_count") and after["op_count"] >= 1.7 * before["op_count"]:
        out["verdict"] = "the loop is not in the graph (the op count doubles with the size)"
    else:
        out["verdict"] = "unexplained"
    out["op_counts"] = {"n": before.get("op_count"), "2n": after.get("op_count")}
    out["graph_counts"] = {"n": before.get("graph_count"), "2n": after.get("graph_count")}
    out["break_counts"] = {
        "n": before.get("graph_break_count"),
        "2n": after.get("graph_break_count"),
    }
    return out
def read_config_variant(name):
    """The same program read after a configuration change, which is a rewritten form, not the original.

    `capture_scalar_outputs` lets the trace read a scalar out of a tensor instead of breaking the graph
    there. The original form's break is reported beside this one so the two are not confused.
    """
    out = {"torch": torch.__version__, "form": "rewritten: capture_scalar_outputs=True"}
    previous = torch._dynamo.config.capture_scalar_outputs
    torch._dynamo.config.capture_scalar_outputs = True
    try:
        readings = {}
        for n in SIZES[name]:
            fn, args = BUILDERS[name](n)
            readings[n] = _measure(fn, args)
        before, after = (readings[n] for n in SIZES[name])
        out["break_counts"] = {"n": before["graph_break_count"], "2n": after["graph_break_count"]}
        out["graph_counts"] = {"n": before["graph_count"], "2n": after["graph_count"]}
        out["op_counts"] = {"n": before["op_count"], "2n": after["op_count"]}
        if before.get("op_count") and after.get("op_count") and after["op_count"] >= 1.7 * before["op_count"]:
            out["verdict"] = "the loop is not in the graph (the op count doubles with the size)"
        elif after["graph_break_count"] > before["graph_break_count"]:
            out["verdict"] = "a graph break every round (the break count follows the size)"
        else:
            out["verdict"] = "unexplained"
        out["explain"] = before["explain"]
    finally:
        torch._dynamo.config.capture_scalar_outputs = previous
    return out