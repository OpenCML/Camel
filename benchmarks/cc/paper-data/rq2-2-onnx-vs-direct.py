# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# RQ2-2: `onnx::run` against the direct call, on the training program's own inference.
#
# The reading is the spec's `RQ2-2` cell and nothing else: the trained network's inference through
# ONNX Runtime inside the training program, timed against the same inference called directly,
# paired, with the model build reported separately.
#
#   python benchmarks/cc/paper-data/rq2-2-onnx-vs-direct.py
#
# The program retrains (the training program's own sections, `with_grad` from `vjp`) and then
# measures one pair, so one run one pair; the pair is timed by `time::timed` inside the program,
# never by this driver's clock. Reps are separate runs: each one opens its own ONNX session, so
# `first_ms` is a cold session per run and `warm_ms` the same session's second call.
#
# Every value printed here comes from the program's own `RQ22 ` lines. Nothing is invented: a rep
# that faults leaves its row out and its error text goes to the meta.

import json
import os
import platform
import re
import shutil
import socket
import statistics
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..', '..'))
PROGRAM = 'benchmarks/rq2/c3_onnx_vs_direct.cml'
OUT_DIR = os.path.join(ROOT, 'out', 'readings-rq2-2')
REPS = int(os.environ.get('CAMEL_RQ22_REPS', '7'))
PASS = 'std::fvm'

CLAIM = ('"It takes \\mock{?} ms on `std::fvm` against 2.1 ms for the direct call". Answer: '
         '"Handing the small trained network to ONNX Runtime makes inference \\mock{?}x slower than '
         'the direct call."')

COLUMNS = ['rep', 'build_ms', 'direct_ms', 'onnx_first_ms', 'onnx_warm_ms',
           'ratio_first', 'ratio_warm', 'max_abs', 'logits_sum', 'logits_mean', 'agreement']


def as_ms(seconds):
    """A span the programme prints in seconds (`time::timed`), written in milliseconds."""
    return '' if seconds in ('', None) else str(float(seconds) * 1000.0)


def binary_path():
    binary = os.environ.get('CAMEL_BIN') or os.path.join(ROOT, 'out', 'latest', 'bin', 'camel')
    if not os.path.exists(binary) and os.path.exists(binary + '.exe'):
        binary = binary + '.exe'
    if not os.path.exists(binary):
        raise SystemExit('no camel binary: set CAMEL_BIN or install one under out/latest/bin')
    return binary


def load_average():
    try:
        with open('/proc/loadavg', 'r', encoding='utf-8') as f:
            return ' '.join(f.read().split()[:3])
    except OSError:
        return 'unreadable'


def parse_rq22(stdout):
    """The program's `RQ22 <key>=<value>` lines, as one dict per kind."""
    out = {'lines': [], 'error': []}
    for line in stdout.splitlines():
        stripped = line.strip()
        if not stripped.startswith('RQ22 '):
            continue
        out['lines'].append(stripped)
        parts = stripped.split()[1:]
        fields = {}
        bare = []
        for part in parts:
            if '=' in part:
                key, _, value = part.partition('=')
                fields[key] = value
            else:
                bare.append(part)
        if bare:
            for name in bare:
                if name in ('build_failed', 'run_failed'):
                    out['error'].append(fields.get('error', ''))
            continue
        if 'build_s' in fields:
            out.setdefault('pair', []).append(fields)
        elif 'max_abs' in fields:
            out.setdefault('answer', []).append(fields)
        elif 'agreement' in fields:
            out.setdefault('agreement', []).append(fields)
    return out


