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


def camel_source(form='pipeline', phase='step'):
    """Instrument the showcase's actual training loop without changing its public entry."""
    source = (SHOWCASE / 'train.cml').read_text(encoding='utf8')
    declarations, main = source.split('\nfunc main(', 1)
    loop = main.split('while step < steps do {\n', 1)[1].split('        (next.0, next.1, step + 1,', 1)
    if len(loop) != 2:
        raise ValueError('C2 training loop changed; inspect the timing boundaries')
    lines = [line.strip() for line in loop[0].splitlines()]
    grad_line = next(i for i, line in enumerate(lines) if line.startswith('let (value, gradient) ='))
    gather = '\n'.join(lines[:grad_line])
    derivative, update = lines[grad_line:]
    result = 'let result = (next.0, next.1, observed, observe(next.0))'
    setup = 'let loss_with_grad = with_grad(loss)'
    ready = 'setup_ns'
    forward = 'loss'
    if form == 'composed':
        def compilation(name, expr):
            return f"""let ({name}, {name}_ns) = timed(func (u: int) {{
                return match {expr} ->tiles::compile {{
                    case error e => fail(e.kind, e.message)
                    case f => f
                }}
            }}, 0)"""
        setup = compilation('loss_with_grad', 'loss ->with_grad')
        ready += ' + loss_with_grad_ns'
        if phase == 'forward':
            setup += '\n' + compilation('ahead', 'loss')
            ready += ' + ahead_ns'
            forward = 'ahead'
    if phase == 'step':
        body = f"""let (result, elapsed) = timed(func (step: int) => (Mlp, OptimizerState, float, float) {{
            {gather}
            {derivative}
            {update}
            return (next.0, next.1, value, observe(next.0))
        }}, step)"""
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
    return declarations + '''
import { reshape } from tensor
import { timed } from time
import { input } from io
import tiles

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

func main(data: string, steps: int, batch: int, lr: float) sync {
    set_num_threads(1)
    let (prepared, setup_ns) = timed(setup, data)
    let (model, state, train_x, train_labels, order) = prepared
    let rows = shape(train_x)[0]
    let batches = rows / batch
    @SETUP@
    let _ = input(`C2_READY ${@READY@}\\n`)
    let (trained, final_state, final_step, losses, durations, witnesses) = loop m = model, opt = state,
        step = 0, losses = [] as float[], durations = [] as int[], witnesses = [] as float[] while step < steps do {
        @BODY@
        (result.0, result.1, step + 1, losses->append<result.2>,
         durations->append<elapsed>, witnesses->append<result.3>)
    }
    println(`C2_NS ${durations}`)
    println(`C2_LOSSES ${losses}`)
    println(`C2_WITNESSES ${witnesses}`)
}
'''.replace('@SETUP@', setup).replace('@READY@', ready).replace('@BODY@', body)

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
    begin = time.perf_counter_ns()
    data = args.data
    x, y, order = [torch.from_numpy(np.load(data / filename)) for filename in
                   ('train_images.npy', 'train_labels.npy', 'train_order.npy')]
    assert x.dtype == torch.float32 and y.dtype == order.dtype == torch.int64
    model = load_model(data).to(device)
    opt = torch.optim.Adam(model.parameters(), lr=args.lr)
    torch.cuda.synchronize(device)
    print('C2_READY', time.perf_counter_ns() - begin, flush=True)
    sys.stdin.readline()
    losses, durations, witnesses = [], [], []
    batches = len(x) // args.batch
    capture = (torch.profiler.profile(activities=[torch.profiler.ProfilerActivity.CPU,
                                                       torch.profiler.ProfilerActivity.CUDA])
               if args.torch_trace else nullcontext())
    with capture as trace:
        for step in range(args.steps):
            begin = time.perf_counter_ns()
            offset = step // batches * len(x) + step % batches * args.batch
            chosen = order[offset:offset + args.batch]
            host_x, host_y = x[chosen], y[chosen]
            if args.phase in ('forward', 'value_and_grad'):
                torch.cuda.synchronize(device)
                begin = time.perf_counter_ns()
            xb, yb = host_x.to(device), host_y.to(device)
            if args.phase == 'forward':
                with torch.no_grad():
                    observed = loss(model(xb), yb).item()
                elapsed = time.perf_counter_ns() - begin
            value = loss(model(xb), yb)
            opt.zero_grad()
            if args.phase == 'backward':
                torch.cuda.synchronize(device)
                begin = time.perf_counter_ns()
            value.backward()
            if args.phase in ('backward', 'value_and_grad'):
                with torch.no_grad():
                    sum(p.grad.reshape(-1)[0].double() for p in model.parameters()).item()
                value.item()
                torch.cuda.synchronize(device)
                elapsed = time.perf_counter_ns() - begin
            opt.step()
            # Read one scalar from every updated parameter block before ending the step.
            # The reduction and D2H read depend on all four updates on the training stream.
            with torch.no_grad():
                witness = sum(p.reshape(-1)[0].double() for p in model.parameters()).item()
            if args.phase != 'forward':
                observed = value.item()
            torch.cuda.synchronize(device)
            if args.phase == 'step':
                elapsed = time.perf_counter_ns() - begin
            durations.append(elapsed)
            losses.append(observed)
            witnesses.append(witness)
    if args.torch_trace:
        trace.export_chrome_trace(str(args.torch_trace))
    print('C2_NS', json.dumps(durations))
    print('C2_LOSSES', json.dumps(losses))
    print('C2_WITNESSES', json.dumps(witnesses))


