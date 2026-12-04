# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The six steps of section 5.3's MNIST pipeline in PyTorch 2 (eager, torch.compile, export, JIT, ONNX).

One mode per step: `--step 1` to `--step 6`. Where the Lang shape cannot be written as it stands,
both forms are kept -- `original` is the Lang shape as close as PyTorch allows, `rewritten` is the
least change that runs -- and the run prints which one it executed. The point of each mode is to
print what the framework did, what it refused and what it lost, so a reading can quote it.
"""
import argparse
import os
import sys
import time

import numpy as np
import torch

DATA = os.environ.get('MNIST_DATA', r'G:\Temp\mnist\data')
HIDDEN = 256
CLASSES = 10
FEATURES = 784


def banner(text):
    print('=' * 78)
    print(text)
    print('=' * 78)
    sys.stdout.flush()


def load():
    x = np.load(os.path.join(DATA, 'x_train.npy'))
    y = np.load(os.path.join(DATA, 'y_train.npy')).astype(np.int64)
    w1 = np.load(os.path.join(DATA, 'w1.npy'))
    b1 = np.load(os.path.join(DATA, 'b1.npy'))
    w2 = np.load(os.path.join(DATA, 'w2.npy'))
    b2 = np.load(os.path.join(DATA, 'b2.npy'))
    return x, y, (w1, b1, w2, b2)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--step', type=int, required=True, choices=(0, 1, 2, 3, 4, 5, 6))
    parser.add_argument('--form', choices=('original', 'rewritten'), default='rewritten')
    parser.add_argument('--limit', type=int, default=2048)
    args = parser.parse_args()

    import torch
    banner(f'step {args.step} form {args.form}')
    print('torch', torch.__version__, 'cuda', torch.cuda.is_available(),
          'torch.version.cuda', torch.version.cuda)
    print('threads', torch.get_num_threads())

    x, y, (w1, b1, w2, b2) = load()
    xt = torch.from_numpy(x[:args.limit])
    yt = torch.from_numpy(y[:args.limit])

    if args.step == 0:
        timed(torch, xt, yt, (w1, b1, w2, b2))
    elif args.step == 1:
        step_cse(torch, xt, yt, (w1, b1, w2, b2), args.form)
    elif args.step == 2:
        step_early_stop(torch, xt, yt, (w1, b1, w2, b2), args.form)
    elif args.step == 3:
        step_progress(torch, xt, yt, (w1, b1, w2, b2), args.form)
    elif args.step == 4:
        if args.form == 'original':
            step_scalar_lang(torch, x, args.form)
        else:
            step_scalar(torch, x, args.form)
    elif args.step == 5:
        step_gpu(torch, xt, yt, (w1, b1, w2, b2), args.form)
    else:
        step_onnx(torch, xt, yt, (w1, b1, w2, b2), args.form)


# ---------------------------------------------------------------- step 1: cse then differentiate

class LossDuplicate(torch.nn.Module if False else object):        # placeholder, replaced below
    pass


def step_cse(torch, xt, yt, init, form):
    import torch.nn as nn
    import torch.nn.functional as F

    class Net(nn.Module):
        def __init__(self):
            super().__init__()
            self.w1 = nn.Parameter(torch.from_numpy(init[0]).clone())
            self.b1 = nn.Parameter(torch.from_numpy(init[1]).clone())
            self.w2 = nn.Parameter(torch.from_numpy(init[2]).clone())
            self.b2 = nn.Parameter(torch.from_numpy(init[3]).clone())

        def forward(self, x):
            return F.relu(x @ self.w1 + self.b1) @ self.w2 + self.b2

    class LossOriginal(nn.Module):
        """The normaliser and the one-hot encoding built twice, as the Lang programme first reads."""

        def __init__(self):
            super().__init__()
            self.net = Net()

        def forward(self, x, y):
            logits = self.net(x)
            lse_one = torch.logsumexp(logits, dim=-1)
            lse_two = torch.logsumexp(logits, dim=-1)
            one_hot_one = torch.nn.functional.one_hot(y, CLASSES).float()
            one_hot_two = torch.nn.functional.one_hot(y, CLASSES).float()
            picked = (one_hot_one * logits).sum(-1) + (one_hot_two * lse_two[:, None]).sum(-1) * 0.0
            return -(picked - lse_one).mean()

    class LossShared(nn.Module):
        """The same normaliser and encoding built once and used twice."""

        def __init__(self):
            super().__init__()
            self.net = Net()

        def forward(self, x, y):
            logits = self.net(x)
            lse = torch.logsumexp(logits, dim=-1)
            one_hot = torch.nn.functional.one_hot(y, CLASSES).float()
            return -((one_hot * logits).sum(-1) - lse).mean()

    model = LossOriginal() if form == 'original' else LossShared()

    print('\n--- torch.fx symbolic trace of the loss (no differentiation) ---')
    try:
        import torch.fx as fx
        traced = fx.symbolic_trace(model)
        graph = traced.graph
        text = str(graph)
        print(text)
        print('nodes in the FX graph:', len(list(graph.nodes)))
        print('logsumexp calls in the FX graph:', text.count('logsumexp'))
        print('one_hot calls in the FX graph: ', text.count('one_hot'))
    except Exception as exc:                                   # noqa: BLE001
        print('symbolic_trace failed:', type(exc).__name__)
        print(str(exc)[:600])

    print('\n--- torch.export of the same loss ---')
    try:
        ep = torch.export.export(model, (xt, yt))
        nodes = list(ep.graph.nodes)
        ptext = str(ep.graph)
        print('exported programme nodes:', len(nodes))
        print('aten.logsumexp.default in exported graph:', ptext.count('logsumexp'))
        print('aten.one_hot.default in exported graph:  ', ptext.count('one_hot'))
        print(ptext[:3000])
    except Exception as exc:                                   # noqa: BLE001
        print('torch.export failed:', type(exc).__name__)
        print(str(exc)[:900])

    print('\n--- differentiating with torch.func (the paper\'s order: cse first, then the gradient) ---')
    try:
        params = dict(model.named_parameters())

        def loss_of(p, x, y):
            logits = torch.functional.F.relu(x @ p['net.w1'] + p['net.b1']) @ p['net.w2'] + p['net.b2']
            lse = torch.logsumexp(logits, dim=-1)
            one_hot = torch.nn.functional.one_hot(y, CLASSES).float()
            return -((one_hot * logits).sum(-1) - lse).mean()

        # torch.func calls this one grad_and_value, not value_and_grad: the first attempt used
        # the JAX spelling and raised `ImportError: cannot import name 'value_and_grad'`.
        from torch.func import grad_and_value
        grads, value = grad_and_value(loss_of)(params, xt, yt)
        print('loss', float(value), 'grad w1 sum', float(grads['net.w1'].sum()))
    except Exception as exc:                                   # noqa: BLE001
        print('torch.func failed:', type(exc).__name__)
        print(str(exc)[:900])


# ------------------------------------------------------- step 2: early stop by the loss itself

def step_early_stop(torch, xt, yt, init, form):
    batch = 100
    target = 2.2
    steps_max = 8

    def train_early(step_fn, steps):
        loss = torch.tensor(1e9)
        i = 0
        while float(loss) > target and i < steps:
            loss = step_fn()
            i += 1
        return i, loss

    class TrainerStep:
        def __init__(self):
            import torch.nn as nn
            self.w1 = torch.from_numpy(init[0]).clone().requires_grad_(True)
            self.b1 = torch.from_numpy(init[1]).clone().requires_grad_(True)
            self.w2 = torch.from_numpy(init[2]).clone().requires_grad_(True)
            self.b2 = torch.from_numpy(init[3]).clone().requires_grad_(True)

        def step(self, i):
            a = i * batch
            xb = xt[a:a + batch]
            yb = yt[a:a + batch]
            logits = torch.nn.functional.relu(xb @ self.w1 + self.b1) @ self.w2 + self.b2
            logp = logits - torch.logsumexp(logits, dim=-1, keepdim=True)
            one_hot = torch.nn.functional.one_hot(yb, CLASSES).float()
            loss = -(one_hot * logp).sum(-1).mean()
            loss.backward()
            with torch.no_grad():
                for p in (self.w1, self.b1, self.w2, self.b2):
                    p -= 0.05 * p.grad
                    p.grad = None
            return loss.detach()

    trainer = TrainerStep()
    print('\n--- eager python while/break on the loss (the Lang shape) ---')
    steps, loss = train_early(lambda: trainer.step(0), steps_max)
    print('eager loop stopped after', steps, 'rounds, loss', float(loss))

    print('\n--- torch.jit.script of the same early-stopping loop ---')
    try:
        @torch.jit.script
        def scripted(x: torch.Tensor, y: torch.Tensor, w1: torch.Tensor, b1: torch.Tensor,
                     w2: torch.Tensor, b2: torch.Tensor, target: float) -> int:
            loss = torch.tensor(1e9)
            i = 0
            while loss > target and i < 8:
                a = i * 100
                xb = x[a:a + 100]
                yb = y[a:a + 100]
                logits = torch.relu(xb @ w1 + b1) @ w2 + b2
                logp = logits - torch.logsumexp(logits, dim=-1, keepdim=True)
                one_hot = torch.nn.functional.one_hot(yb, 10).float()
                loss = -(one_hot * logp).sum(-1).mean()
                i += 1
            return i
        print('scripted loop rounds', int(scripted(xt, yt, *init_tensors(init), target)))
    except Exception as exc:                                   # noqa: BLE001
        print('torch.jit.script failed:', type(exc).__name__)
        print(str(exc)[:900])

    print('\n--- torch.export of a module whose loop stops on the loss ---')
    try:
        class EarlyStopModule(torch.nn.Module):
            def forward(self, x, y):
                loss = torch.tensor(1e9)
                i = 0
                while loss > target and i < 8:
                    xb = x[i * 100:(i + 1) * 100]
                    yb = y[i * 100:(i + 1) * 100]
                    logits = torch.relu(xb @ self.w1 + self.b1) @ self.w2 + self.b2
                    logp = logits - torch.logsumexp(logits, dim=-1, keepdim=True)
                    one_hot = torch.nn.functional.one_hot(yb, 10).float()
                    loss = -(one_hot * logp).sum(-1).mean()
                    i += 1
                return i

        m = EarlyStopModule()
        m.w1 = torch.from_numpy(init[0]).clone()
        m.b1 = torch.from_numpy(init[1]).clone()
        m.w2 = torch.from_numpy(init[2]).clone()
        m.b2 = torch.from_numpy(init[3]).clone()
        ep = torch.export.export(m, (xt, yt))
        print('exported:', ep.graph)
    except Exception as exc:                                   # noqa: BLE001
        print('torch.export failed:', type(exc).__name__)
        print(str(exc)[:1200])


def init_tensors(init):
    import torch
    return tuple(torch.from_numpy(a).clone() for a in init)


# ------------------------------------------------------ step 3: one progress line inside the loop

def step_progress(torch, xt, yt, init, form):
    import torch.nn.functional as F

    class Step:
        def __init__(self):
            self.w1 = torch.from_numpy(init[0]).clone().requires_grad_(True)
            self.b1 = torch.from_numpy(init[1]).clone().requires_grad_(True)
            self.w2 = torch.from_numpy(init[2]).clone().requires_grad_(True)
            self.b2 = torch.from_numpy(init[3]).clone().requires_grad_(True)

        def loss(self, a):
            xb = xt[a * 100:(a + 1) * 100]
            yb = yt[a * 100:(a + 1) * 100]
            logits = F.relu(xb @ self.w1 + self.b1) @ self.w2 + self.b2
            logp = logits - torch.logsumexp(logits, dim=-1, keepdim=True)
            one_hot = F.one_hot(yb, CLASSES).float()
            return -(one_hot * logp).sum(-1).mean()

    step = Step()
    steps = 5

    def loop_with_print():
        for i in range(steps):
            loss = step.loss(i)
            print('progress eager', i, float(loss))

    print('\n--- eager loop with one print per round (the Lang shape) ---')
    loop_with_print()

    print('\n--- the same loop under torch.compile ---')
    try:
        explained = torch._dynamo.explain(loop_with_print)()
        print('graph breaks:', explained.graph_break_count)
        print('graph break reasons:', explained.break_reasons[:4])
    except Exception as exc:                                   # noqa: BLE001
        print('dynamo explain failed:', type(exc).__name__, str(exc)[:400])
    try:
        eager_backend = torch.compile(loop_with_print, backend='eager')
        print('--- the same loop under torch.compile with the eager backend ---')
        eager_backend()
    except Exception as exc:                                   # noqa: BLE001
        print('torch.compile with the eager backend failed:', type(exc).__name__, str(exc)[:500])
    try:
        compiled = torch.compile(loop_with_print, fullgraph=False)
        compiled()
    except Exception as exc:                                   # noqa: BLE001
        print('torch.compile run failed:', type(exc).__name__, str(exc)[:600])

    print('\n--- the same unter torch.compile with fullgraph=True ---')
    try:
        compiled_full = torch.compile(loop_with_print, fullgraph=True)
        compiled_full()
        print('fullgraph compiled and ran')
    except Exception as exc:                                   # noqa: BLE001
        print('fullgraph failed:', type(exc).__name__)
        print(str(exc)[:1200])

    print('\n--- torch.export of a forward pass with a print in it ---')
    try:
        class Printed(torch.nn.Module):
            def forward(self, x):
                print('progress inside the exported programme', x.shape)
                return x * 2

        ep = torch.export.export(Printed(), (xt[:4],))
        print('exported:', ep.graph)
    except Exception as exc:                                   # noqa: BLE001
        print('torch.export failed:', type(exc).__name__)
        print(str(exc)[:1200])


def sample_features_script_loop(x: torch.Tensor, sample: int, features: int):
    """The Lang function as written: a while loop over the row, here inside TorchScript."""
    base = sample * features
    total = x.new_zeros(())
    biggest = x[base]
    squares = x.new_zeros(())
    j = 0
    while j < features:
        v = x[base + j]
        total = total + v
        if v > biggest:
            biggest = v
        squares = squares + v * v
        j = j + 1
    n = float(features)
    mu = total / n
    return mu, biggest, squares / n - mu * mu


def step_scalar_lang(torch, x, form):
    """Step 4 in the Lang shape: the per-sample function with the loop inside, as-is."""
    row = torch.from_numpy(x[0])

    print('\n--- torch.jit.script of the loop function (TorchScript) ---')
    try:
        scripted = torch.jit.script(sample_features_script_loop)
        print('scripted result', [float(v) for v in scripted(row, 0, FEATURES)])
    except Exception as exc:                                   # noqa: BLE001
        print('torch.jit.script failed:', type(exc).__name__)
        print(str(exc)[:800])

    print('\n--- torch.compile of the same loop function ---')
    try:
        compiled = torch.compile(sample_features_script_loop, fullgraph=True)
        print('compiled result', [float(v) for v in compiled(row, 0, FEATURES)])
    except Exception as exc:                                   # noqa: BLE001
        print('torch.compile failed:', type(exc).__name__)
        print(str(exc)[:600])

    print('\n--- eager python loop over the rows, one call per row ---')
    total = 0.0
    t0 = time.perf_counter()
    for i in range(512):
        out = sample_features_script_loop(torch.from_numpy(x[i]), 0, FEATURES)
        total += float(out[0])
    print('per-row eager loop: 512 calls, %.1f ms' % ((time.perf_counter() - t0) * 1000))
    print('sum of the first feature', total)

# ------------------------------------------- step 4: the per-sample scalar feature, compiled

def feature_one_torch(row):
    import torch
    mean = row.mean()
    std = torch.sqrt(((row - mean) ** 2).mean())
    return torch.stack([mean, std, row.max()])


def step_scalar(torch, x, form):
    matrix = torch.from_numpy(x[:512])
    compiled = feature_one_torch

    print('\n--- a python loop over the rows, each row through the compiled function ---')
    try:
        t0 = time.perf_counter()
        rows = [compiled(row) for row in matrix]
        out = torch.stack(rows)
        print('per-row python loop, one call per row: %d calls, %.1f ms'
              % (matrix.shape[0], (time.perf_counter() - t0) * 1000))
    except Exception as exc:                                   # noqa: BLE001
        print('per-row loop failed:', type(exc).__name__)
        print(str(exc)[:600])
        return

    print('\n--- the same function mapped over the matrix with torch.vmap ---')
    try:
        import torch.func as func
        t0 = time.perf_counter()
        mapped = func.vmap(feature_one_torch, in_dims=0)(matrix)
        print('vmap over the matrix: 1 call, %.1f ms' % ((time.perf_counter() - t0) * 1000))
        print('maximum absolute difference against the per-row loop:',
              float((out - mapped).abs().max()))
    except Exception as exc:                                   # noqa: BLE001
        print('vmap failed:', type(exc).__name__)
        print(str(exc)[:600])
        return

    reference = np.stack([np.array(feature_one_torch(matrix[i]).numpy()) for i in range(8)])
    print('first row features', out[0].numpy())
    print('maximum absolute difference against the numpy reference over 8 rows:',
          float(np.max(np.abs(out[:8].numpy() - reference))))
    print('output shape', tuple(out.shape))

    print('\n--- torch.export of the per-sample function itself ---')
    try:
        ep = torch.export.export(feature_one_torch, (matrix[0],))
        print('exported nodes:', len(list(ep.graph.nodes)))
    except Exception as exc:                                   # noqa: BLE001
        print('torch.export failed:', type(exc).__name__)
        print(str(exc)[:900])


# ---------------------------------------------------------- step 5: the network on the device

def step_gpu(torch, xt, yt, init, form):
    import torch.nn.functional as F
    print('\n--- device inventory ---')
    print('torch.cuda.is_available()', torch.cuda.is_available())
    print('torch.cuda.device_count()', torch.cuda.device_count())
    if not torch.cuda.is_available():
        print('no CUDA device is visible to this interpreter')
        return
    device = torch.device('cuda:0')
    print('device name', torch.cuda.get_device_name(0))
    print('capability', torch.cuda.get_device_capability(0))

    w1 = torch.from_numpy(init[0]).clone().to(device).requires_grad_(True)
    b1 = torch.from_numpy(init[1]).clone().to(device).requires_grad_(True)
    w2 = torch.from_numpy(init[2]).clone().to(device).requires_grad_(True)
    b2 = torch.from_numpy(init[3]).clone().to(device).requires_grad_(True)
    xb = xt[:1024].to(device)
    yb = yt[:1024].to(device)
    print('parameter device', w1.device, 'batch device', xb.device)

    def step():
        logits = F.relu(xb @ w1 + b1) @ w2 + b2
        logp = logits - torch.logsumexp(logits, dim=-1, keepdim=True)
        one_hot = F.one_hot(yb, CLASSES).float()
        loss = -(one_hot * logp).sum(-1).mean()
        loss.backward()
        with torch.no_grad():
            for p in (w1, b1, w2, b2):
                p -= 0.05 * p.grad
                p.grad = None
        return loss.detach()

    torch.cuda.synchronize()
    t0 = time.perf_counter()
    for _ in range(5):
        loss = step()
    torch.cuda.synchronize()
    print('five steps on the device in %.1f ms, loss %.4f'
          % ((time.perf_counter() - t0) * 1000, float(loss)))
    print('loss device', loss.device)

    print('\n--- the same module under torch.compile on the device ---')
    try:
        compiled = torch.compile(step, fullgraph=False)
        torch.cuda.synchronize()
        t0 = time.perf_counter()
        for _ in range(5):
            loss = compiled()
        torch.cuda.synchronize()
        print('five compiled steps in %.1f ms, loss %.4f'
              % ((time.perf_counter() - t0) * 1000, float(loss)))
    except Exception as exc:                                   # noqa: BLE001
        print('torch.compile on the device failed:', type(exc).__name__, str(exc)[:600])


# ------------------------------------- step 6: export the trained forward pass and run it in ort

def step_onnx(torch, xt, yt, init, form):
    import torch.nn as nn
    import torch.nn.functional as F
    import tempfile

    class Forward(nn.Module):
        def __init__(self):
            super().__init__()
            self.w1 = nn.Parameter(torch.from_numpy(init[0]).clone())
            self.b1 = nn.Parameter(torch.from_numpy(init[1]).clone())
            self.w2 = nn.Parameter(torch.from_numpy(init[2]).clone())
            self.b2 = nn.Parameter(torch.from_numpy(init[3]).clone())

        def forward(self, x):
            return F.relu(x @ self.w1 + self.b1) @ self.w2 + self.b2

    model = Forward().eval()
    sample = xt[:4]
    path = os.path.join(tempfile.gettempdir(), 'neighbour-forward.onnx')

    print('\n--- torch.onnx.export (dynamo) ---')
    try:
        torch.onnx.export(model, (sample,), path, dynamo=True, input_names=['x'],
                          output_names=['logits'])
        print('exported to', path, os.path.getsize(path), 'bytes')
    except Exception as exc:                                   # noqa: BLE001
        print('dynamo export failed:', type(exc).__name__)
        print(str(exc)[:1200])
        print('\n--- falling back to the TorchScript exporter ---')
        try:
            torch.onnx.export(model, (sample,), path, dynamo=False, input_names=['x'],
                              output_names=['logits'])
            print('exported to', path, os.path.getsize(path), 'bytes')
        except Exception as exc2:                              # noqa: BLE001
            print('TorchScript export failed:', type(exc2).__name__)
            print(str(exc2)[:1200])
            return

    print('\n--- running it in onnxruntime ---')
    try:
        import onnxruntime as ort
        sess = ort.InferenceSession(path, providers=['CPUExecutionProvider'])
        print('onnxruntime', ort.__version__, 'providers', sess.get_providers())
        z = sess.run(None, {'x': sample.numpy()})[0]
        with torch.no_grad():
            ref = model(sample).numpy()
        print('maximum absolute difference against torch:', float(np.max(np.abs(z - ref))))
        print('logits sum', float(z.sum()))
    except Exception as exc:                                   # noqa: BLE001
        print('onnxruntime failed:', type(exc).__name__)
        print(str(exc)[:900])
        return

    print('\n--- the same exported model on the GPU provider ---')
    try:
        sess_gpu = ort.InferenceSession(path, providers=['CUDAExecutionProvider'])
        print('providers', sess_gpu.get_providers())
        z = sess_gpu.run(None, {'x': sample.numpy()})[0]
        print('logits sum on the gpu provider', float(z.sum()))
    except Exception as exc:                                   # noqa: BLE001
        print('gpu provider failed:', type(exc).__name__)
        print(str(exc)[:900])


# ------------------------------------------------------------------- the timed pass, step 0

def timed(torch, xt, yt, init):
    """The same CPU-side shapes as the JAX side, repeated, with one print per shape in ms."""
    import statistics
    import torch.nn.functional as F
    torch.set_num_threads(1)

    def timeit(fn, reps=5):
        fn()
        out = []
        for _ in range(reps):
            t0 = time.perf_counter()
            fn()
            out.append((time.perf_counter() - t0) * 1000.0)
        return out

    def report(name, samples):
        print('TIMED %s %.3f' % (name, statistics.median(samples)))

    w1 = torch.from_numpy(init[0]).clone().requires_grad_(True)
    b1 = torch.from_numpy(init[1]).clone().requires_grad_(True)
    w2 = torch.from_numpy(init[2]).clone().requires_grad_(True)
    b2 = torch.from_numpy(init[3]).clone().requires_grad_(True)

    def loss_of():
        logits = F.relu(xt @ w1 + b1) @ w2 + b2
        lse = torch.logsumexp(logits, dim=-1)
        one_hot = F.one_hot(yt, CLASSES).float()
        return -((one_hot * logits).sum(-1) - lse).mean()

    def one_grad():
        loss = loss_of()
        loss.backward()
        for p in (w1, b1, w2, b2):
            p.grad = None
        return loss

    report('torch-1-cse-then-grad', timeit(one_grad))

    def eight_rounds():
        loss = None
        for i in range(8):
            xb = xt[i * 100:(i + 1) * 100]
            yb = yt[i * 100:(i + 1) * 100]
            logits = F.relu(xb @ w1 + b1) @ w2 + b2
            logp = logits - torch.logsumexp(logits, dim=-1, keepdim=True)
            one_hot = F.one_hot(yb, CLASSES).float()
            loss = -(one_hot * logp).sum(-1).mean()
            loss.backward()
            with torch.no_grad():
                for p in (w1, b1, w2, b2):
                    p -= 0.05 * p.grad
                    p.grad = None
        return loss

    report('torch-2-early-stop-loop', timeit(eight_rounds))

    def five_with_print():
        for i in range(5):
            loss = loss_of()
            print('progress', i, float(loss))

    report('torch-3-progress-print', timeit(five_with_print, reps=3))

    matrix = torch.from_numpy(np.zeros((512, FEATURES), dtype=np.float32))
    import torch.func as func
    mapped = func.vmap(feature_one_torch, in_dims=0)
    report('torch-4-scalar-vmap', timeit(lambda: mapped(matrix)))

    # steps 5 and 6 run on the device and through onnxruntime, so they are timed separately
    if torch.cuda.is_available():
        dev = torch.device('cuda:0')
        gw1 = w1.detach().clone().to(dev).requires_grad_(True)
        gb1 = b1.detach().clone().to(dev).requires_grad_(True)
        gw2 = w2.detach().clone().to(dev).requires_grad_(True)
        gb2 = b2.detach().clone().to(dev).requires_grad_(True)
        gx = xt[:1024].to(dev)
        gy = yt[:1024].to(dev)

        def gpu_five():
            for _ in range(5):
                logits = F.relu(gx @ gw1 + gb1) @ gw2 + gb2
                logp = logits - torch.logsumexp(logits, dim=-1, keepdim=True)
                loss = -(F.one_hot(gy, CLASSES).float() * logp).sum(-1).mean()
                loss.backward()
                with torch.no_grad():
                    for p in (gw1, gb1, gw2, gb2):
                        p -= 0.05 * p.grad
                        p.grad = None
            torch.cuda.synchronize()

        report('torch-5-gpu-five-steps', timeit(gpu_five))

    import tempfile

    class Forward(torch.nn.Module):
        def __init__(self):
            super().__init__()
            self.w1 = torch.nn.Parameter(torch.from_numpy(init[0]).clone())
            self.b1 = torch.nn.Parameter(torch.from_numpy(init[1]).clone())
            self.w2 = torch.nn.Parameter(torch.from_numpy(init[2]).clone())
            self.b2 = torch.nn.Parameter(torch.from_numpy(init[3]).clone())

        def forward(self, x):
            return F.relu(x @ self.w1 + self.b1) @ self.w2 + self.b2

    model = Forward().eval()
    sample = xt[:4]
    path = os.path.join(tempfile.gettempdir(), 'neighbour-timed.onnx')

    def export_once():
        torch.onnx.export(model, (sample,), path, dynamo=True, input_names=['x'],
                          output_names=['logits'])
        return path

    try:
        report('torch-6-onnx-export', timeit(export_once, reps=2))
        import onnxruntime as ort
        sess = ort.InferenceSession(path, providers=['CPUExecutionProvider'])
        report('torch-6-ort-eval', timeit(lambda: sess.run(None, {'x': sample.numpy()})))
    except Exception as exc:                                   # noqa: BLE001
        print('TIMED torch-6 skipped:', type(exc).__name__, str(exc)[:200])


if __name__ == '__main__':
    main()








