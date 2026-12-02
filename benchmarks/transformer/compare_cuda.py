# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
"""Compare stateful Transformer SGD in fresh Camel and PyTorch processes."""
import argparse
from contextlib import nullcontext
from dataclasses import replace
import hashlib
import json
import os
from pathlib import Path
import re
from statistics import median
import sys
import time

import numpy as np

BENCH = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(BENCH))
from common.models import D_MODEL, D_FF, TRANSFORMER
from common.weights import _draw
from common.stats import DEFAULT_CONFIDENCE, DEFAULT_RESAMPLES, bootstrap_ci, ratio_ci
from e16gpu.c2_cuda import installation, leg, report_distribution, timed_windows

NAMES = [w.name for w in TRANSFORMER.weights]
SOURCE = BENCH / 'transformer/model.cml'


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
            source = source.replace('\n' + anchor, '\n#gpu\n' + anchor)
    witness = ' + '.join(f'float(reshape<[-1]>(m.{n})[0])' for n in NAMES)
    source += '''
import { timed } from time
import { input } from io
import { set_num_threads } from tensor
import tiles

func observe(m: Block) => float { return @WITNESS@ }
func load(u: int) => (Block, f32[...]) { WEIGHTS
    return (m, bench_input())
}

func main(steps: int) sync {
    set_num_threads(1)
    let (data, setup) = timed(load, 0)
    let _ = input(`TX_READY ${setup}\\n`)
    let (trained, count, durations, losses, checks) = loop m = data.0, i = 0,
        ns = [] as int[], ls = [] as float[], ws = [] as float[] while i < steps do {
        let (r, elapsed) = timed(func (p: Block) => (float, Block, float) {
            let next = step(p, data.1)
            return (next.0, next.1, observe(next.1))
        }, m)
        (r.1, i + 1, ns->append<elapsed>, ls->append<r.0>, ws->append<r.2>)
    }
    save_params(trained, get_env('CAMEL_BENCH_PARAMS') ?? '')
    println(`TX_NS ${durations}`)
    println(`TX_LOSSES ${losses}`)
    println(`TX_WITNESSES ${checks}`)
}
'''.replace('@WITNESS@', witness).replace('WEIGHTS', weights)
    (work / 'model.cml').write_text(source, encoding='utf8')
    return shape


def torch_worker(args):
    import torch
    from train import _match_parameters, torch_model, torch_loss

    device = torch.device(args.device)
    torch.set_num_threads(1)
    torch.backends.cuda.matmul.allow_tf32 = False
    torch.backends.cudnn.allow_tf32 = False
    start = time.perf_counter_ns()
    w = {n: np.load(args.out / 'weights' / (n + '.npy')) for n in NAMES}
    x = torch.from_numpy(np.load(args.out / 'input.npy')).to(device)
    model = torch_model('transformer', w)
    mapping = _match_parameters(model, w)
    if len(set(p for p, t in mapping.values())) != 16:
        raise ValueError('expected 16 uniquely matched parameters')
    model.to(device)
    params = dict(model.named_parameters())
    opt = torch.optim.SGD(model.parameters(), lr=.01, foreach=False)
    sync = (lambda: torch.cuda.synchronize(device)) if device.type == 'cuda' else (lambda: None)
    sync()
    print('TX_TORCH', json.dumps(dict(version=torch.__version__, device=str(x.device),
          hardware=torch.cuda.get_device_name(device) if device.type == 'cuda' else 'CPU')), flush=True)
    print('TX_READY', time.perf_counter_ns() - start, flush=True)
    sys.stdin.readline()
    ns, losses, checks = [], [], []
    capture = torch.profiler.profile(activities=[torch.profiler.ProfilerActivity.CPU,
                    torch.profiler.ProfilerActivity.CUDA]) if args.trace else nullcontext()
    with capture as profile:
        for _ in range(args.steps):
            marker = torch.profiler.record_function('transformer.training_step') if args.trace else nullcontext()
            with marker:
                start = time.perf_counter_ns()
                opt.zero_grad(set_to_none=True)
                loss = torch_loss(model, x)
                loss.backward()
                opt.step()
                with torch.no_grad():
                    witness = sum(params[mapping[n][0]].flatten()[0].double() for n in NAMES).item()
                    value = loss.item()
                sync()
                ns.append(time.perf_counter_ns() - start)
            losses.append(value)
            checks.append(witness)
    if any(p.grad is None or p.grad.device != x.device or p.dtype != torch.float32 for p in params.values()):
        raise ValueError('unexpected gradient device or parameter dtype')
    if args.trace:
        profile.export_chrome_trace(str(args.trace))
    for name, (param, transpose) in mapping.items():
        a = params[param].detach().cpu().numpy()
        np.save(args.saved / name, a.T if transpose else a)
    for label, data in [('NS', ns), ('LOSSES', losses), ('WITNESSES', checks)]:
        print('TX_' + label, json.dumps(data))