def leg(cmd, env, steps, timeout, stderr=subprocess.STDOUT, *, prefix="C2", log_path=None):
    # The child flushes READY after setup and waits for our acknowledgement. Startup includes
    # process launch, imports, graph compilation and setup. The handshake precedes step timing.
    if timeout <= 0:
        raise TimeoutError('the measurement window is closed')
    begin = time.perf_counter_ns()
    with subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=stderr, encoding='utf8', env=env) as child:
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
                    rows['setup_ms'] = int(payload) / 1e6
                    child.stdin.write('\n')
                    child.stdin.flush()
                elif key in (prefix + '_NS', prefix + '_LOSSES', prefix + '_WITNESSES', prefix + '_TORCH', 'TILES_PLACEMENT'):
                    if key == 'TILES_PLACEMENT':
                        rows.setdefault('placements', []).append(json.loads(payload))
                    else:
                        rows[key[len(prefix) + 1:].lower()] = json.loads(payload)
            if child.wait() or 'startup_ms' not in rows or len(rows.get('ns', [])) != steps:
                raise RuntimeError(''.join(log)[-16000:])
        finally:
            if log_path is not None:
                log_path.write_text(''.join(log), encoding='utf8')
            deadline.cancel()
            stop_child()
    if (len(rows['losses']) != steps or len(rows['witnesses']) != steps
            or not all(math.isfinite(x) for x in rows['losses'] + rows['witnesses'])):
        raise ValueError(rows)
    return rows


def timed_windows(row, warmup, minimum_ms):
    """Pool consecutive synchronized steps until both legs cover the target interval."""
    first = 1 + warmup
    sums = {k: 0 for k in ('camel', 'torch') if k in row}
    windows = []
    for i in range(first, len(row[next(iter(sums))]['ns'])):
        for k in sums:
            sums[k] += row[k]['ns'][i]
        if min(sums.values()) >= minimum_ms * 1e6:
            count = i + 1 - first
            windows.append(dict(first_step=first, steps=count,
                                total_ms={k: v / 1e6 for k, v in sums.items()},
                                ms_per_step={k: v / 1e6 / count for k, v in sums.items()}))
            first, sums = i + 1, dict.fromkeys(sums, 0)
    if not windows:
        raise ValueError(f'no complete {minimum_ms} ms window on both backends; increase --steps')
    return windows


def report_distribution(values, seed):
    lo, hi = bootstrap_ci(values, seed=seed)
    return dict(median_ms=median(values), min_ms=min(values), p95_ms=percentile(values, 95),
                median_ci95_ms=[lo, hi])