def main():
    binary = binary_path()
    started = time.strftime('%Y-%m-%dT%H:%M:%S%z')
    load_before = load_average()
    rows = []
    failures = []
    all_lines = []
    for rep in range(1, REPS + 1):
        proc = subprocess.run([binary, PROGRAM, PASS], cwd=ROOT, capture_output=True, text=True)
        all_lines.extend(proc.stdout.splitlines())
        parsed = parse_rq22(proc.stdout)
        pair = (parsed.get('pair') or [{}])[0]
        answer = (parsed.get('answer') or [{}])[0]
        agreement = (parsed.get('agreement') or [{}])[0].get('agreement', '')
        if proc.returncode != 0 or not pair:
            failures.append({'rep': rep, 'exit': proc.returncode,
                             'stderr': (proc.stderr or '').strip().splitlines()[-6:],
                             'rq22': parsed.get('error', [])})
            continue
        rows.append({
            'rep': rep,
            'build_ms': as_ms(pair.get('build_s', '')),
            'direct_ms': as_ms(pair.get('direct_s', '')),
            'onnx_first_ms': as_ms(pair.get('first_s', '')),
            'onnx_warm_ms': as_ms(pair.get('warm_s', '')),
            'ratio_first': pair.get('ratio_first', ''),
            'ratio_warm': pair.get('ratio_warm', ''),
            'max_abs': answer.get('max_abs', ''),
            'logits_sum': answer.get('logits_sum', ''),
            'logits_mean': answer.get('logits_mean', ''),
            'agreement': agreement,
        })
    load_after = load_average()
    ended = time.strftime('%Y-%m-%dT%H:%M:%S%z')

    os.makedirs(OUT_DIR, exist_ok=True)
    csv_path = os.path.join(OUT_DIR, 'onnx-run-vs-direct.csv')
    with open(csv_path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(','.join(COLUMNS) + '\n')
        for row in rows:
            f.write(','.join(str(row[c]) for c in COLUMNS) + '\n')

    def med(key):
        values = [float(r[key]) for r in rows if r[key] not in ('', None)]
        return statistics.median(values) if values else None

    def spread(key):
        values = [float(r[key]) for r in rows if r[key] not in ('', None)]
        return [min(values), max(values)] if values else None

    meta = {
        'claim_rq2_2': CLAIM,
        'spec': 'Camel-Archive/CC2027/eval/results/prelim-2026-12-04/paper-data/READINGS-SPEC.md: RQ2-2 onnx::run against the direct call',
        'program': PROGRAM,
        'pass': PASS,
        'command': f'{binary} {PROGRAM} {PASS}',
        'reps': REPS,
        'reps_kept': len(rows),
        'started': started,
        'ended': ended,
        'host_load_1m_before': load_before,
        'host_load_1m_after': load_after,
        'metric': {
            'units': 'the programme prints each span in seconds (`time::timed`, `_s` keys); this table records milliseconds (seconds * 1000), the unit its columns have always had',
            'direct_ms': 'time::timed(forward, xs) in the program, the trained mlp called directly',
            'onnx_first_ms': 'time::timed(runner, xs), the first onnx::run on a freshly built model',
            'onnx_warm_ms': 'time::timed(runner, xs), the second call on the same model',
            'build_ms': 'time::timed(build, xs), onnx::model opening the session, reported separately',
            'ratio': 'onnx run over the direct call, paired inside the same run',
        },
        'median': {
            'build_ms': med('build_ms'),
            'direct_ms': med('direct_ms'),
            'onnx_first_ms': med('onnx_first_ms'),
            'onnx_warm_ms': med('onnx_warm_ms'),
            'ratio_first': med('ratio_first'),
            'ratio_warm': med('ratio_warm'),
        },
        'range': {
            'build_ms': spread('build_ms'),
            'direct_ms': spread('direct_ms'),
            'onnx_first_ms': spread('onnx_first_ms'),
            'onnx_warm_ms': spread('onnx_warm_ms'),
        },
        'answer': {
            'outputs': (parse_rq22('\n'.join(all_lines)).get('answer') or [{}])[0].get('outputs', ''),
            'max_abs': (parse_rq22('\n'.join(all_lines)).get('answer') or [{}])[0].get('max_abs', ''),
            'logits_sum': (parse_rq22('\n'.join(all_lines)).get('answer') or [{}])[0].get('logits_sum', ''),
            'logits_mean': (parse_rq22('\n'.join(all_lines)).get('answer') or [{}])[0].get('logits_mean', ''),
            'agreement': sorted({(parse_rq22('\n'.join(all_lines)).get('agreement') or [{}])[0].get('agreement', '')}),
            'note': 'the onnx::run answer against the direct call, in the same run; max_abs 0.0 means '
                    'the two answers are the same bits, and logits_sum/logits_mean are the digits the '
                    'C0 eval of this program prints',
        },
        'previous_reading': {
            'file': 'Camel-Archive/CC2027/eval/results/prelim-2026-12-04/paper-data/c3-onnx-run-phases-prelim.csv',
            'program': 'benchmarks/rq2/c3_onnx_run.cml (a standalone program)',
            'binary': 'e89386c34beba449e4e90846ecf83ebecbeee687786af4237944dc1163068e84',
            'build_ms': [59.3, 66.5],
            'first_run_ms': [49.4, 54.2],
            'warm_run_ms': [42.0, 45.7],
            'comparable': 'the same trained net on the same data (its logits_sum -192.71596 / '
                          'logits_mean -0.18819918 are the digits this run prints too), but a different '
                          'program (standalone, not the training run\'s own inference) on a different '
                          'binary, so the values compare as the same shape and impl, not as a repeat',
        },
        'tree': os.environ.get('CAMEL_RQ22_TREE') or git(ROOT, 'rev-parse', 'HEAD'),
        'dirty': bool(os.environ.get('CAMEL_RQ22_DIRTY')) or bool(git(ROOT, 'status', '--porcelain', '-uall')),
        'binary': binary,
        'binary_sha256': sha256(binary),
        'machine': {
            'hostname': socket.gethostname(),
            'platform': platform.platform(),
            'cpu_count': os.cpu_count(),
            'python': sys.version.split()[0],
        },
        'failures': failures,
        'reading_kind': 'timing (ms), medians over separate runs; not comparable with readings taken '
                        'on an otherwise quiet host',
    }
    meta_path = os.path.join(OUT_DIR, 'meta.json')
    with open(meta_path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(meta, f, indent=2, ensure_ascii=False)
        f.write('\n')

    print('===RQ22-CSV===')
    with open(csv_path, 'r', encoding='utf-8') as f:
        sys.stdout.write(f.read())
    print('===RQ22-META===')
    with open(meta_path, 'r', encoding='utf-8') as f:
        sys.stdout.write(f.read())
    print(f'RQ22 tree={meta["tree"]} reps={len(rows)}/{REPS} exit={0 if len(rows) == REPS else 1}')
    return 0 if len(rows) == REPS else 1


def git(root, *args):
    try:
        return subprocess.run(['git', '-C', root, *args], capture_output=True, text=True).stdout.strip()
    except OSError:
        return ''


def sha256(path):
    import hashlib
    digest = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            digest.update(chunk)
    return digest.hexdigest()


if __name__ == '__main__':
    raise SystemExit(main())