def check(row, dirs, work):
    for field in ('losses', 'witnesses'):
        np.testing.assert_allclose(row['camel'][field], row['torch'][field], atol=1e-5, rtol=2e-5)
    max_error = 0.
    changed = False
    for n in NAMES:
        a, b, initial = [np.load(d / (n + '.npy')) for d in (*dirs, work / 'weights')]
        if any(x.dtype != np.float32 or x.shape != initial.shape or not np.isfinite(x).all()
               for x in (a, b, initial)):
            raise ValueError('invalid output: ' + n)
        da, db = a.astype(float) - initial, b.astype(float) - initial
        np.testing.assert_allclose(da, db, atol=3e-6, rtol=3e-4, err_msg=n)
        changed |= bool(np.any(da))
        max_error = max(max_error, float(np.abs(da - db).max()))
    if not changed:
        raise ValueError('missing parameter update')
    return max_error


def records(log, label):
    return [json.loads(line.split(' ', 1)[1]) for line in log.splitlines() if line.startswith(label + ' ')]


def pullback_bodies(log):
    start = re.search(r'(?m)^\{\s*"format":', log)
    graphs = json.JSONDecoder().raw_decode(log[start.start():])[0]['graphs'] if start else []
    by_id = {g['id']: g for g in graphs}
    reports = records(log, 'TILES_CALL_TARGETS')
    schema_ok = len(reports) == 1 and reports[0].get('schema') == 1
    evidence = {}
    for row in reports[0]['calls'] if schema_ok else []:
        evidence.setdefault((row['caller'], row['call']), []).append(row)

    # One proof per concrete graph ID. Compiler-created siblings can share a name.
    verified = {}
    active = set()
    structural = {'DATA', 'PORT', 'ACCS', 'FILL', 'GATE', 'OPER', 'FUNC', 'CALL'}
    allowed = {'tiles:retain_block', 'tiles:exec_block', 'tiles:download_block', ':op/access'}
    def blocks(g):
        return sum(n['kind'] == 'OPER' and n['label'] == 'tiles:exec_block' for n in g['nodes'])

    def visit(gid):
        if gid in verified:
            return verified[gid]['all_device']
        active.add(gid)
        g = by_id[gid]
        operators = {n['label'] for n in g['nodes'] if n['kind'] == 'OPER'}
        residual = sorted(operators - allowed)
        unknown = sorted({n['kind'] for n in g['nodes']} - structural)
        calls = []
        for node in g['nodes']:
            if node['kind'] not in ('FUNC', 'CALL'):
                continue
            matches = evidence.get((gid, node['id']), [])
            row = matches[0] if len(matches) == 1 else {}
            target = row.get('callee')
            if len(matches) != 1:
                reason = 'missing or duplicate call evidence'
            elif (row.get('kind') != node['kind'] or row.get('status') != 'singleton'
                  or not isinstance(target, str) or target not in by_id):
                reason = 'unverified target'
            elif node['kind'] == 'FUNC' and node.get('callee') != target:
                reason = 'direct target disagrees with GIR'
            elif row.get('callee_exec_blocks') != blocks(by_id[target]):
                reason = 'target block count disagrees with GIR'
            elif target in active:
                reason = 'recursive call'
            elif not visit(target):
                reason = 'callee body unverified'
            else:
                reason = None
            calls.append(dict(node=node['id'], kind=node['kind'], callee=target, reason=reason))
        active.remove(gid)
        direct_blocks = blocks(g)
        ok = (schema_ok and not residual and not unknown and all(c['reason'] is None for c in calls)
              and bool(direct_blocks or calls))
        verified[gid] = dict(graph=g['name'], id=gid, exec_blocks=direct_blocks, calls=calls,
                             residual=residual, unknown_kinds=unknown, all_device=ok)
        return ok

    # The timing closure calls the model's unique step declaration. Other benchmark
    # drivers can instantiate the same pullback without ever calling it in this run.
    steps = [g['id'] for g in graphs if g['name'] == 'step']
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
                other_callees=[v for k, v in verified.items() if k not in ids],
                call_report_schema=1 if schema_ok else None,
                step=steps, step_call_coverage=complete,
                step_all_device=(len(steps) == 1 and verified[steps[0]]['all_device']),
                all_device=(complete and required <= {by_id[k]['name'] for k in active_ids}
                            and all(verified[k]['all_device'] for k in active_ids)))