def compare(args):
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
    if not batches or args.steps > batches * manifest['epochs']:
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
        return leg(cmd, env, steps, remaining, stderr)
    args.camel = args.camel.resolve()
    measured_installation = installation(args.camel)
    env = dict(os.environ, CAMEL_HOME=str(args.camel.parents[1]))
    env['PATH'] = str(args.camel.parent) + os.pathsep + env['PATH']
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
        case.write_text(camel_source(args.form, args.phase), encoding='utf8')
        cuda = [str(args.camel), '--devices', str(args.device), '-t', '1']
        for k in ('data', 'steps', 'batch', 'lr'):
            cuda += ['--arg', f'{k}={getattr(args, k)}']
        pipeline = ['std::macro'] + (['tiles::compile'] if args.form == 'pipeline' else []) + ['std::fvm']
        cuda += [str(case), *pipeline]
        torch_cmd = [str(args.torch_python), str(Path(__file__).resolve()), '--torch-child',
                     '--data', str(args.data), '--device', str(args.device), '--steps',
                     str(args.steps), '--batch', str(args.batch), '--lr', str(args.lr), '--phase', args.phase]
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
                    row[k] = run_leg(commands[k], env, args.steps)
                except RuntimeError as exc:
                    diagnostic = str(exc)
                    if (i == 0 and k == 'camel' and args.phase == 'backward'
                            and 'MacroEvaluationFailed' in diagnostic
                            and 'no forward rule for `nn:softmax_cross_entropy_labels`' in diagnostic):
                        unavailable[k] = diagnostic
                        engines.remove(k)
                        continue
                    raise
                ns = row[k]['ns']
                row[k]['first_ms'] = ns[0] / 1e6
                checkpoint = {'status': 'incomplete', 'dataset_id': manifest['dataset_id'],
                              'phase': args.phase, 'form': args.form, 'pairs': [*raw, row]}
                partial.write_text(json.dumps(checkpoint) + '\n', encoding='utf8')
            if len(engines) == 2:
                for field in ('losses', 'witnesses'):
                    for step, (a, b) in enumerate(zip(row['camel'][field], row['torch'][field])):
                        if not math.isclose(a, b, abs_tol=args.atol, rel_tol=args.rtol):
                            raise ValueError(f'pair {i} step {step} {field}: Camel {a}, PyTorch {b}')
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
                evidence = run_leg(audit_cmd, audit_env, 1, log_stream)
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
                cmd = [str(profile_exe), *profile_args, 'std::profile', f'json={path}', *pipeline]
                run_leg(cmd, profile_env, steps)
                if not path.exists():
                    raise ValueError('--profile-camel must name a profiling build')
                counters = json.loads(path.read_text())['device_work']
                if counters['kernels'] < 1:
                    raise ValueError(f'Camel profile recorded no device kernels: {counters}')
                return counters

            work = read_device_work(args.steps)
            chrome = Path(scratch, 'torch-trace.json')
            run_leg([*torch_cmd, '--torch-trace', str(chrome)], env, args.steps)
            copies = {'HtoD': [], 'DtoH': [], 'DtoD': []}
            for event in json.loads(chrome.read_text(encoding='utf8'))['traceEvents']:
                name = event.get('name', '')
                for direction in copies:
                    if 'Memcpy ' + direction in name and event.get('cat') == 'gpu_memcpy':
                        size = event.get('args', {}).get('bytes')
                        if isinstance(size, int):
                            copies[direction].append(size)
            traffic = {'camel_installation': profile_installation,
                       'camel_whole_process': work, 'torch_training_only_copy_sizes_bytes': copies,
                       'torch_cuda_copies_observed': bool(copies['HtoD'])}
            if args.phase == 'step':
                shorter = read_device_work(args.steps - 1)
                fields = ('transfers', 'to_host_bytes', 'to_device_bytes', 'kernels', 'syncs', 'compiles')
                traffic['camel_last_step'] = {
                    'shorter_run_steps': args.steps - 1,
                    'shorter_run_counters': {k: shorter[k] for k in fields},
                    'process_counter_difference': {k: work[k] - shorter[k] for k in fields},
                }
            if installation(profile_exe) != profile_installation:
                raise ValueError('profiling installation changed during measurement')
    summary = {}
    for metric in ['startup_ms', 'setup_ms', 'first_ms', 'steady_ms']:
        series = {k: [row[k][metric] for row in raw[1:]] for k in engines}
        summary[metric] = {k: report_distribution(v, args.seed) for k, v in series.items()}
        if len(engines) == 2:
            ratio, low, high = ratio_ci(series['camel'], series['torch'], paired=True, seed=args.seed)
            summary[metric]['camel_over_torch'] = dict(ratio=ratio, ci95=[low, high])
    steady_distribution = {}
    for k in engines:
        steady = [ns / 1e6 for row in raw[1:] for ns in row[k]['ns'][1 + args.warmup:]]
        steady_distribution[k] = dict(n=len(steady), min_ms=min(steady), p25_ms=percentile(steady, 25),
                                      median_ms=median(steady), p75_ms=percentile(steady, 75),
                                      p95_ms=percentile(steady, 95), max_ms=max(steady))
    if installation(args.camel) != measured_installation:
        raise ValueError('Camel installation changed during measurement')
    report = dict(dataset=manifest, workload_profile=args.workload_profile if standard_shape else 'custom_smoke',
                  installation=measured_installation,
                  installation_verification='matched before and after measurement',
                  showcase_defaults=workload, unavailable=unavailable, cuda_audit=audit,
                  status='smoke' if args.smoke else ('quiet_window' if args.quiet_window_confirmed
                                                     else 'preliminary_not_quiet'),
                  fastest_retained_window_ms_per_step={
                      k: min(row[k]['fastest_window_ms_per_step'] for row in raw[1:])
                      for k in engines}, camel_sha256=measured_installation['sha256']['bin/' + args.camel.name],
                  c2_source_sha256=hashlib.sha256((SHOWCASE / 'train.cml').read_bytes()).hexdigest(),
                  args={k: str(v) if isinstance(v, (datetime, Path)) else v for k, v in vars(args).items()},
                  boundary={
                      'step': 'host gather and all ensuing transfers, forward, backward, Adam, host loss and four updated leaves',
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


def main():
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
    p.add_argument('--device', type=int, default=0, help='logical GPU ordinal after CUDA_VISIBLE_DEVICES')
    p.add_argument('--form', choices=['pipeline', 'composed'], default='pipeline')
    p.add_argument('--phase', choices=['step', 'forward', 'value_and_grad', 'backward'], default='step')
    p.add_argument('--batch', type=int, help='defaults to the selected showcase profile batch')
    p.add_argument('--lr', type=float, default=0.001)
    p.add_argument('--steps', type=int, help='steps per fresh process, including first and warmup (default 129)')
    p.add_argument('--warmup', type=int, help='extra steps after step 0 excluded from steady samples (default 4)')
    p.add_argument('--trials', type=int, help='retained fresh-process pairs, 10 or more outside smoke')
    p.add_argument('--seed', type=int, default=20261203)
    p.add_argument('--atol', type=float, default=1e-4)
    p.add_argument('--rtol', type=float, default=1e-4)
    p.add_argument('--quiet-window-confirmed', action='store_true',
                   help='record the operator-confirmed quiet window; default is preliminary_not_quiet')
    p.add_argument('--smoke', action='store_true', help='one discarded and one retained pair; checks operation only')
    p.add_argument('--torch-child', action='store_true', help=argparse.SUPPRESS)
    args = p.parse_args()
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
    if args.trials < (1 if args.smoke else 10) or args.batch < 1 or not 0 <= args.warmup < args.steps - 1:
        p.error('need positive batch, retained trials, and a step after the first and warmup steps')
    compare(args)


if __name__ == '__main__':
    main()
