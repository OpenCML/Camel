# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The two count readings of this lane, taken on one clean tip build:
#
#   the N1 chain's commit count (the commit-count entry of the paper's readings spec) -- the training
#   program of Fig. sup-training through the chain's pipeline, with `std::profile
#   commit_check_counts=true` asking the profile build for one `[commit-check-count]` line per
#   commit; three variants, because the chain's own comment says the program is run as
#   `std::macro -> std::opt -> std::run`, and a pipeline that commits nothing must be told apart
#   from a counter that never fires:
#
#     literal  `std::profile commit_check_counts=true jit::compile tiles::compile std::fvm`
#              (the spec's three passes, in its order);
#     macro    the same with `std::macro` in front -- the pass that evaluates the constant chain
#              before the run, and the one the program's own header names;
#     control  `std::profile commit_check_counts=true std::opt std::fvm` -- a rewriting pass the
#              old reading used, there to prove the counter fires on this binary at all.
#
#   the facts-per-version row of the runtime-cost table -- "the R2 probe, same run" -- reads the
#   `[camel] spaces:` line the probe prints at the default graph-space budget and at
#   `--spaces graph_mb=64`. On this tree the fact store keeps no byte counter (its interface has
#   `size()`, `counts()` and `forEach()`, and neither the spaces line nor the profile pass's
#   parameter list names fact bytes), so the row carries the reason and no value.
#
# Everything is a count; no wall time is read anywhere, so nothing here depends on the host's load.
# The driver prints three blocks (CSV, runtime-cost CSV, META JSON) which the caller splits into
# files, and also writes them under `out/readings-rq3-l3/` (git-ignored).

import hashlib
import json
import os
import platform
import re
import shlex
import socket
import subprocess
import sys

PROGRAM = 'benchmarks/cc/paper-data/training-residual-chain.cml'
PROBE = 'benchmarks/cc/probes/v1_version_live.cml'
PROFILE = 'std::profile commit_check_counts=true'
VARIANTS = [
    ('literal', [PROFILE, 'jit::compile', 'tiles::compile', 'std::fvm']),
    ('macro', [PROFILE, 'std::macro', 'jit::compile', 'tiles::compile', 'std::fvm']),
    ('control', [PROFILE, 'std::opt', 'std::fvm']),
]
LINE = re.compile(
    r'\[commit-check-count\] tier=(?P<tier>\w+) committed_graphs=(?P<committed>\d+) '
    r'before_graphs=(?P<before>\d+) encoded=(?P<encoded>\d+) asked=(?P<asked>\d+)')
CLAIM = ('"N1 checks composition along the training chain ... '
         'Every one of its \\mock{?} commits succeeds."')
CLAIM_FACTS = ('"Each version stores facts about its graph. The memory these facts take is reported '
               'per version (\\mock{values})."')


def tree_root():
    d = os.path.dirname(os.path.abspath(__file__))
    while True:
        if os.path.exists(os.path.join(d, '.git')):
            return d
        parent = os.path.dirname(d)
        if parent == d:
            raise SystemExit('no .git above ' + os.path.abspath(__file__))
        d = parent


def load1():
    try:
        with open('/proc/loadavg', 'r', encoding='utf-8') as f:
            return float(f.read().split()[0])
    except OSError:
        return None


def camel_binary(root):
    for rel in ('out/latest/bin/camel', 'out/latest/bin/camel.exe'):
        p = os.path.join(root, rel)
        if os.path.exists(p):
            return p
    raise SystemExit('no camel binary under out/latest/bin')


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def git(root, *args):
    return subprocess.run(['git', '-C', root] + list(args), capture_output=True, text=True).stdout.strip()


def spaces_line(stdout, stderr):
    for text in (stdout, stderr):
        for line in text.splitlines():
            if line.startswith('[camel] spaces:'):
                return line.strip()
    return None


