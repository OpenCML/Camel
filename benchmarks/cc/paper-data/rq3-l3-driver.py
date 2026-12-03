# The RQ3-L3 reading: the N1 chain's commit events and their outcomes -- one `[commit-check-count]`
# line that a profile build prints per commit -- over a few rounds, with the host's one-minute load
# sampled once per round.
# 
# Run by `benchmarks/cc/paper-data/rq3-l3.plan.toml` through the gate (`tool = "python"`), on the
# host, after the build the gate just made. It writes two files inside the tree and prints one
# summary block:
# 
#   out/readings-rq3-l3/n1-commits.csv     one row per commit event (round, event, tier, the four counts)
#   out/readings-rq3-l3/meta.json          tree sha, binary sha256, machine, the command verbatim,
#                                      per-round load1, the claim, and the verdict text
# 
# The command is the one the spec names (the commit-count entry of `READINGS-SPEC.md`): the training
# program of Fig. sup-training through `jit::compile tiles::compile std::fvm`, with
# `std::profile commit_check_counts=true` asking the profile build for the counts. A count is not a
# time: nothing here is a duration, and a run that aborts is reported with its exit code and the
# lines it printed before the abort, never replaced by a substitute program.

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
PASSES = ['std::profile commit_check_counts=true', 'jit::compile', 'tiles::compile', 'std::fvm']
LINE = re.compile(
    r'\[commit-check-count\] tier=(?P<tier>\w+) committed_graphs=(?P<committed>\d+) '
    r'before_graphs=(?P<before>\d+) encoded=(?P<encoded>\d+) asked=(?P<asked>\d+)')
CLAIM = ('"N1 checks composition along the training chain ... '
         'Every one of its \\mock{?} commits succeeds."')


def tree_root():
    """The checkout root: the first directory above this file that holds `.git`."""
    d = os.path.dirname(os.path.abspath(__file__))
    while True:
        if os.path.isdir(os.path.join(d, '.git')) or os.path.isfile(os.path.join(d, '.git')):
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

    # The training program reads `benchmarks/artifacts/rq2/*.npy`, which are generated, not
    # committed. The driver makes them itself rather than depending on which entry the runner
    # happens to start first: the data is an input of the reading, not a reading.
    data = os.path.join(root, 'benchmarks', 'artifacts', 'rq2', 'x.npy')
    if not os.path.exists(data):
        gen = subprocess.run([sys.executable, os.path.join(root, 'benchmarks', 'rq2', 'make_data.py')],
                             capture_output=True, text=True, cwd=root)
        if gen.returncode != 0:
            print('RQ3L3 make_data.py failed: ' + (gen.stderr.strip() or gen.stdout.strip()))
            raise SystemExit(1)

    command = [binary, PROGRAM] + PASSES
    command_text = ' '.join(shlex.quote(c) for c in command)
    rows = []
    per_round = []
    for r in range(1, rounds + 1):
        before = load1()
        proc = subprocess.run(command, capture_output=True, text=True, cwd=root)
        after = load1()
        events = LINE.findall(proc.stderr)
        for i, (tier, committed, before_g, encoded, asked) in enumerate(events, start=1):
            rows.append([r, i, tier, int(committed), int(before_g), int(encoded), int(asked), proc.returncode])
        per_round.append({
            'round': r,
            'exit_code': proc.returncode,
            'commit_events': len(events),
            'load1_before': before,
            'load1_after': after,
            'stderr_tail': proc.stderr.strip().splitlines()[-6:],
            'stdout_tail': proc.stdout.strip().splitlines()[-4:],
        })
        print(f'RQ3L3 round={r} exit={proc.returncode} commit_events={len(events)} '
              f'load1={before}->{after}')

    csv_path = os.path.join(root, out_dir, 'n1-commits.csv')
    with open(csv_path, 'w', encoding='utf-8', newline='') as f:
        f.write('round,event,tier,committed_graphs,before_graphs,encoded,asked,exit_code\n')
        for row in rows:
            f.write(','.join(str(v) for v in row) + '\n')

    tree = git(root, 'rev-parse', 'HEAD')
    dirty = git(root, 'status', '--porcelain', '-uall') != ''
    exits = sorted({p['exit_code'] for p in per_round})
    events = sorted({p['commit_events'] for p in per_round})
    if exits == [0] and len(events) == 1:
        verdict = (f'{events[0]} commit event(s) in every round, every round exited 0: '
                   f'every commit the chain made succeeded')
    else:
        verdict = (f'the chain did not complete every round (exit codes {exits}, '
                   f'commit events {events}); the abort and the lines before it are the reading')
    meta = {
        'claim': CLAIM,
        'spec': 'internal/reports/cc-prelim/READINGS-SPEC.md: RQ3-L3 N1 commit count',
        'program': PROGRAM,
        'command': command_text,
        'passes': PASSES,
        'tree': tree,
        'dirty': dirty,
        'binary': binary,
        'binary_sha256': sha256(binary),
        'machine': {
            'hostname': socket.gethostname(),
            'platform': platform.platform(),
            'cpu_count': os.cpu_count(),
        },
        'rounds': rounds,
        'per_round': per_round,
        'commit_events_total': len(rows),
        'verdict': verdict,
        'reading_kind': 'count (no timing is read from this run)',
    }
    meta_path = os.path.join(root, out_dir, 'meta.json')
    with open(meta_path, 'w', encoding='utf-8') as f:
        json.dump(meta, f, indent=2, ensure_ascii=False)
        f.write('\n')
    print('===RQ3L3-CSV===')
    with open(csv_path, 'r', encoding='utf-8') as f:
        print(f.read().strip())
    print('===RQ3L3-META===')
    with open(meta_path, 'r', encoding='utf-8') as f:
        print(f.read().strip())
    print(f'RQ3L3 {verdict}')
    print(f'RQ3L3 rows={len(rows)} tree={tree} binary_sha256={meta["binary_sha256"][:12]}')
    print(f'RQ3L3 wrote {csv_path} and {meta_path}')


if __name__ == '__main__':
    main()
