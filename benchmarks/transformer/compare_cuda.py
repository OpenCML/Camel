# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Compare stateful Transformer SGD in fresh Camel and PyTorch processes.

`time::timed` answers seconds as a float, and the worker protocol speaks that same unit:
`TX_READY` carries the setup span in seconds and `TX_TRAIN_S` the whole timed window in
seconds. The driver's `setup_s` and `train_s` fields hold those seconds; report fields named
`*_ms` are milliseconds.
"""
import argparse
from contextlib import nullcontext
from dataclasses import replace
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import time

import numpy as np

BENCH = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BENCH))
from common.models import D_MODEL, D_FF, TRANSFORMER
from common.weights import _draw
from common.stats import DEFAULT_CONFIDENCE, DEFAULT_RESAMPLES, bootstrap_ci, ratio_ci
from e16gpu.c2_cuda import installation, leg, report_distribution, torch_window_work

NAMES = [w.name for w in TRANSFORMER.weights]
SOURCE = BENCH / 'transformer/model.cml'
WARMUP = 3
WINDOW_MARKER = 'transformer.whole_loop'
FENCE_MARKER = 'transformer.finish_fence'


def prepare(work, small, cuda):
    rng = np.random.default_rng(TRANSFORMER.seed)
    sizes = {D_MODEL: 8, D_FF: 12} if small else {D_MODEL: D_MODEL, D_FF: D_FF}
    (work / 'weights').mkdir()
    for spec in TRANSFORMER.weights:
        spec = replace(spec, shape=tuple(sizes[n] for n in spec.shape),
                       fan_in=sizes[spec.fan_in] if spec.fan_in else 0)
        np.save(work / 'weights' / spec.name, _draw(rng, spec))
    shape = (1, 3, 8) if small else TRANSFORMER.input_shape
    np.save(work / 'input', rng.standard_normal(shape).astype(np.float32))
    source, main = SOURCE.read_text(encoding='utf8').split('func main() sync {')
    weights, _ = main.split('    let workload =')
    if cuda:
        for name in ('attention', 'forward', 'loss', 'step'):
            anchor = ('with <m: Block>\n' if name != 'step' else '') + 'func ' + name + '('
            if source.count('\n' + anchor) != 1:
                raise ValueError('benchmark declaration changed: ' + anchor)
            source = source.replace('\n' + anchor, '\n#on(tiles::gpu(0))\n' + anchor)
    fields = ', '.join(f'{name}: trained.{name}' for name in NAMES)
    source += '''
import { timed } from time
import { input } from io
import { set_num_threads } from tensor
@DEVICE_IMPORT@

func load(u: int) => (Block, f32[...]) { WEIGHTS
    return (m, bench_input())
}

func train(model: Block, x: f32[...], steps: int, prior: float[]) => (Block, float[]) {
    let (trained, i, losses) = (loop m = model, step_index = 0, values = prior
        while step_index < steps do {
        let (loss, next) = step(m, x)
        (next, step_index + 1, values->append<loss>)
    })->last_or<(model, 0, prior)>
    return (trained, losses)
}

func start_window(setup_s: float, losses: float[]) => int sync {
    @FENCE@
    let _ = input(`TX_READY ${setup_s}\\n`)
    return len(losses)
}

@HOST_TAG@
func finish_window(model: Block, losses: float[]) => (Block, float[]) sync {
    @FENCE@
    return (model, losses)
}

func finish_control(losses: float[]) => (Block?, float[]) sync {
    @FENCE@
    return (null as Block?, losses)
}

func main(steps: int, warmup: int) sync {
    set_num_threads(1)
    let (data, setup_s) = timed(load, 0)
    let (model, x) = data
    let (warmed, prior) = train(model, x, warmup, [] as float[])
    let ready = start_window(setup_s, prior)
    let (result, elapsed) = timed(func (u: int) => (Block?, float[]) {
        if steps == 0 then {
            return finish_control(prior)
        } else {
            let (trained, losses) = train(warmed, x, steps, prior)
            let snapshot: Block = {@FIELDS@}
            let done = finish_window(snapshot, losses)
            return (done.0 as Block?, done.1)
        }
    }, ready)
    let _ = match result.0 {
        case null => 0
        case weights => save_params(weights, get_env('CAMEL_BENCH_PARAMS') ?? '')
    }
    println(`TX_TRAIN_S ${elapsed}`)
    println(`TX_LOSSES ${result.1}`)
}
'''.replace('WEIGHTS', weights).replace('@FIELDS@', fields).replace(
        '@DEVICE_IMPORT@', 'import tiles' if cuda else '').replace(
        '@FENCE@', 'tiles::synchronize()' if cuda else '').replace('@HOST_TAG@', '#on(host)' if cuda else '')
    (work / 'model.cml').write_text(source, encoding='utf8')
    return shape


def torch_worker(args):
    import torch
    from train import _match_parameters, torch_model, torch_loss

    device = torch.device(args.device)
    torch.set_num_threads(1)
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    start = time.perf_counter()
    w = {n: np.load(args.out / 'weights' / (n + '.npy')) for n in NAMES}
    x = torch.from_numpy(np.load(args.out / 'input.npy'))
    model = torch_model('transformer', w)
    mapping = _match_parameters(model, w)
    if len(set(p for p, t in mapping.values())) != 16:
        raise ValueError('expected 16 uniquely matched parameters')
    opt = None
    losses = []
    sync = (lambda: torch.cuda.synchronize(device)) if device.type == 'cuda' else (lambda: None)

    def train(count):
        nonlocal x, opt
        if count and opt is None:
            x = x.to(device)
            model.to(device)
            opt = torch.optim.SGD(model.parameters(), lr=.01, foreach=False)
        for _ in range(count):
            opt.zero_grad(set_to_none=True)
            loss = torch_loss(model, x)
            loss.backward()
            opt.step()
            losses.append(loss.detach().double().item())

    train(args.warmup)
    sync()
    print('TX_TORCH', json.dumps(dict(version=torch.__version__, device=str(device),
          hardware=torch.cuda.get_device_name(device) if device.type == 'cuda' else 'CPU')), flush=True)
    print('TX_READY', time.perf_counter() - start, flush=True)
    sys.stdin.readline()
    capture = torch.profiler.profile(activities=[torch.profiler.ProfilerActivity.CPU,
                    torch.profiler.ProfilerActivity.CUDA]) if args.trace else nullcontext()
    marker = torch.profiler.record_function(WINDOW_MARKER) if args.trace else nullcontext()
    with capture as profile, marker:
        start = time.perf_counter()
        train(args.steps)
        params = dict(model.named_parameters())
        snapshot = ({name: params[param].detach().cpu().numpy() for name, (param, _) in mapping.items()}
                    if args.steps else {})
        fence = torch.profiler.record_function(FENCE_MARKER) if args.trace else nullcontext()
        with fence:
            sync()
        elapsed = time.perf_counter() - start
    if args.steps + args.warmup and (x.device != device or any(
            p.grad is None or p.grad.device != device or p.dtype != torch.float32 for p in params.values())):
        raise ValueError('unexpected input or gradient device, or parameter dtype')
    if args.trace:
        profile.export_chrome_trace(str(args.trace))
    for name, a in snapshot.items():
        _, transpose = mapping[name]
        np.save(args.saved / name, a.T if transpose else a)
    print('TX_TRAIN_S', elapsed)
    print('TX_LOSSES', json.dumps(losses))


def check(row, dirs, work):
    np.testing.assert_allclose(row['camel']['losses'], row['torch']['losses'], atol=1e-5, rtol=2e-5)
    max_error = 0.
    changed = False
    for n in NAMES:
        a, b, initial = [np.load(d / (n + '.npy')) for d in (*dirs, work / 'weights')]
        if any(x.dtype != np.float32 or x.shape != initial.shape or not np.isfinite(x).all()
               for x in (a, b, initial)):
            raise ValueError('invalid output: ' + n)
        da, db = a.astype(float) - initial, b.astype(float) - initial
        np.testing.assert_allclose(da, db, atol=3e-6, rtol=3e-4, err_msg=n)
        changed |= bool(np.any(da) and np.any(db))
        max_error = max(max_error, float(np.abs(da - db).max()))
    if not changed:
        raise ValueError('missing parameter update')
    return max_error


def records(log, label):
    return [json.loads(line.split(' ', 1)[1]) for line in log.splitlines() if line.startswith(label + ' ')]


def pullback_bodies(log):
    start = re.search(r'(?m)^\{\s*"format":', log)
    document = json.JSONDecoder().raw_decode(log[start.start():])[0] if start else {}
    graphs = document.get('graphs', [])
    by_id = {g['id']: g for g in graphs}
    reports = records(log, 'TILES_CALL_TARGETS')
    schema_ok = len(reports) == 1 and reports[0].get('schema') == 1
    evidence = {}
    for row in reports[0]['calls'] if schema_ok else []:
        evidence.setdefault((row['caller'], row['call']), []).append(row)

    # One proof per concrete graph ID. Compiler-created siblings can share a name.
    verified = {}
    active = set()
    structural = {'DATA', 'PORT', 'ACCS', 'FILL', 'BIND', 'GATE', 'OPER', 'FUNC', 'CALL'}
    allowed = {'tiles:retain_block', 'tiles:exec_block', 'tiles:download_block',
               ':op/access', ':op/access_key', ':op/fill'}

    def blocks(g):
        return sum(n['kind'] == 'OPER' and n['label'] == 'tiles:exec_block' for n in g['nodes'])

    def target_of(gid, node):
        matches = evidence.get((gid, node['id']), [])
        if len(matches) != 1:
            return None, 'missing or duplicate call evidence'
        row = matches[0]
        target = row.get('callee')
        if (row.get('kind') != node['kind'] or row.get('status') != 'singleton'
                or not isinstance(target, str) or target not in by_id):
            return None, 'unverified target'
        if node['kind'] == 'FUNC' and node.get('callee') != target:
            return target, 'direct target disagrees with GIR'
        if row.get('callee_exec_blocks') != blocks(by_id[target]):
            return target, 'target block count disagrees with GIR'
        return target, None

    def calls_of(gid):
        return [n for n in by_id[gid]['nodes'] if n['kind'] in ('FUNC', 'CALL')]

    def named_targets(gid, name):
        return [(n['id'], target) for n in calls_of(gid) for target, reason in [target_of(gid, n)]
                if reason is None and by_id[target]['name'] == name]

    def operand(g, node, index):
        sources = [e['source'] for e in g['edges'] if e['target'] == node['id']
                   and e['kind'] == 'normal' and e['targetIndex'] == index]
        if len(sources) == 1:
            return next(n for n in g['nodes'] if n['id'] == sources[0])
        return {}

    # Follow the generated entry point and time:timed's closure operand. The setup timer
    # has no train call. A same-named step in any other graph does not establish reachability.
    paths = []
    root = document.get('root')
    for _, main in named_targets(root, 'main') if root in by_id else []:
        graph = by_id[main]
        for timer in (n for n in graph['nodes'] if n['kind'] == 'OPER' and n['label'] == 'time:timed'):
            fn = operand(graph, timer, 0)
            if fn.get('kind') == 'FILL':
                fn = operand(graph, fn, 0)
            closure = fn.get('callee')
            if fn.get('kind') == 'DATA' and fn.get('function', {}).get('graph') != closure:
                continue
            if fn.get('kind') not in ('DATA', 'BIND') or closure not in by_id:
                continue
            for train_call, train in named_targets(closure, 'train'):
                for step_call, step in named_targets(train, 'step'):
                    paths.append(dict(main=main, timer=timer['id'], closure=closure,
                                      train_call=train_call, train=train, step_call=step_call, step=step))

    def visit(gid):
        if gid in verified:
            return verified[gid]['all_device']
        active.add(gid)
        g = by_id[gid]
        operators = {n['label'] for n in g['nodes'] if n['kind'] == 'OPER'}
        residual = sorted(operators - allowed)
        unknown = sorted({n['kind'] for n in g['nodes']} - structural)
        calls = []
        for node in calls_of(gid):
            target, reason = target_of(gid, node)
            if reason is None:
                if target in active:
                    reason = 'recursive call'
                elif not visit(target):
                    reason = 'callee body unverified'
            calls.append(dict(node=node['id'], kind=node['kind'], callee=target, reason=reason))
        active.remove(gid)
        direct_blocks = blocks(g)
        ok = (schema_ok and not residual and not unknown and all(c['reason'] is None for c in calls)
              and bool(direct_blocks or calls))
        verified[gid] = dict(graph=g['name'], id=gid, exec_blocks=direct_blocks, calls=calls,
                             residual=residual, unknown_kinds=unknown, all_device=ok)
        return ok

    steps = [path['step'] for path in paths]
    if len(steps) == 1:
        visit(steps[0])
    reachable = set(verified)
    # A verified singleton edge can lead to a body with residual host work. It still
    # establishes reachability. Missing evidence on an edge leaves that set incomplete.
    complete = len(steps) == 1 and all(
        not verified[gid]['unknown_kinds'] and all(
            c['reason'] in (None, 'callee body unverified') for c in verified[gid]['calls'])
        for gid in reachable)
    pullbacks = [g for g in graphs if g['name'].endswith('.pb')]
    for g in pullbacks:
        visit(g['id'])
    required = {'attention.pb', 'forward.pb', 'split_heads.pb', 'merge_heads.pb'}
    ids = {g['id'] for g in pullbacks}
    active_ids = ids & reachable
    return dict(instances=[dict(verified[g['id']], reachable_from_step=g['id'] in reachable)
                           for g in pullbacks],
                other_callees=[dict(v, reachable_from_step=k in reachable)
                               for k, v in verified.items() if k not in ids],
                call_report_schema=1 if schema_ok else None,
                step=steps, timed_paths=paths, step_call_coverage=complete,
                step_all_device=(len(steps) == 1 and verified[steps[0]]['all_device']),
                all_device=(complete and required <= {by_id[k]['name'] for k in active_ids}
                            and all(verified[k]['all_device'] for k in active_ids)))


def gemm_shapes(trace):
    calls = []
    for block in re.split(r'(?im)^I! cuBLAS', trace):
        call = re.match(r'[^\n]*\b(cublasGemm(?:StridedBatched)?Ex)\b[^\n]*called', block)
        if not call:
            continue
        dims = {key: int(n) for key, n in re.findall(
            r'(?im)^i!\s+(m|n|k|batchCount):[^\n]*?val=(\d+)', block)}
        if all(re.search(rf'(?im)^i!\s+{field}:[^\n]*val=CUDA_R_32F', block)
               for field in ('Atype', 'Btype', 'Ctype')):
            calls.append(dict(api=call[1], **dims))
    return calls


def compare(args):
    work = args.out.resolve()
    work.mkdir(parents=True)
    cuda = args.device != 'cpu'
    shape = prepare(work, args.smoke, cuda)
    exe = args.camel.resolve()
    home = exe.parents[1]
    fingerprint = installation(exe)
    env = dict(os.environ, CAMEL_HOME=str(home), CAMEL_PACKAGES=str(BENCH / 'common'),
               CAMEL_BENCH_INPUT=str(work / 'input.npy'), CAMEL_BENCH_WEIGHTS=str(work / 'weights'),
               PATH=os.pathsep.join([str(home / 'bin'), str(home / 'libs'), os.environ['PATH']]))
    env.pop('CUBLAS_LOGDEST_DBG', None)
    env['CUBLAS_LOGINFO_DBG'] = '0'
    device = str(int(args.device.split(':')[1])) if cuda else 'cpu'
    steps = args.steps or (2 if args.smoke else 32)
    windows = {'cold': {'steps': 1, 'warmup': 0}, 'steady': {'steps': steps, 'warmup': WARMUP}}
    results = dict(schema=2, status='smoke' if args.smoke else 'preflight', shape=shape,
                   seed=TRANSFORMER.seed, steps=steps, windows=windows,
                   installation=fingerprint, device=args.device, raw=[], inputs_sha256={
                       p.relative_to(work).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in [work / 'input.npy', *sorted((work / 'weights').glob('*.npy'))]})
    def save():
        (work / 'report.json').write_text(json.dumps(results, indent=2), encoding='utf8')

    def pair(label, count, warmup, order, audit=False):
        row, dirs = {}, {}
        for engine in order:
            dest = work / (label + '-' + engine)
            dest.mkdir()
            dirs[engine] = dest
            local = dict(env, CAMEL_BENCH_PARAMS=str(dest))
            if engine == 'camel':
                cmd = [str(exe), '--devices', device, '--arg', f'steps={count}',
                       '--arg', f'warmup={warmup}', str(work / 'model.cml')]
                if audit:
                    cmd += ['std::profile', 'json=' + str(dest / 'profile.json')]
                    local.update(CUBLAS_LOGINFO_DBG='1', CUBLAS_LOGDEST_DBG=str(dest / 'vendor.log'))
                cmd += ['std::macro'] + (['tiles::compile'] if cuda else [])
                if audit and count:
                    cmd += ['report_calls=true', 'std::jgir']
                cmd += ['std::fvm']
            else:
                cmd = [sys.executable, __file__, '--worker', '--device', args.device, '--out', str(work),
                       '--steps', str(count), '--warmup', str(warmup), '--saved', str(dest)]
                if audit:
                    cmd += ['--trace', str(dest / 'trace.json')]
            row[engine] = leg(cmd, local, count + warmup, 600, prefix='TX', log_path=dest / 'run.log',
                              require_witnesses=False)
            row[engine].pop('placements', None)
        if count:
            row['max_delta_error'] = check(row, [dirs['camel'], dirs['torch']], work)
        row['steps'] = count
        row['warmup'] = warmup
        return row

    reasons = [] if args.quiet_window_confirmed else ['quiet window not confirmed by operator']
    results['quiet_window_confirmed'] = args.quiet_window_confirmed
    def audit_window(kind, steps, warmup):
        blockers = []
        counters, readings = {}, {}
        for name, count in [('control', 0), ('measured', steps)]:
            label = f'audit-{kind}-{name}'
            readings[name] = pair(label, count, warmup, ['camel', 'torch'], True)
            cdir, tdir = work / (label + '-camel'), work / (label + '-torch')
            profile = cdir / 'profile.json'
            trace_path = tdir / 'trace.json'
            profile_report = json.loads(profile.read_text()) if profile.exists() else {}
            cuda_work = profile_report.get('device_work', {})
            events = json.loads(trace_path.read_text(encoding='utf8'))['traceEvents'] if trace_path.exists() else []
            try:
                torch_work = torch_window_work(events, WINDOW_MARKER, 1)
                torch_fence = torch_window_work(events, FENCE_MARKER, 1)
            except (KeyError, ValueError):
                torch_work, torch_fence = {}, {}
            camel_fences = sum(row['calls'] for row in profile_report.get('operator_rows', [])
                               if row['uri'] == 'tiles:synchronize' and row['device'] == 'cuda')
            if camel_fences != 2 or torch_fence.get('syncs') != 1 or not torch_work.get('syncs'):
                blockers.append(f'{name} whole-window fence evidence incomplete')
            if count and not any(e.get('cat') == 'kernel' for e in events):
                blockers.append('PyTorch trace contains no CUDA kernel')
            counters[name] = dict(camel=cuda_work, torch=torch_work, camel_fences=camel_fences,
                                  torch_closing_fence=torch_fence)
        for engine in ('camel', 'torch'):
            if not np.allclose(readings['control'][engine]['losses'],
                               readings['measured'][engine]['losses'][:warmup], atol=1e-5, rtol=2e-5):
                blockers.append(f'{engine} control and timed process executed different warmups')
        log = (cdir / 'run.log').read_text(encoding='utf8')
        pullbacks = pullback_bodies(log)
        if not pullbacks['all_device']:
            blockers.append('post-compile pullback retains host or unverified operations or calls')
        if not pullbacks['step_all_device']:
            blockers.append('post-compile step retains host or unverified operations or calls')
        fallback = records(log, 'TILES_PLACEMENT_FALLBACK')
        host_edges = [dict(graph=g['graph'], **edge) for g in records(log, 'TILES_RESIDENCY')
                      for edge in g['calls'] if edge['caller'] == 'device' and edge['callee_at'] == 'host']
        scopes = {g['graph'] for g in records(log, 'TILES_PLACEMENT') if g['body'] == 'gpu-required'}
        vendor = cdir / 'vendor.log'
        trace = vendor.read_text(errors='replace') if vendor.exists() else ''
        vendor_devices = sorted(set(re.findall(r'\bGPU=(\d+)', trace)))
        if vendor_devices != [device] or readings['measured']['torch']['torch']['device'] != args.device:
            blockers.append('CUDA device identity unverified')
        calls = gemm_shapes(trace)
        batch, seq, width = shape
        hidden = 12 if args.smoke else D_FF
        signatures = {(c['m'], c['n'], c['k'], c.get('batchCount', 1)) for c in calls}
        if (seq, seq, width // 4, batch * 4) not in signatures:
            blockers.append('missing f32 batched attention GEMM')
        for m, n in [(width, hidden), (hidden, width)]:
            if not any((a, b) == (m, n) and k * batches == seq * batch
                       for a, b, k, batches in signatures):
                blockers.append('missing f32 FFN weight-gradient GEMM')
        differences = {}
        fields = ('to_device_bytes', 'to_host_bytes', 'syncs')
        control, measured = counters['control'], counters['measured']
        if kind == 'cold' and any(control['camel'].get(f) != expected for f, expected in
                                  [('syncs', 2), ('to_device_bytes', 0), ('to_host_bytes', 0),
                                   ('kernels', 0), ('compiles', 0)]):
            blockers.append('cold control did not isolate the two fences')
        if (not all(f in control['camel'] and f in measured['camel'] and f in measured['torch']
                    for f in fields) or control['torch'].get('syncs') != 1 or any(
                        control['torch'].get(f) != 0 for f in fields[:2])):
            blockers.append('whole-window transfer or wait counters unavailable')
        else:
            # The control has the same warmup and both fences. Its empty timed interval
            # contributes only the final fence, which belongs in the measured window.
            differences = {f: {'camel': measured['camel'][f] - control['camel'][f] + (f == 'syncs'),
                               'torch': measured['torch'][f]} for f in fields}
            for field, values in differences.items():
                if min(values.values()) < 0 or values['camel'] != values['torch']:
                    blockers.append('different measured whole-window ' + field)
            parameter_bytes = sum(np.load(p, mmap_mode='r').nbytes for p in (work / 'weights').glob('*.npy'))
            if min(differences['to_host_bytes'].values()) < parameter_bytes + steps * 8:
                blockers.append('missing measured weight or loss payload')
            if kind == 'cold' and min(differences['to_device_bytes'].values()) < (
                    parameter_bytes + np.load(work / 'input.npy', mmap_mode='r').nbytes):
                blockers.append('missing cold input or parameter upload payload')
        kernel_delta = measured['camel'].get('kernels', -1) - control['camel'].get('kernels', -1)
        compile_delta = measured['camel'].get('compiles', -1) - control['camel'].get('compiles', -1)
        if kernel_delta <= 0:
            blockers.append('Camel measured window did not prove new CUDA kernels')
        if kind == 'steady' and (any('compiles' not in r['camel'] for r in counters.values())
                                 or compile_delta != 0):
            blockers.append('steady window has unverified or additional NVRTC compiles')
        reasons.extend(f'{kind}: {reason}' for reason in blockers)
        return dict(placement_intent=dict(fallback=fallback, host_edges=host_edges,
                                          required_scopes=sorted(scopes)),
                    vendor_devices=vendor_devices, float32_gemm_shapes=calls, counters=counters,
                    whole_window_work=differences, cuda_kernels=kernel_delta,
                    nvrtc_compiles=compile_delta, pullbacks=pullbacks, readings=readings)

    if cuda:
        results['audit'] = {}
        for kind, window in windows.items():
            results['audit'][kind] = audit_window(kind, **window)
            save()
    results['formal_blockers'] = sorted(set(reasons))
    if reasons and not args.smoke:
        results['status'] = 'ineligible'
        save()
        raise SystemExit('Formal comparison blocked; see ' + str(work / 'report.json'))
    for trial in range(1 if args.smoke else 11):
        order = ['camel', 'torch'] if trial % 2 == 0 else ['torch', 'camel']
        row = dict(order=order)
        for name, window in windows.items():
            reading = pair(f'trial-{trial}-{name}', window['steps'], window['warmup'], order)
            for engine in order:
                reading[engine]['window_ms'] = reading[engine]['train_s'] * 1e3
                reading[engine]['ms_per_step'] = reading[engine]['window_ms'] / window['steps']
            row[name] = reading
            if not args.smoke and name == 'steady' and min(reading[k]['window_ms'] for k in order) < 10:
                reasons.append(f'{name} trial {trial}: whole window shorter than 10 ms')
        results['raw'].append(row)
        save()
        if reasons and not args.smoke:
            results['status'] = 'ineligible'
            results['formal_blockers'] = sorted(set(reasons))
            save()
            raise SystemExit('Formal comparison blocked; see ' + str(work / 'report.json'))
    if installation(exe) != fingerprint:
        raise ValueError('Camel installation changed during the run')
    if not args.smoke:
        results['summary'] = {}
        results['bootstrap'] = dict(retained_pairs=10, resamples=DEFAULT_RESAMPLES,
                                    confidence=DEFAULT_CONFIDENCE, seed=1004)
        for name, window, field in [('startup_ms', 'cold', 'startup_ms'),
                                    ('first_ms', 'cold', 'window_ms'),
                                    ('steady_ms_per_step', 'steady', 'ms_per_step')]:
            samples = {k: [r[window][k][field] for r in results['raw'][1:]] for k in ('camel', 'torch')}
            results['summary'][name] = {k: report_distribution(v, 1004) for k, v in samples.items()}
            for k, v in samples.items():
                results['summary'][name][k]['min_ci95_ms'] = bootstrap_ci(v, stat=min, seed=1004)
            results['summary'][name]['camel_over_torch_ci'] = ratio_ci(*samples.values(), paired=True, seed=1004)
        results['status'] = 'complete'
    save()
    print(work / 'report.json')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--camel', type=Path, default=BENCH.parent / 'out/latest/bin/camel.exe')
    p.add_argument('--out', type=Path, required=True, help='new directory for raw evidence and report')
    p.add_argument('--device', default='cuda:0', help='cuda:N, or cpu with --smoke')
    p.add_argument('--smoke', action='store_true')
    p.add_argument('--quiet-window-confirmed', action='store_true',
                   help='operator attests exclusive use of an otherwise idle GPU for the run')
    p.add_argument('--steps', type=int)
    p.add_argument('--warmup', type=int, default=0, help=argparse.SUPPRESS)
    p.add_argument('--worker', action='store_true', help=argparse.SUPPRESS)
    p.add_argument('--saved', type=Path, help=argparse.SUPPRESS)
    p.add_argument('--trace', type=Path, help=argparse.SUPPRESS)
    a = p.parse_args()
    if a.worker:
        torch_worker(a)
    else:
        if not re.fullmatch(r'cuda:\d+', a.device) and not (a.smoke and a.device == 'cpu'):
            p.error('use cuda:N or --smoke --device cpu')
        if a.steps is not None and a.steps < (2 if a.smoke else 5):
            p.error('too few steps for this protocol')
        compare(a)