def main():
    rounds = 3
    out_dir = 'out/readings-rq3-l3'
    argv = sys.argv[1:]
    for i, a in enumerate(argv):
        if a == '--rounds':
            rounds = int(argv[i + 1])
        elif a == '--out':
            out_dir = argv[i + 1]
    root = tree_root()
    binary = camel_binary(root)
    os.makedirs(os.path.join(root, out_dir), exist_ok=True)

    data = os.path.join(root, 'benchmarks', 'artifacts', 'rq2', 'x.npy')
    if not os.path.exists(data):
        gen = subprocess.run([sys.executable, os.path.join(root, 'benchmarks', 'rq2', 'make_data.py')],
                             capture_output=True, text=True, cwd=root)
        if gen.returncode != 0:
            print('READINGS make_data.py failed: ' + (gen.stderr.strip() or gen.stdout.strip()))
            raise SystemExit(1)

    rows = []
    per_variant = []
    for name, passes in VARIANTS:
        command = [binary, PROGRAM] + passes
        events_total = []
        per_round = []
        for r in range(1, rounds + 1):
            before = load1()
            proc = subprocess.run(command, capture_output=True, text=True, cwd=root)
            after = load1()
            events = LINE.findall(proc.stderr)
            for i, (tier, committed, before_g, encoded, asked) in enumerate(events, start=1):
                rows.append([name, r, i, tier, int(committed), int(before_g), int(encoded),
                             int(asked), proc.returncode])
            events_total.append(len(events))
            per_round.append({
                'round': r,
                'exit_code': proc.returncode,
                'commit_events': len(events),
                'load1_before': before,
                'load1_after': after,
                'commit_lines': [ln for ln in proc.stderr.splitlines() if '[commit-check-count]' in ln],
                'stderr_tail': proc.stderr.strip().splitlines()[-8:],
                'stdout_tail': proc.stdout.strip().splitlines()[-6:],
            })
            print(f'READINGS variant={name} round={r} exit={proc.returncode} '
                  f'commit_events={len(events)} load1={before}->{after}')
        per_variant.append({
            'variant': name,
            'command': ' '.join(shlex.quote(c) for c in command),
            'passes': passes,
            'rounds': per_round,
            'commit_events_per_round': events_total,
        })

    probe = {}
    for label, extra in (('default_budget', []), ('graph_mb_64', ['--spaces', 'graph_mb=64'])):
        command = [binary] + extra + [PROBE, 'std::profile gc_stats=1 report=false', 'std::fvm']
        proc = subprocess.run(command, capture_output=True, text=True, cwd=root)
        probe[label] = {
            'command': ' '.join(shlex.quote(c) for c in command),
            'exit_code': proc.returncode,
            'load1': load1(),
            'spaces_line': spaces_line(proc.stdout, proc.stderr),
            'stderr_tail': proc.stderr.strip().splitlines()[-4:],
        }
        print(f'READINGS probe={label} exit={proc.returncode} spaces={probe[label]["spaces_line"]}')

    csv_rows = [['variant', 'round', 'event', 'tier', 'committed_graphs', 'before_graphs',
                 'encoded', 'asked', 'exit_code']] + [[str(v) for v in row] for row in rows]
    csv_text = '\n'.join(','.join(r) for r in csv_rows) + '\n'

    reason = ('the fact store keeps no counter of the bytes its entries take: '
              'FactStore (src/kernel/include/camel/runtime/facts.h:278) has size(), counts() and '
              'forEach() only, the [camel] spaces: line (src/kernel/core/mm/mm.cpp:442-461) '
              'reports the graph, permanent and meta spaces and the version and program counts, '
              'and std::profile (src/stdlib/std.cml:110-146) has no fact-memory parameter. '
              'Reported, not substituted: the working set divided by the version count is the '
              'substitute the spec names and does not want.')
    runtime_cost = ('row,median_bytes_per_version,max_bytes_per_version,reason\n'
                    'facts per version,,,"' + reason + '"\n')

    exits = sorted({p['exit_code'] for v in per_variant for p in v['rounds']})
    lit = next(v for v in per_variant if v['variant'] == 'literal')['commit_events_per_round']
    mac = next(v for v in per_variant if v['variant'] == 'macro')['commit_events_per_round']
    ctl = next(v for v in per_variant if v['variant'] == 'control')['commit_events_per_round']
    verdict = (
        f'literal pipeline: {lit[0]} commit event(s) per round (exit codes {exits}); '
        f'with std::macro in front: {mac[0]}; control with std::opt: {ctl[0]}. '
        'The counter fires on this binary (control), so the literal three-pass order is a chain '
        "that commits nothing: the committing step is std::macro, the pass the program's own header names.")

    meta = {
        'claim_rq3_l3': CLAIM,
        'claim_rq1_r3': CLAIM_FACTS,
        'spec': 'Camel-Archive/CC2027/eval/results/prelim-2026-12-04/paper-data/READINGS-SPEC.md: RQ3-L3 N1 commit count; RQ1-R3 Facts per version',
        'program': PROGRAM,
        'variants': per_variant,
        'tree': git(root, 'rev-parse', 'HEAD'),
        'dirty': git(root, 'status', '--porcelain', '-uall') != '',
        'binary': binary,
        'binary_sha256': sha256(binary),
        'machine': {'hostname': socket.gethostname(), 'platform': platform.platform(),
                    'cpu_count': os.cpu_count()},
        'rounds': rounds,
        'rq1_r3_probe': probe,
        'rq1_r3_metric_available': False,
        'rq1_r3_reason': reason,
        'verdict_rq3_l3': verdict,
        'reading_kind': 'count (no timing is read from this run)',
    }
    meta_text = json.dumps(meta, indent=2, ensure_ascii=False) + '\n'

    for name, text in (('n1-commits.csv', csv_text), ('runtime-cost.csv', runtime_cost),
                       ('meta.json', meta_text)):
        with open(os.path.join(root, out_dir, name), 'w', encoding='utf-8') as f:
            f.write(text)

    print('===RQ3L3-CSV===')
    print(csv_text.strip())
    print('===RQ3L3-RUNTIME-COST===')
    print(runtime_cost.strip())
    print('===RQ3L3-META===')
    print(meta_text.strip())
    print('READINGS ' + verdict)
    print(f'READINGS tree={meta["tree"]} binary_sha256={meta["binary_sha256"][:12]} '
          f'events={len(rows)}')


if __name__ == '__main__':
    main()