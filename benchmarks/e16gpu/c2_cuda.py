# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Compare C2 training on Camel Tiles and PyTorch eager CUDA using shared showcase inputs.

python benchmarks/e16gpu/c2_cuda.py --data <make_data.py output> --out <new report.json>
Add --smoke for two short pairs (including the discarded pair). See --help for the protocol.
"""
import argparse
from contextlib import nullcontext
from datetime import datetime
import hashlib
import json
import math
import os
from pathlib import Path
import random
import re
from statistics import median
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
SHOWCASE = ROOT / 'showcase' / 'c2-mlp-mnist'
sys.path.insert(0, str(ROOT / 'benchmarks'))
from common.stats import bootstrap_ci, percentile, ratio_ci


def installation(executable):
    root = executable.parents[1]
    libraries = [root / folder / name for folder in ('libs', 'lib', 'bin')
                 for name in ('libcamel.dll', 'libcamel.so', 'libcamel.dylib')]
    runtime = next((p for p in libraries if p.is_file()), None)
    if runtime is None:
        raise ValueError(f'cannot identify libcamel under {root}')
    info = root / 'build-info.json'
    build = json.loads(info.read_text(encoding='utf-8-sig'))
    files = (executable, root / 'stdlib' / 'tiles.cmo', runtime, info)
    return {
        'sha256': {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in files},
        'revision': build['revision'], 'dirty': build['dirty'], 'built_at': build['builtAt'],
        'source_fingerprint': build['fingerprint']['hash'],
    }


def camel_source(form='pipeline', phase='step', *, step_windows=False, cold_control=False):
    """Instrument the showcase's actual training loop without changing its public entry.

    `time::timed` answers seconds as a float, and that is the unit the worker protocol speaks:
    `C2_READY`, `C2_TRAIN_S` and `C2_STEP_S` carry seconds (the setup span, the whole timed
    window and each timed step). The driver's `setup_s`, `train_s` and `step_s` fields hold the
    same seconds; milliseconds appear only under names ending in `_ms` (such as `setup_ms`,
    the derived millisecond form of `setup_s`).
    """
    source = (SHOWCASE / 'train.cml').read_text(encoding='utf8')
    declarations, main = source.split('\nfunc main(', 1)
    loop = main.split('while step < steps do {\n', 1)[1].split('        (next.0, next.1, step + 1,', 1)
    if len(loop) != 2:
        raise ValueError('C2 training loop changed; inspect the timing boundaries')
    lines = [line.strip() for line in loop[0].splitlines()]
    grad_line = next(i for i, line in enumerate(lines) if line.startswith('let (value, gradient) ='))
    gather = '\n'.join(lines[:grad_line])
    derivative, update = lines[grad_line:]
    result = 'let result = (next.0, next.1, observed)'
    setup = 'let loss_with_grad = with_grad(loss)'
    ready = 'setup_s'
    forward = 'loss'
    if form == 'composed':
        def compilation(name, expr):
            return f"""let ({name}, {name}_s) = timed(func (u: int) {{
                return match {expr} ->tiles::compile {{
                    case error e => fail(e.kind, e.message)
                    case f => f
                }}
            }}, 0)"""
        setup = compilation('loss_with_grad', 'loss ->with_grad')
        ready += ' + loss_with_grad_s'
        if phase == 'forward':
            setup += '\n' + compilation('ahead', 'loss')
            ready += ' + ahead_s'
            forward = 'ahead'
    if phase == 'step':
        # Keep the original loop-carried model/state in one graph. Wrapping each
        # individual call in timed() makes the updated model escape to its caller.
        body = '\n'.join(lines)
    elif phase == 'forward':
        body = f"""{gather}
        let (observed, elapsed) = timed(func (u: int) => float {{ return {forward}<m>(x, y) }}, 0)
        {derivative}
        {update}
        {result}"""
    elif phase == 'value_and_grad':
        body = f"""{gather}
        let (reading, elapsed) = timed(func (u: int) => (float, Mlp, float) {{
            {derivative}
            return (value, gradient, observe(gradient))
        }}, 0)
        let (observed, gradient, gradient_check) = reading
        {update}
        {result}"""
    elif phase == 'backward':
        declarations += """
