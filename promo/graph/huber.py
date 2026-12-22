# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The same loss in PyTorch, for the capture the film opens with.

TORCH_LOGS=graph_breaks python3 huber.py prints the compiler's own message; the lines printed here
give the version, the value and how many graphs the capture made.
"""

import torch


def loss(w, x, y):
    e = w * x - y
    a = e.abs()
    if a < 1.0:
        return 0.5 * e * e
    return a - 0.5


args = [torch.tensor(v) for v in (0.5, 3.0, 6.0)]
print("torch", torch.__version__)
print("value", torch.compile(loss)(*args).item())
report = torch._dynamo.explain(loss)(*args)
print("graphs", report.graph_count, "breaks", report.graph_break_count)
for reason in report.break_reasons:
    print(reason.reason)