def torch_waits(events):
    spans = [e for e in events if e.get('cat') == 'user_annotation' and
             e.get('name') == 'transformer.training_step' and 'dur' in e]
    waits = {}
    for e in events:
        if e.get('cat') not in ('cuda_runtime', 'cuda_driver'):
            continue
        name = e.get('name', '')
        if not re.match(r'^(?:cu|cuda)(?:Ctx|Device|Event|Stream)Synchronize(?:_|$)', name):
            continue
        if any(s['pid'] == e['pid'] and s['ts'] <= e['ts'] < s['ts'] + s['dur'] for s in spans):
            waits[name] = waits.get(name, 0) + 1
    return len(spans), waits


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
    results = dict(status='smoke' if args.smoke else 'preflight', shape=shape, seed=TRANSFORMER.seed,
                   steps=steps, installation=fingerprint, device=args.device, raw=[], inputs_sha256={
                       p.relative_to(work).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in [work / 'input.npy', *sorted((work / 'weights').glob('*.npy'))]})
    def save():
        (work / 'report.json').write_text(json.dumps(results, indent=2), encoding='utf8')

    def pair(label, count, order, audit=False):
        row, dirs = {}, {}
        for engine in order:
            dest = work / (label + '-' + engine)
            dest.mkdir()
            dirs[engine] = dest
            local = dict(env, CAMEL_BENCH_PARAMS=str(dest))
            if engine == 'camel':
                cmd = [str(exe), '--devices', device, '--arg', f'steps={count}', str(work / 'model.cml')]
                if audit:
                    cmd += ['std::profile', 'json=' + str(dest / 'profile.json')]
                    local.update(CUBLAS_LOGINFO_DBG='1', CUBLAS_LOGDEST_DBG=str(dest / 'vendor.log'))
                cmd += ['std::macro'] + (['tiles::compile'] if cuda else [])
                if audit and count == 2:
                    cmd += ['report_calls=true', 'std::jgir']
                cmd += ['std::fvm']
            else:
                cmd = [sys.executable, __file__, '--worker', '--device', args.device, '--out', str(work),
                       '--steps', str(count), '--saved', str(dest)]
                if audit:
                    cmd += ['--trace', str(dest / 'trace.json')]
            row[engine] = leg(cmd, local, count, 600, prefix='TX', log_path=dest / 'run.log')
            row[engine].pop('placements', None)
        if count:
            row['max_delta_error'] = check(row, [dirs['camel'], dirs['torch']], work)
        return row

    reasons = [] if args.quiet_window_confirmed else ['quiet window not confirmed by operator']
    results['quiet_window_confirmed'] = args.quiet_window_confirmed
    if cuda:
        # Zero-step control isolates setup and final saving from the first update.
        counters = []
        for count in (0, 1, 2):
            label = f'audit-{count}'
            evidence = pair(label, count, ['camel', 'torch'] if count else ['camel'], True)
            cdir, tdir = work / (label + '-camel'), work / (label + '-torch')
            profile = cdir / 'profile.json'
            cuda_work = json.loads(profile.read_text())['device_work'] if profile.exists() else {}
            events = (json.loads((tdir / 'trace.json').read_text(encoding='utf8'))['traceEvents']
                      if count else [])
            copies = {key: sum(e['args']['bytes'] for e in events if e.get('cat') == 'gpu_memcpy'
                      and direction in e.get('name', '')) for key, direction in
                      [('to_device_bytes', 'Memcpy HtoD'), ('to_host_bytes', 'Memcpy DtoH')]}
            spans, waits = torch_waits(events)
            if count and (spans != count or not waits):
                reasons.append('PyTorch in-step synchronization evidence incomplete')
            counters.append(dict(camel=cuda_work, torch=dict(**copies, syncs=sum(waits.values())),
                                 torch_waits_by_api=waits, torch_step_spans=spans))
            if count and not any(e.get('cat') == 'kernel' for e in events):
                reasons.append('PyTorch trace contains no CUDA kernel')
        log = (cdir / 'run.log').read_text(encoding='utf8')
        pullbacks = pullback_bodies(log)
        if not pullbacks['all_device']:
            reasons.append('post-compile pullback retains host or unverified operations or calls')
        if not pullbacks['step_all_device']:
            reasons.append('post-compile step retains host or unverified operations or calls')
        fallback = records(log, 'TILES_PLACEMENT_FALLBACK')
        host_edges = [dict(graph=g['graph'], **edge) for g in records(log, 'TILES_RESIDENCY')
                      for edge in g['calls'] if edge['caller'] == 'device' and edge['callee_at'] == 'host']
        scopes = {g['graph'] for g in records(log, 'TILES_PLACEMENT') if g['body'] == 'gpu-required'}
        if fallback or host_edges or not {'step', 'loss', 'forward', 'attention'} <= scopes:
            reasons.append('scope fallback, host call, or missing required scope')
        vendor = cdir / 'vendor.log'
        trace = vendor.read_text(errors='replace') if vendor.exists() else ''
        vendor_devices = sorted(set(re.findall(r'\bGPU=(\d+)', trace)))
        if vendor_devices != [device] or evidence['torch']['torch']['device'] != args.device:
            reasons.append('CUDA device identity unverified')
        calls = gemm_shapes(trace)
        batch, seq, width = shape
        hidden = 12 if args.smoke else D_FF
        signatures = {(c['m'], c['n'], c['k'], c.get('batchCount', 1)) for c in calls}
        if (seq, seq, width // 4, batch * 4) not in signatures:
            reasons.append('missing f32 batched attention GEMM')
        for m, n in [(width, hidden), (hidden, width)]:
            if not any((a, b) == (m, n) and k * batches == seq * batch
                       for a, b, k, batches in signatures):
                reasons.append('missing f32 FFN weight-gradient GEMM')
        differences = []
        fields = ('to_device_bytes', 'to_host_bytes', 'syncs')
        if not all(all(f in c['camel'] for f in fields) for c in counters) or not all(
                c['camel'].get('kernels', 0) > 0 for c in counters[1:]):
            reasons.append('Camel device profile unavailable')
        else:
            for previous, current in zip(counters, counters[1:]):
                delta = {f: {k: current[k][f] - previous[k][f] for k in ('camel', 'torch')}
                         for f in fields}
                differences.append(delta)
                for field, sizes in delta.items():
                    if min(sizes.values()) < 0 or sizes['camel'] != sizes['torch']:
                        reasons.append('different measured ' + field)
        results['audit'] = dict(fallback=fallback, host_edges=host_edges, required_scopes=sorted(scopes),
                                vendor_devices=vendor_devices, float32_gemm_shapes=calls,
                                counters=counters, per_step_work=differences, pullbacks=pullbacks)
    results['formal_blockers'] = sorted(set(reasons))
    if reasons and not args.smoke:
        results['status'] = 'ineligible'
        save()
        raise SystemExit('Formal comparison blocked; see ' + str(work / 'report.json'))
    for trial in range(1 if args.smoke else 11):
        order = ['camel', 'torch'] if trial % 2 == 0 else ['torch', 'camel']
        row = pair(f'trial-{trial}', steps, order)
        row['order'] = order
        if not args.smoke:
            windows = timed_windows(row, 3, 10)
            row['windows'] = windows
            for k in order:
                row[k]['first_ms'] = row[k]['ns'][0] / 1e6
                row[k]['steady_ms'] = median(w['ms_per_step'][k] for w in windows)
                row[k]['fastest_window_ms'] = min(w['ms_per_step'][k] for w in windows)
        results['raw'].append(row)
        save()
    if installation(exe) != fingerprint:
        raise ValueError('Camel installation changed during the run')
    if not args.smoke:
        results['summary'] = {}
        results['bootstrap'] = dict(retained_pairs=10, resamples=DEFAULT_RESAMPLES,
                                    confidence=DEFAULT_CONFIDENCE, seed=1004)
        for metric in ('startup_ms', 'first_ms', 'steady_ms', 'fastest_window_ms'):
            samples = {k: [r[k][metric] for r in results['raw'][1:]] for k in ('camel', 'torch')}
            results['summary'][metric] = {k: report_distribution(v, 1004) for k, v in samples.items()}
            for k, v in samples.items():
                results['summary'][metric][k]['min_ci95_ms'] = bootstrap_ci(v, stat=min, seed=1004)
            results['summary'][metric]['camel_over_torch_ci'] = ratio_ci(*samples.values(), paired=True, seed=1004)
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