import { vjp } from vjp
with <x: f32[...], y: int[...]>
func objective(m: Mlp) => float { return loss<m>(x, y) }
"""
        body = f"""{gather}
        let (observed, pb) = vjp(objective)<x, y>(m)
        let (reading, elapsed) = timed(func (ct: float) => (Mlp, float) {{
            let g = pb(ct).0
            return (g, observe(g))
        }}, 1.0)
        let (gradient, gradient_check) = reading
        {update}
        {result}"""
    else:
        raise ValueError(phase)
    imports = '''
import { reshape } from tensor
import { timed } from time
import { input } from io
import tiles
'''
    if phase == 'step':
        # The pipeline's derivative is created inside the loop's enclosing graph;
        # moving it into a capture adds a gradient download on current builds.
        preparation = setup if form == 'composed' else ''
        derivative_setup = setup if form == 'pipeline' else ''
        if step_windows:
            if form != 'pipeline':
                raise ValueError('independent step windows require the pipeline form')
            return declarations + imports + camel_step_windows(body, derivative_setup, cold_control)
        return declarations + imports + '''
func start_window(setup_s: float) => int sync {
    tiles::synchronize()
    let _ = input(`C2_READY ${setup_s}\\n`)
    return 0
}

#on(host)
func finish_window(weights: Mlp, losses: float[]) => (Mlp, float[]) sync {
    tiles::synchronize()
    return (weights, losses)
}

func setup(data: string) => (Mlp, f32[...], int[...], int[...]) {
    return (load_model(data), load_npy::<f32>(data + '/train_images.npy'),
            load_npy::<i64>(data + '/train_labels.npy'), load_npy::<i64>(data + '/train_order.npy'))
}

func main(data: string, steps: int, batch: int, lr: float, checkpoint: string) sync {
    set_num_threads(1)
    let (prepared, setup_s) = timed(setup, data)
    let (model, train_x, train_labels, order) = prepared
    let rows = shape(train_x)[0]
    let batches = rows / batch
    @PREPARATION@
    let start = start_window(@READY@)
    let (training, train_s) = timed(func (u: int) {
        @DERIVATIVE@
        let (trained, final_state, final_step, losses) = (loop m = model,
            opt = initial_state(model), step = 0, losses = [] as float[] while step < steps do {
            @BODY@
            (next.0, next.1, step + 1, losses->append<value>)
        })->last_or<(model, initial_state(model), 0, [] as float[])>
        let weights: Mlp = {w1: trained.w1, b1: trained.b1, w2: trained.w2, b2: trained.b2}
        return finish_window(weights, losses)
    }, start)
    let (trained, losses) = training
    let _ = (trained->save_tree<checkpoint>)!
    println(`C2_TRAIN_S ${train_s}`)
    println(`C2_LOSSES ${losses}`)
}
'''.replace('@PREPARATION@', preparation).replace('@DERIVATIVE@', derivative_setup).replace(
            '@READY@', ready).replace('@BODY@', body.replace('\n', '\n            '))
    return declarations + imports + '''
func observe(m: Mlp) => float {
    let one = float(reshape<[-1]>(m.w1)[0]) + float(m.b1[0])
    let two = float(reshape<[-1]>(m.w2)[0]) + float(m.b2[0])
    return one + two
}

func setup(data: string) => (Mlp, OptimizerState, f32[...], int[...], int[...]) {
    let m = load_model(data)
    return (m, initial_state(m), load_npy::<f32>(data + '/train_images.npy'),
            load_npy::<i64>(data + '/train_labels.npy'), load_npy::<i64>(data + '/train_order.npy'))
}

func main(data: string, steps: int, batch: int, lr: float, checkpoint: string) sync {
    set_num_threads(1)
    let (prepared, setup_s) = timed(setup, data)
    let (model, state, train_x, train_labels, order) = prepared
    let rows = shape(train_x)[0]
    let batches = rows / batch
    @SETUP@
    let _ = input(`C2_READY ${@READY@}\\n`)
    let (trained, final_state, final_step, losses, durations) = (loop m = model, opt = state,
        step = 0, losses = [] as float[], durations = [] as float[] while step < steps do {
        @BODY@
        (result.0, result.1, step + 1, losses->append<result.2>,
         durations->append<elapsed>)
    })->last_or<(model, state, 0, [] as float[], [] as float[])>
    let _ = (trained->save_tree<checkpoint>)!
    println(`C2_STEP_S ${durations}`)
    println(`C2_LOSSES ${losses}`)
}
'''.replace('@SETUP@', setup).replace('@READY@', ready).replace('@BODY@', body)


def camel_step_windows(body, derivative_setup, cold_control):
    # Both calls execute the same training graph and continue the data cursor
    # and Adam moments from the untimed prefix.
    return '''
type TrainingPrefix = (Mlp, OptimizerState, float[])

#on(tiles::gpu(0))
func run_steps(model: Mlp, state: OptimizerState, losses: float[],
               train_x: f32[...], train_labels: int[...], order: int[...],
               first: int, end: int, batch: int, lr: float) => TrainingPrefix {
    let rows = shape(train_x)[0]
    let batches = rows / batch
    @DERIVATIVE@
    let (trained, final_state, step, values) = (loop m = model, opt = state, step = first,
        losses = losses while step < end do {
        @BODY@
        (next.0, next.1, step + 1, losses->append<value>)
    })->last_or<(model, state, first, losses)>
    return (trained, final_state, values)
}

func setup(data: string) => (Mlp, f32[...], int[...], int[...]) {
    return (load_model(data), load_npy::<f32>(data + '/train_images.npy'),
            load_npy::<i64>(data + '/train_labels.npy'), load_npy::<i64>(data + '/train_order.npy'))
}

func start_window(setup_s: float, losses: float[]) => int sync {
    tiles::synchronize()
    let _ = input(`C2_READY ${setup_s}\\n`)
    return len(losses)
}

#on(host)
func finish_window(weights: Mlp, losses: float[]) => (Mlp, float[]) sync {
    tiles::synchronize()
    return (weights, losses)
}

func finish_control(losses: float[]) => (Mlp?, float[]) sync {
    tiles::synchronize()
    return (null as Mlp?, losses)
}

func main(data: string, steps: int, warmup: int, batch: int, lr: float, checkpoint: string) sync {
    set_num_threads(1)
    let (prepared, setup_s) = timed(setup, data)
    let (model, train_x, train_labels, order) = prepared
    @MAIN@
}
'''.replace('@BODY@', body.replace('\n', '\n        ')).replace(
        '@DERIVATIVE@', derivative_setup).replace('@MAIN@', '''
    let prior = [] as float[]
    let start = start_window(setup_s, prior)
    let (training, train_s) = timed(func (u: int) => (Mlp?, float[]) {
        return finish_control(prior)
    }, start)
    println(`C2_TRAIN_S ${train_s}`)
    println(`C2_LOSSES ${training.1}`)
''' if cold_control else '''
    let (warmed, adam, prior) = run_steps(model, initial_state(model), [] as float[],
                                         train_x, train_labels, order, 0, warmup, batch, lr)
    let start = start_window(setup_s, prior)
    let (training, train_s) = timed(func (u: int) => (Mlp?, float[]) {
        if steps == 0 then {
            return finish_control(prior)
        } else {
            let (trained, _, losses) = run_steps(warmed, adam, prior,
                                                 train_x, train_labels, order,
                                                 warmup, warmup + steps, batch, lr)
            let weights: Mlp = {w1: trained.w1, b1: trained.b1, w2: trained.w2, b2: trained.b2}
            let finished = finish_window(weights, losses)
            return (finished.0 as Mlp?, finished.1)
        }
    }, start)
    let _ = match training.0 {
        case null => 0
        case trained => (trained->save_tree<checkpoint>)!
    }
    println(`C2_TRAIN_S ${train_s}`)
    println(`C2_LOSSES ${training.1}`)
''')


def torch_child(args):
    import numpy as np
    import torch
    sys.path.insert(0, str(SHOWCASE / 'baseline'))
    from train_torch import load_model, loss

    torch.set_num_threads(1)
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    torch.set_default_dtype(torch.float32)
    device = torch.device('cuda', args.device)
    torch.cuda.set_device(device)
    print('C2_TORCH ' + json.dumps({'version': torch.__version__, 'cuda': torch.version.cuda,
                                     'gpu': torch.cuda.get_device_name(device)}), flush=True)
    begin = time.perf_counter()
    data = args.data
    x, y, order = [torch.from_numpy(np.load(data / filename)) for filename in
                   ('train_images.npy', 'train_labels.npy', 'train_order.npy')]
    assert x.dtype == torch.float32 and y.dtype == order.dtype == torch.int64
    model = load_model(data)
    def setup_device():
        model.to(device)
        return torch.optim.Adam(model.parameters(), lr=args.lr)

    def snapshot():
        return {name: tensor.detach().cpu().numpy() for name, tensor in (
            ('w1', model.fc1.weight.T), ('b1', model.fc1.bias),
            ('w2', model.fc2.weight.T), ('b2', model.fc2.bias))}

    opt = setup_device() if args.phase != 'step' else None
    setup_start = begin
    losses, durations = [], []
    batches = len(x) // args.batch
    prewindow = args.prewindow

    def objective(xb, yb):
        logits = model(xb)
        return loss(logits.double() if args.step_windows else logits, yb)

    def train(first, end, measured):
        nonlocal opt
        if first < end and opt is None:
            opt = setup_device()
        for step in range(first, end):
            marker = (torch.profiler.record_function('c2.step')
                      if measured and args.torch_trace and args.phase == 'step'
                      else nullcontext())
            with marker:
                begin = time.perf_counter()
                offset = step // batches * len(x) + step % batches * args.batch
                chosen = order[offset:offset + args.batch]
                host_x, host_y = x[chosen], y[chosen]
                if args.phase in ('forward', 'value_and_grad'):
                    torch.cuda.synchronize(device)
                    begin = time.perf_counter()
                xb, yb = host_x.to(device), host_y.to(device)
                if args.phase == 'forward':
                    with torch.no_grad():
                        observed = objective(xb, yb).double().item()
                    elapsed = time.perf_counter() - begin
                value = objective(xb, yb)
                opt.zero_grad()
                if args.phase == 'backward':
                    torch.cuda.synchronize(device)
                    begin = time.perf_counter()
                value.backward()
                if args.phase in ('backward', 'value_and_grad'):
                    with torch.no_grad():
                        sum(p.grad.reshape(-1)[0].double() for p in model.parameters()).item()
                    value.detach().double().item()
                    torch.cuda.synchronize(device)
                    elapsed = time.perf_counter() - begin
                opt.step()
                if args.phase != 'forward':
                    observed = value.detach().double().item()
                if args.phase != 'step':
                    durations.append(elapsed)
                losses.append(observed)

    setup_s = time.perf_counter() - setup_start
    train(0, prewindow, False)
    torch.cuda.synchronize(device)
    print('C2_READY', setup_s if args.step_windows else time.perf_counter() - setup_start, flush=True)
    sys.stdin.readline()
    capture = (torch.profiler.profile(activities=[torch.profiler.ProfilerActivity.CPU,
                                                 torch.profiler.ProfilerActivity.CUDA])
               if args.torch_trace else nullcontext())
    whole = (torch.profiler.record_function('c2.whole_loop') if args.torch_trace and args.phase == 'step'
             else nullcontext())
    with capture as trace, whole:
        train_start = time.perf_counter()
        train(prewindow, prewindow + args.steps, True)
        if args.phase == 'step':
            weights = snapshot() if args.steps else {}
            fence = (torch.profiler.record_function('c2.closing_fence')
                     if args.torch_trace else nullcontext())
            with fence:
                torch.cuda.synchronize(device)
        train_s = time.perf_counter() - train_start
    if args.phase == 'step':
        print('C2_TRAIN_S', train_s)
    if args.torch_trace:
        trace.export_chrome_trace(str(args.torch_trace))
    if args.phase != 'step':
        weights = snapshot()
    args.checkpoint.mkdir(exist_ok=True)
    for name, array in weights.items():
        np.save(args.checkpoint / name, array)
    print('C2_STEP_S', json.dumps(durations))
    print('C2_LOSSES', json.dumps(losses))


def leg(cmd, env, steps, timeout, stderr=subprocess.STDOUT, *, prefix="C2", log_path=None,
        require_witnesses=True, observe_process=None):
    # The child flushes READY after setup and waits for our acknowledgement. Startup includes
    # process launch, imports, graph compilation and setup. The handshake precedes step timing.
    if timeout <= 0:
        raise TimeoutError('the measurement window is closed')
    begin = time.perf_counter_ns()
    with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=stderr, encoding='utf8', env=env) as child, (
        observe_process(child, cmd) if observe_process else nullcontext()
    ) as observer:
        def stop_child():
            if child.poll() is None:
                if os.name == 'nt':
                    # A Windows venv launcher can own the interpreter doing the CUDA work.
                    subprocess.run(['taskkill', '/T', '/F', '/PID', str(child.pid)],
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                else:
                    child.kill()

        deadline = threading.Timer(timeout, stop_child)
        deadline.start()
        rows = {}
        log = []
        try:
            for line in child.stdout:
                log.append(line)
                key, _, payload = line.strip().partition(' ')
                if key == prefix + '_READY':
                    rows['startup_ms'] = (time.perf_counter_ns() - begin) / 1e6
                    rows['setup_s'] = float(payload)
                    rows['setup_ms'] = rows['setup_s'] * 1e3
                    child.stdin.write('\n')
                    child.stdin.flush()
                elif key in (prefix + '_STEP_S', prefix + '_TRAIN_S', prefix + '_LOSSES', prefix + '_WITNESSES', prefix + '_TORCH', 'TILES_PLACEMENT'):
                    if key == 'TILES_PLACEMENT':
                        rows.setdefault('placements', []).append(json.loads(payload))
                    else:
                        rows[key[len(prefix) + 1:].lower()] = json.loads(payload)
            if child.wait() or 'startup_ms' not in rows or ('train_s' not in rows and len(rows.get('step_s', [])) != steps):
                raise RuntimeError(''.join(log)[-16000:])
        finally:
            if log_path is not None:
                log_path.write_text(''.join(log), encoding='utf8')
            deadline.cancel()
            stop_child()
    witnesses = rows.get('witnesses', [])
    if (len(rows['losses']) != steps or (require_witnesses and len(witnesses) != steps)
            or ('train_s' in rows and rows['train_s'] <= 0)
            or not all(math.isfinite(x) for x in rows['losses'] + witnesses)):
        raise ValueError(rows)
    if observer:
        rows['process_metrics'] = observer.metrics()
    return rows


def timed_windows(row, warmup, minimum_ms):
    """Pool consecutive synchronized steps until both legs cover the target interval."""
    first = 1 + warmup
    sums = {k: 0 for k in ('camel', 'torch') if k in row}
    windows = []
    for i in range(first, len(row[next(iter(sums))]['step_s'])):
        for k in sums:
            sums[k] += row[k]['step_s'][i]
        if min(sums.values()) >= minimum_ms / 1e3:
            count = i + 1 - first
            windows.append(dict(first_step=first, steps=count,
                                total_ms={k: v * 1e3 for k, v in sums.items()},
                                ms_per_step={k: v * 1e3 / count for k, v in sums.items()}))
            first, sums = i + 1, dict.fromkeys(sums, 0)
    if not windows:
        raise ValueError(f'no complete {minimum_ms} ms window on both backends; increase --steps')
    return windows


def report_distribution(values, seed):
    lo, hi = bootstrap_ci(values, seed=seed)
    return dict(median_ms=median(values), min_ms=min(values), p95_ms=percentile(values, 95),
                median_ci95_ms=[lo, hi])


def check_parameters(camel_dir, torch_dir, initial_dir, atol, rtol):
    import numpy as np
    errors = {}
    changed = False
    for name in ('w1', 'b1', 'w2', 'b2'):
        a, b, start = [np.load(p / (name + '.npy'), allow_pickle=False)
                       for p in (camel_dir, torch_dir, initial_dir)]
        if any(x.shape != start.shape or x.dtype != np.float32 or not np.isfinite(x).all()
               for x in (a, b, start)):
            raise ValueError('invalid checkpoint array: ' + name)
        np.testing.assert_allclose(a, b, atol=atol, rtol=rtol, err_msg=name)
        changed |= bool(np.any(a != start) and np.any(b != start))
        errors[name] = float(np.abs(a - b).max())
    if not changed:
        raise ValueError('neither checkpoint demonstrates an Adam update on a common leaf')
    return errors


def torch_window_work(events, marker, count):
    """Attribute CUDA calls and actual transfer bytes to their initiating host step."""
    spans = sorted((e for e in events if e.get('name') == marker
                    and e.get('cat') == 'user_annotation'), key=lambda e: e['ts'])
    if len(spans) != count:
        raise ValueError(f'incomplete PyTorch trace for {marker}')
    # Correlation IDs connect GPU memcpy events (which can finish outside the
    # marked interval) to the runtime/driver calls that issued them.
    copies = [e for e in events if e.get('cat') == 'gpu_memcpy']
    last = spans[-1]
    issued = [e for e in events if e.get('cat') in ('cuda_runtime', 'cuda_driver')
              and e['pid'] == last['pid'] and last['ts'] <= e['ts'] < last['ts'] + last['dur']]
    waits = [e['name'] for e in issued if re.match(
        r'^(?:cu|cuda)(?:Ctx|Device|Event|Stream)Synchronize(?:_|$)', e['name'])]
    ids = {e.get('args', {}).get('correlation') for e in issued}
    work = {'syncs': len(waits), 'wait_apis': waits}
    for direction, key in [('HtoD', 'to_device_bytes'), ('DtoH', 'to_host_bytes')]:
        work[key] = sum(c['args']['bytes'] for c in copies if c['args']['correlation'] in ids
                        and 'Memcpy ' + direction in c['name'])
    return work


def independent_window_traffic(manifest, args, measured, fences, camel_losses,
                               control, control_fences, control_losses,
                               events, torch_losses, control_events, torch_control_losses):
    keys = ('to_device_bytes', 'to_host_bytes', 'syncs')
    reasons = []
    if fences != 2 or control_fences != 2:
        reasons.append('Camel measured and control did not each observe two explicit fences')
    if list(control_losses) != list(camel_losses[:args.prewindow]):
        reasons.append('Camel measured and control warmup losses differ')
    if list(torch_control_losses) != list(torch_losses[:args.prewindow]):
        reasons.append('PyTorch measured and control warmup losses differ')
    try:
        torch = torch_window_work(events, 'c2.whole_loop', 1)
        torch_control = torch_window_work(control_events, 'c2.whole_loop', 1)
        torch_close = torch_window_work(events, 'c2.closing_fence', 1)
        torch_control_close = torch_window_work(control_events, 'c2.closing_fence', 1)
    except (KeyError, ValueError):
        torch, torch_control, torch_close, torch_control_close = {}, {}, {}, {}
        reasons.append('PyTorch whole-window or closing-fence CUDA trace incomplete')
    torch_has_kernels = any(e.get('cat') == 'kernel' for e in events)
    torch_fences_verified = torch_close.get('syncs') == 1 and torch_control_close.get('syncs') == 1
    if not torch_fences_verified:
        reasons.append('PyTorch closing-fence attribution incomplete')
    if torch_control and any(torch_control[k] != expected for k, expected in
                             (('syncs', 1), ('to_device_bytes', 0), ('to_host_bytes', 0))):
        reasons.append('PyTorch control must contain only its measured closing fence')
    if not args.prewindow and any(control[k] != expected for k, expected in
                                  (('syncs', 2), ('to_device_bytes', 0), ('to_host_bytes', 0),
                                   ('kernels', 0), ('compiles', 0))):
        reasons.append('Camel cold control must contain only its two explicit fences')
    camel = {key: measured[key] - control[key] + (key == 'syncs') for key in keys}
    if min(camel.values()) < 0:
        reasons.append('negative Camel measured minus control traffic')
    if measured['kernels'] <= control['kernels'] or not torch_has_kernels:
        reasons.append('CUDA kernels unverified in one or both windows')
    compile_delta = measured['compiles'] - control['compiles']
    if compile_delta < 0 or (args.prewindow and compile_delta != 0):
        reasons.append('additional or inconsistent Camel compilation in warmed window')
    parameter_bytes = sum(4 * math.prod(entry['shape']) for entry in manifest['init'].values())
    logical = dict(to_device_bytes=parameter_bytes * (not args.prewindow) +
                   args.steps * args.batch * (4 * manifest['features'] + 8),
                   to_host_bytes=parameter_bytes + 8 * args.steps)
    torch_verified = torch_has_kernels and torch_fences_verified
    return dict(camel=camel, torch=torch if torch_verified else {},
                torch_unverified_observations={} if torch_verified else torch,
                logical_payload=logical, parameter_bytes=parameter_bytes,
                differences={key: camel[key] - torch[key] for key in keys} if torch_verified else {},
                camel_control=control, camel_nvrtc_compile_delta=compile_delta,
                camel_explicit_fences=dict(measured=fences, control=control_fences),
                torch_control=torch_control, torch_closing_fence=torch_close,
                reasons=reasons)


def compare(args, observe_process=None):
    if not args.out or args.out.exists():
        raise ValueError('--out must name a new report')
    manifest = json.loads((args.data / 'manifest.json').read_text())
    # Manifest hashes identify what both children actually read. No data are regenerated during a trial.
    for name in ('train_images.npy', 'train_labels.npy', 'train_order.npy'):
        if hashlib.sha256((args.data / name).read_bytes()).hexdigest() != manifest['files'][name]['sha256']:
            raise ValueError(f'data did not match manifest: {name}')
    for name, record in manifest['init'].items():
        if hashlib.sha256((args.data / 'init' / f'{name}.npy').read_bytes()).hexdigest() != record['sha256']:
            raise ValueError(f'initial weights did not match manifest: {name}')
    batches = manifest['train'] // args.batch
    if not batches or args.steps + args.prewindow > batches * manifest['epochs']:
        raise ValueError('the requested rows or steps exceed the saved epoch permutations')
    sys.path.insert(0, str(SHOWCASE))
    from compare import PROFILES
    workload = PROFILES[args.workload_profile]
    standard_shape = (manifest['train'], manifest['val'], args.batch) == (
        workload['train'], workload['val'], workload['batch'])
    if not args.smoke and not standard_shape:
        raise ValueError(f'data or batch differs from showcase profile {args.workload_profile}: {workload}')
    def run_leg(cmd, env, steps, stderr=subprocess.STDOUT):
        remaining = args.timeout
        if args.stop_before is not None:
            remaining = min(remaining, args.stop_before.timestamp() - time.time())
        return leg(cmd, env, steps, remaining, stderr, require_witnesses=False,
                   observe_process=observe_process)
    args.camel = args.camel.resolve()
    measured_installation = installation(args.camel)
    env = dict(os.environ, CAMEL_HOME=str(args.camel.parents[1]))
    env['PATH'] = str(args.camel.parent) + os.pathsep + env['PATH']
    if args.quiet_window_confirmed:
        env.pop('CAMEL_STD_LIB', None)
        env.pop('CAMEL_PACKAGES', None)
    env['NVIDIA_TF32_OVERRIDE'] = '0'
    args.out.parent.mkdir(parents=True, exist_ok=True)
    raw = []
    partial = args.out.with_suffix('.partial.json')
    if partial.exists():
        raise ValueError(f'existing partial report at {partial}')
    unavailable = {}
    engines = ['camel', 'torch']
    with tempfile.TemporaryDirectory(dir=args.out.parent.resolve()) as scratch:
        case = Path(scratch, 'c2_timed.cml')
        warmed = args.step_windows and args.prewindow > 0
        case.write_text(camel_source(args.form, args.phase, step_windows=warmed), encoding='utf8')
        cuda = [str(args.camel), '--devices', str(args.device), '-t', '1']
        for k in ('data', 'steps', 'batch', 'lr'):
            cuda += ['--arg', f'{k}={getattr(args, k)}']
        if warmed:
            cuda += ['--arg', f'warmup={args.prewindow}']
        saved = {engine: Path(scratch, engine + '-checkpoint') for engine in engines}
        cuda += ['--arg', 'checkpoint=' + str(saved['camel'])]
        pipeline = ['std::macro'] + (['tiles::compile'] if args.form == 'pipeline' else []) + ['std::fvm']
        cuda += [str(case), *pipeline]
        torch_cmd = [str(args.torch_python), str(Path(__file__).resolve()), '--torch-child',
                     '--data', str(args.data), '--device', str(args.device), '--steps',
                     str(args.steps), '--batch', str(args.batch), '--lr', str(args.lr), '--phase', args.phase,
                     '--checkpoint', str(saved['torch'])]
        if args.step_windows:
            torch_cmd += ['--step-windows', '--prewindow', str(args.prewindow)]
        commands = {'camel': cuda, 'torch': torch_cmd}
        first = random.Random(args.seed).choice(['camel', 'torch'])
        order = [first, next(k for k in commands if k != first)]
        for i in range(args.trials + 1):
            row = {'pair': i, 'discarded': i == 0, 'order': [k for k in order if k not in unavailable]}
            for k in order:
                if k in unavailable:
                    continue
                print(f'pair {i}/{args.trials} {k}', flush=True)
                try:
                    row[k] = run_leg(commands[k], env, args.steps + args.prewindow)
                except RuntimeError as exc:
                    diagnostic = str(exc)
                    if (i == 0 and k == 'camel' and args.phase == 'backward'
                            and 'MacroEvaluationFailed' in diagnostic
                            and 'no forward rule for `nn:softmax_cross_entropy_labels`' in diagnostic):
                        unavailable[k] = diagnostic
                        engines.remove(k)
                        continue
                    raise
                if args.phase == 'step':
                    row[k]['whole_loop_ms'] = row[k]['train_s'] * 1e3
                else:
                    row[k]['first_ms'] = row[k]['step_s'][0] * 1e3
                checkpoint = {'status': 'incomplete', 'dataset_id': manifest['dataset_id'],
                              'phase': args.phase, 'form': args.form, 'pairs': [*raw, row]}
                partial.write_text(json.dumps(checkpoint) + '\n', encoding='utf8')
            if len(engines) == 2:
                for step, (a, b) in enumerate(zip(row['camel']['losses'], row['torch']['losses'])):
                    if not math.isclose(a, b, abs_tol=args.atol, rel_tol=args.rtol):
                        raise ValueError(f'pair {i} step {step} loss: Camel {a}, PyTorch {b}')
                row['final_parameter_max_abs_error'] = check_parameters(
                    saved['camel'], saved['torch'], args.data / 'init', args.atol, args.rtol)
            if args.phase != 'step':
                row['windows'] = timed_windows(row, args.warmup, 0 if args.smoke else 10)
                for k in engines:
                    per_step = [w['ms_per_step'][k] for w in row['windows']]
                    row[k]['steady_ms'] = median(per_step)
                    row[k]['fastest_window_ms_per_step'] = min(per_step)
            raw.append(row)
            order.reverse()
        audit = None
        if 'camel' in engines:
            audit_cmd = ['steps=1' if token.startswith('steps=') else token for token in cuda]
            vendor_log = Path(scratch, 'cublas.log')
            audit_env = dict(env, CUBLAS_LOGINFO_DBG='1', CUBLAS_LOGDEST_DBG='stderr')
            with vendor_log.open('wb') as log_stream:
                evidence = run_leg(audit_cmd, audit_env, 1 + args.prewindow, log_stream)
            calls = re.findall(r'function[^\n]*\bcublasGemmEx\b[^\n]*called',
                               vendor_log.read_text(errors='replace'), re.I)
            audit = {'steps': 1, 'gemm_ex_calls': len(calls),
                     'placements': evidence.get('placements', [])}
        traffic = None
        if args.profile_camel and 'camel' in engines:
            # Keep instrumentation out of all reported timings. Profile equal-length children;
            # Camel counts the entire run including setup. Kineto starts at the first input gather.
            profile_exe = args.profile_camel.resolve()
            profile_installation = installation(profile_exe)
            profile_env = dict(env, CAMEL_HOME=str(profile_exe.parents[1]),
                               PATH=str(profile_exe.parent) + os.pathsep + env['PATH'])
            def read_device_work(steps):
                path = Path(scratch, f'cuda-profile-{steps}.json')
                profile_args = [f'steps={steps}' if arg.startswith('steps=') else arg
                                for arg in cuda[1:-len(pipeline)]]
                if args.step_windows and not warmed and steps == 0:
                    # Keep the measured one-step graph identical to the original
                    # whole-loop case. A separate empty control proves that the
                    # fixed fences account for the two unmeasured waits.
                    control_source = Path(scratch, 'c2_cold_control.cml')
                    control_source.write_text(camel_source(args.form, args.phase, step_windows=True,
                                                           cold_control=True), encoding='utf8')
                    profile_args[-1:] = ['--arg', 'warmup=0', str(control_source)]
                cmd = [str(profile_exe), *profile_args, 'std::profile', f'json={path}', *pipeline]
                reading = run_leg(cmd, profile_env, steps + args.prewindow)
                if not path.exists():
                    raise ValueError('--profile-camel must name a profiling build')
                profile = json.loads(path.read_text())
                counters = profile['device_work']
                if steps and counters['kernels'] < 1:
                    raise ValueError(f'Camel profile recorded no device kernels: {counters}')
                fences = sum(r['calls'] for r in profile.get('operator_rows', [])
                             if r['uri'] == 'tiles:synchronize' and r['device'] == 'cuda')
                return counters, fences, reading['losses']

            work, fences, camel_losses = read_device_work(args.steps)
            chrome = Path(scratch, 'torch-trace.json')
            torch_reading = run_leg([*torch_cmd, '--torch-trace', str(chrome)], env,
                                    args.steps + args.prewindow)
            copies = {'HtoD': [], 'DtoH': [], 'DtoD': []}
            events = json.loads(chrome.read_text(encoding='utf8'))['traceEvents']
            for event in events:
                name = event.get('name', '')
                for direction in copies:
                    if 'Memcpy ' + direction in name and event.get('cat') == 'gpu_memcpy':
                        size = event.get('args', {}).get('bytes')
                        if isinstance(size, int):
                            copies[direction].append(size)
            traffic = {'camel_installation': profile_installation,
                       'camel_whole_process': work, 'torch_training_only_copy_sizes_bytes': copies,
                       'torch_cuda_copies_observed': bool(copies['HtoD'])}
            if args.step_windows:
                control, control_fences, control_losses = read_device_work(0)
                torch_control_trace = Path(scratch, 'torch-control.json')
                torch_control_cmd = list(torch_cmd)
                torch_control_cmd[torch_control_cmd.index('--steps') + 1] = '0'
                torch_control_reading = run_leg(
                    [*torch_control_cmd, '--torch-trace', str(torch_control_trace)], env, args.prewindow)
                control_events = json.loads(torch_control_trace.read_text(encoding='utf8'))['traceEvents']
                traffic['whole_loop'] = independent_window_traffic(
                    manifest, args, work, fences, camel_losses, control, control_fences, control_losses,
                    events, torch_reading['losses'], control_events, torch_control_reading['losses'])
                evidence_dir = args.out.with_suffix('.audit')
                evidence_dir.mkdir()
                for name in (f'cuda-profile-{args.steps}.json', 'cuda-profile-0.json',
                             'torch-trace.json', 'torch-control.json', 'cublas.log'):
                    (evidence_dir / name).write_bytes(Path(scratch, name).read_bytes())
                traffic['audit_files'] = str(evidence_dir)
            elif args.phase == 'step' and args.form == 'pipeline':
                # Host setup reads NPY files. The only device call outside time::timed
                # is start_window's fence. The post-timer writer receives host arrays.
                window = {key: work[key] for key in ('syncs', 'to_device_bytes', 'to_host_bytes')}
                window['syncs'] -= 1
                torch_window = torch_window_work(events, 'c2.whole_loop', 1)
                transfer = sum(4 * math.prod(entry['shape']) for entry in manifest['init'].values())
                expected = {'to_device_bytes': transfer + args.steps * args.batch * (4 * manifest['features'] + 8),
                            'to_host_bytes': transfer + 8 * args.steps}
                traffic['whole_loop'] = dict(camel=window, torch=torch_window,
                    camel_outside_window={'syncs': 1, 'to_device_bytes': 0, 'to_host_bytes': 0},
                    logical_payload=expected, parameter_bytes=transfer,
                    differences={key: window[key] - torch_window[key] for key in window})
            if args.phase == 'step' and args.steps > 1 and not args.step_windows:
                shorter, _, _ = read_device_work(args.steps - 1)
                fields = ('transfers', 'to_host_bytes', 'to_device_bytes', 'kernels', 'syncs', 'compiles')
                traffic['camel_last_step'] = {
                    'shorter_run_steps': args.steps - 1,
                    'shorter_run_counters': {k: shorter[k] for k in fields},
                    'process_counter_difference': {k: work[k] - shorter[k] for k in fields},
                }
                torch_work = torch_window_work(events, 'c2.step', args.steps)
                traffic['torch_last_step'] = torch_work
                camel_work = traffic['camel_last_step']['process_counter_difference']
                traffic['last_step_mismatches'] = [
                    k for k in ('to_device_bytes', 'to_host_bytes', 'syncs') if camel_work[k] != torch_work[k]]
            if installation(profile_exe) != profile_installation:
                raise ValueError('profiling installation changed during measurement')
    summary = {}
    metrics = ['startup_ms', 'setup_ms']
    metrics.extend(['whole_loop_ms'] if args.phase == 'step' else ['first_ms', 'steady_ms'])
    for metric in metrics:
        series = {k: [row[k][metric] for row in raw[1:]] for k in engines}
        summary[metric] = {k: report_distribution(v, args.seed) for k, v in series.items()}
        if len(engines) == 2 and args.phase != 'step' and not args.smoke:
            ratio, low, high = ratio_ci(series['camel'], series['torch'], paired=True, seed=args.seed)
            summary[metric]['camel_over_torch'] = dict(ratio=ratio, ci95=[low, high])
    steady_distribution = {}
    for k in engines if args.phase != 'step' else []:
        steady = [seconds * 1e3 for row in raw[1:] for seconds in row[k]['step_s'][1 + args.warmup:]]
        steady_distribution[k] = dict(n=len(steady), min_ms=min(steady), p25_ms=percentile(steady, 25),
                                      median_ms=median(steady), p75_ms=percentile(steady, 75),
                                      p95_ms=percentile(steady, 95), max_ms=max(steady))
    if installation(args.camel) != measured_installation:
        raise ValueError('Camel installation changed during measurement')
    report = dict(dataset=manifest, workload_profile=args.workload_profile if standard_shape else 'custom_smoke',
                  installation=measured_installation,
                  loss_dtype={'logits': 'float32', 'camel_label_ce_reduction': 'float64',
                              'torch_cross_entropy_compute': 'float64' if args.step_windows else 'float32',
                              'torch_cross_entropy_result': 'float64' if args.step_windows else 'float32',
                              'host_observation': 'float64'},
                  installation_verification='matched before and after measurement',
                  showcase_defaults=workload, unavailable=unavailable, cuda_audit=audit,
                  step_comparability=(whole_loop_boundary(args.steps, traffic, args.prewindow)
                                      if args.phase == 'step' else None),
                  status=('smoke' if args.smoke else 'completed_whole_loop_only' if args.phase == 'step'
                          else 'quiet_window' if args.quiet_window_confirmed else 'preliminary_not_quiet'),
                  fastest_retained_window_ms_per_step={
                      k: min(row[k]['fastest_window_ms_per_step'] for row in raw[1:])
                      for k in engines if args.phase != 'step'}, camel_sha256=measured_installation['sha256']['bin/' + args.camel.name],
                  c2_source_sha256=hashlib.sha256((SHOWCASE / 'train.cml').read_bytes()).hexdigest(),
                  args={k: str(v) if isinstance(v, (datetime, Path)) else v for k, v in vars(args).items()},
                  boundary={
                      'step': 'whole stateful training loop; device synchronized before timing and before timer stop, checkpoint after loop',
                      'forward': 'gathered host minibatch to host scalar loss, including H2D; optimizer and extra training pass outside the interval',
                      'value_and_grad': 'gathered host minibatch through H2D, forward and parameter derivatives; host loss and four gradient leaves, optimizer outside',
                      'backward': 'prepared forward tape; only pullback/backward plus host gradient observation'
                  }[args.phase],
                  transfers='Both begin with host images/labels (f32/i64); PyTorch keeps weights and optimizer on CUDA. '
                            'Camel uses the placements of the showcase, including its actual model/state boundary copies.',
                  logical_batch_payload_bytes=args.batch * (4 * manifest['features'] + 8),
                  cuda_evidence=('unavailable' if audit is None else
                                 'cuBLAS call' if audit['gemm_ex_calls'] else
                                 'profiled kernels' if traffic else 'no kernel observation'),
                  transfer_counters=traffic, steady_step_distribution=steady_distribution,
                  cuda_visible_devices=env.get('CUDA_VISIBLE_DEVICES'), summary=summary, pairs=raw)
    args.out.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    partial.unlink()
    return report


def whole_loop_boundary(steps, traffic, prewindow=0):
    window = traffic.get('whole_loop') if traffic else None
    reasons = []
    if not window:
        reasons.append('complete-window counters unavailable')
    else:
        reasons.extend(window.get('reasons', []))
        for key, difference in window['differences'].items():
            if difference:
                reasons.append(f'whole-loop {key} differs by {difference} (Camel minus PyTorch)')
        for key, required in window['logical_payload'].items():
            if any(window[engine].get(key, -1) < required for engine in ('camel', 'torch')):
                reasons.append(f'incomplete whole-loop {key} payload')
    return dict(
        whole_loop_completed=True, whole_loop_comparable=not reasons, reasons=reasons,
        measured_window=('updates after untimed warmup' if prewindow else
                         'one cold update' if steps == 1 else 'cold and subsequent updates together'),
        steady_window_isolated=prewindow > 0,
        clocks={'camel_train_s': 'time::timed (steady_clock), seconds, ending after tiles::synchronize',
                'torch_train_s': 'perf_counter, seconds, ending after torch.cuda.synchronize'},
        last_step_mismatches=traffic.get('last_step_mismatches') if traffic else None)


def compare_step_windows(args, observe_process=None):
    if not args.out or args.out.exists():
        raise ValueError('--out must name a new report')
    report = dict(status='smoke' if args.smoke else 'preflight', windows={},
                  quiet_window_confirmed=args.quiet_window_confirmed)
    reasons = [] if args.quiet_window_confirmed else ['quiet window not confirmed by operator']
    args.out.parent.mkdir(parents=True, exist_ok=True)
    for kind, count, prewindow in [('cold', 1, 0), ('steady', args.steps, args.warmup)]:
        path = args.out.with_name(f'{args.out.stem}.{kind}.json')
        child = argparse.Namespace(**{**vars(args), 'steps': count, 'prewindow': prewindow, 'out': path})
        window = compare(child, observe_process=observe_process)
        retained = [p for p in window['pairs'] if not p['discarded']]
        if not args.smoke and kind == 'steady' and any(
                min(p[engine]['whole_loop_ms'] for engine in ('camel', 'torch')) < 10 for p in retained):
            reasons.append('steady measured interval shorter than 10 ms on one or both engines')
        for reason in window['step_comparability']['reasons']:
            reasons.append(f'{kind}: {reason}')
        if not window['cuda_audit'] or not window['cuda_audit']['gemm_ex_calls']:
            reasons.append(f'{kind}: no cuBLAS execution observed in audit')
        report['windows'][kind] = dict(
            report=str(path), timed_steps=count, untimed_warmup_steps=prewindow,
            startup_ms=window['summary']['startup_ms'] if kind == 'cold' else None,
            window_ms=window['summary']['whole_loop_ms'],
            per_step_ms={e: report_distribution([p[e]['whole_loop_ms'] / count for p in retained], args.seed)
                         for e in ('camel', 'torch')},
            traffic=window['transfer_counters']['whole_loop'] if window['transfer_counters'] else None)
        report['formal_blockers'] = reasons
        args.out.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    if not args.smoke:
        report['status'] = 'ineligible' if reasons else 'measured_boundaries_match'
        args.out.write_text(json.dumps(report, indent=2) + '\n', encoding='utf8')
    print(args.out)
    return report


def main(argv=None, observe_process=None):
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--data', type=Path, required=True)
    p.add_argument('--out', type=Path)
    p.add_argument('--stop-before', type=datetime.fromisoformat, help='local ISO date/time to stop all children')
    p.add_argument('--workload-profile', choices=['small', 'standard', 'full'], default='standard')

    p.add_argument('--camel', type=Path, default=ROOT / 'out/latest/bin' / ('camel.exe' if os.name == 'nt' else 'camel'))
    p.add_argument('--torch-python', type=Path, default=Path(sys.executable))
    p.add_argument('--timeout', type=int, default=600, help='maximum seconds for one child')
    p.add_argument('--profile-camel', type=Path, help='optional separate profile build for untimed CUDA traffic counters')
    p.add_argument('--torch-trace', type=Path, help=argparse.SUPPRESS)
    p.add_argument('--checkpoint', type=Path, help=argparse.SUPPRESS)
    p.add_argument('--device', type=int, default=0, help='logical GPU ordinal after CUDA_VISIBLE_DEVICES')
    p.add_argument('--form', choices=['pipeline', 'composed'], default='pipeline')
    p.add_argument('--phase', choices=['step', 'forward', 'value_and_grad', 'backward'], default='step')
    p.add_argument('--batch', type=int, help='defaults to the selected showcase profile batch')
    p.add_argument('--lr', type=float, default=0.001)
    p.add_argument('--steps', type=int,
                   help='steps per process, or timed steady updates with --step-windows (default 129)')
    p.add_argument('--warmup', type=int,
                   help='additional warmup steps, or untimed prefix with --step-windows (default 4)')
    p.add_argument('--step-windows', action='store_true',
                   help='pipeline step: measure independent one-step cold and warmed steady windows')
    p.add_argument('--prewindow', type=int, default=0, help=argparse.SUPPRESS)
    p.add_argument('--trials', type=int, help='retained fresh-process pairs, 10 or more outside smoke')
    p.add_argument('--seed', type=int, default=20261203)
    p.add_argument('--atol', type=float, default=1e-4)
    p.add_argument('--rtol', type=float, default=1e-4)
    p.add_argument('--quiet-window-confirmed', action='store_true',
                   help='record the operator-confirmed quiet window; default is preliminary_not_quiet')
    p.add_argument('--smoke', action='store_true', help='one discarded and one retained pair; checks operation only')
    p.add_argument('--torch-child', action='store_true', help=argparse.SUPPRESS)
    args = p.parse_args(argv)
    args.data = args.data.resolve()
    args.steps = args.steps if args.steps is not None else (3 if args.smoke else 129)
    args.warmup = args.warmup if args.warmup is not None else (1 if args.smoke else 4)
    args.trials = args.trials if args.trials is not None else (1 if args.smoke else 10)
    if args.torch_child:
        return torch_child(args)
    if args.batch is None:
        sys.path.insert(0, str(SHOWCASE))
        from compare import PROFILES
        args.batch = PROFILES[args.workload_profile]['batch']
    if args.trials < (1 if args.smoke else 10) or args.batch < 1 or args.steps < 1 or (args.phase != 'step' and not 0 <= args.warmup < args.steps - 1):
        p.error('need positive batch, retained trials, and a step after the first and warmup steps')
    if args.step_windows:
        if args.phase != 'step' or args.form != 'pipeline' or args.warmup < 1:
            p.error('--step-windows needs the pipeline step phase and at least one warmup step')
        return compare_step_windows(args, observe_process=observe_process)
    return compare(args, observe_process=observe_process)


if __name__ == '__main__':
    main()
