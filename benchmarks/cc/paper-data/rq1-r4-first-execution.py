# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""RQ1-R4: the first execution of a new version, and the executions after it.

Runs `first-execution.cml` in a fresh process N times (`rounds=20` each) and keeps three numbers
apart, each a single `time::timed` region in the programme:

  cold_s   the version's graph is built, compiled and run -- one timed region (graph built + compiled + first run), seconds
  first_s  the first call of a version whose graph was built outside the timers (compiled + first run), seconds
  warm_s   that same version's second call (the graph already exists), seconds

The programme prints the three spans in seconds (`time::timed`); this driver converts them to
nanoseconds, the unit the R4R lines and the readings report.

Two partitions of `cold_s` are reported because the ask names both: the first round of each fresh
process ("first round of a new process") and every round (each round is the first execution of a *new* version). The
median is over samples, never over a mean of means; the interval is a 95% percentile bootstrap that
resamples the samples, seeded so the interval is the same on every reading.

Nothing here is start-up: the module is compiled and the process started before `main`, and the
programme opens no timer there.
"""
import json
import os
import random
import re
import statistics
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = 'benchmarks/cc/paper-data/first-execution.cml'
RUNS = 12
ROUNDS = 20
RESAMPLES = 10000
SEED = 1204
LINE = re.compile(r'^R4 round=(\d+) cold_s=([0-9.eE+-]+) first_s=([0-9.eE+-]+) warm_s=([0-9.eE+-]+)$')


def binary_path():
    named = os.environ.get('CAMEL_BIN')
    if named:
        return Path(named)
    return ROOT / 'out' / 'latest' / 'bin' / ('camel.exe' if os.name == 'nt' else 'camel')


def run(argv):
    env = dict(os.environ, CUDA_VISIBLE_DEVICES='-1')
    return subprocess.run(
        [str(binary_path())] + argv, cwd=str(ROOT), env=env, capture_output=True, text=True
    )


def bootstrap(samples, seed=SEED):
    """The 95% percentile interval of the median, resampling the samples."""
    if not samples:
        return (0.0, 0.0)
    rng = random.Random(seed)
    count = len(samples)
    medians = []
    for _ in range(RESAMPLES):
        medians.append(statistics.median([samples[rng.randrange(count)] for _ in range(count)]))
    medians.sort()
    return (medians[int(0.025 * RESAMPLES)], medians[int(0.975 * RESAMPLES) - 1])


def report(label, samples):
    if not samples:
        print('R4R ' + label + ' n=0 nothing read')
        return
    low, high = bootstrap(samples)
    print(
        'R4R '
        + label
        + ' n=' + str(len(samples))
        + ' median_ns=' + str(statistics.median(samples))
        + ' median_ms=' + format(statistics.median(samples) / 1e6, '.4f')
        + ' ci_ns=[' + str(low) + ',' + str(high) + ']'
        + ' min_ns=' + str(min(samples))
        + ' max_ns=' + str(max(samples))
    )


def main():
    version = run(['--version'])
    print('R4R version=' + (version.stdout or version.stderr).strip().splitlines()[0])
    cold_first_round = []
    cold_all = []
    first_all = []
    warm_all = []
    per_run_cold = []
    per_run_first = []
    per_run_warm = []
    failures = 0
    for index in range(RUNS):
        result = run([PROGRAM, 'std::fvm'])
        if result.returncode != 0:
            failures += 1
            print('R4R run=' + str(index) + ' exit=' + str(result.returncode))
            print('R4R run=' + str(index) + ' stderr=' + (result.stderr or '').strip()[-800:])
            continue
        colds, firsts, warms = [], [], []
        for line in result.stdout.splitlines():
            match = LINE.match(line)
            if not match:
                continue
            round_index = int(match.group(1))
            cold_ns, first_ns, warm_ns = (int(round(float(part) * 1e9)) for part in match.groups()[1:])
            colds.append(cold_ns)
            firsts.append(first_ns)
            warms.append(warm_ns)
            cold_all.append(cold_ns)
            first_all.append(first_ns)
            warm_all.append(warm_ns)
            if round_index == 0:
                cold_first_round.append(cold_ns)
        if colds:
            per_run_cold.append(int(statistics.median(colds)))
            per_run_first.append(int(statistics.median(firsts)))
            per_run_warm.append(int(statistics.median(warms)))
    print('R4R runs=' + str(RUNS) + ' rounds=' + str(ROUNDS) + ' failed_runs=' + str(failures))
    report('cold_first_round', cold_first_round)
    report('cold_all_rounds', cold_all)
    report('first_all_rounds', first_all)
    report('warm_all_rounds', warm_all)
    report('cold_per_run_median', per_run_cold)
    report('first_per_run_median', per_run_first)
    report('warm_per_run_median', per_run_warm)
    summary = {
        'runs': RUNS,
        'rounds': ROUNDS,
        'failed_runs': failures,
        'cold_first_round': cold_first_round,
        'first_all': first_all,
        'warm_all': warm_all,
    }
    print('R4R samples=' + json.dumps(summary))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())