# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Read how many facts each graph version stores, and the versions the probe keeps alive.

RQ1-R3 asks for "facts per version". The fact store has no byte counter, and its `counts()` is an
operation count (`puts`, `hits`, `misses`, `stale`, `revalidated`, `computed`), not an entry count
per version -- `src/kernel/runtime/facts.h` and `src/kernel/facts/include/camel/facts/facts.h`
both declare `Counts` that way. What the store does report about *what is stored* is the dump:
every `FACT` line carries `stamp.revisions`, the graph and revision each fact was computed for, so
a version is `(graph, revision)` and its fact count is the number of lines naming it. This driver
counts that, and prints the median and the maximum over versions.

The second case runs the R2 probe itself (`benchmarks/cc/probes/v1_version_live.cml`) with the
flags its header names, at the default graph-space budget and at `--spaces graph_mb=64`, and prints
the `[camel] spaces:` line: how many versions were alive at once, and the peak bytes of the graph
space. Same run as the ask, so the two halves describe the same tree.

Nothing here is timed: the probe header says the counting class is not a timing reading.
"""
import json
import os
import re
import statistics
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PROBE = 'benchmarks/cc/probes/v1_version_live.cml'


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


def median_or_zero(values):
    return statistics.median(values) if values else 0


def fact_counts():
    """The facts the compiled probe stores, counted per (graph, revision) version."""
    # `--facts` belongs to the `inspect` subcommand (`camel inspect [options] <file>`), not to a
    # run: the word is the first of the command line, and a flag after the target would be read as
    # a pass.
    result = run(['inspect', '--facts', PROBE])
    print('R13 facts exit=' + str(result.returncode))
    if result.returncode != 0:
        tail = (result.stderr or '').strip()
        print('R13 facts stderr=' + (tail[-1500:] if tail else '(empty)'))
        return 1
    lines = [line for line in result.stdout.splitlines() if line.startswith('FACT ')]
    print('R13 facts lines=' + str(len(lines)))
    per_version = Counter()
    per_kind = Counter()
    classes = Counter()
    unparsed = 0
    for line in lines:
        try:
            fact = json.loads(line[len('FACT '):])
        except json.JSONDecodeError:
            unparsed += 1
            continue
        per_kind[fact.get('kind', '?')] += 1
        classes[fact.get('class', '?')] += 1
        stamp = fact.get('stamp') or {}
        revisions = stamp.get('revisions') or []
        key = tuple(sorted((rev.get('graph', '?'), rev.get('revision', 0)) for rev in revisions))
        per_version[key or (('<no stamp>', 0),)] += 1
    counts = sorted(per_version.values())
    print('R13 facts unparsed=' + str(unparsed))
    print('R13 facts versions=' + str(len(per_version)))
    print('R13 facts median=' + str(median_or_zero(counts)))
    print('R13 facts max=' + str(max(counts) if counts else 0))
    print('R13 facts min=' + str(min(counts) if counts else 0))
    if len(counts) > 1:
        print('R13 facts p90=' + str(counts[min(len(counts) - 1, int(len(counts) * 0.9))]))
    print('R13 facts classes=' + json.dumps(dict(sorted(classes.items())), ensure_ascii=False))
    print('R13 facts kinds=' + json.dumps(dict(sorted(per_kind.items())), ensure_ascii=False))
    shown = 0
    for key, count in sorted(per_version.items(), key=lambda kv: (-kv[1], kv[0]))[:12]:
        print('R13 version ' + json.dumps([list(part) for part in key]) + ' facts=' + str(count))
        shown += 1
    return 0


SPACES = re.compile(r'^\[camel\] spaces: (.*)$')


def probe_run(label, extra):
    """One probe run: the program's own line, and its `[camel] spaces:` line."""
    result = run(extra + [PROBE, 'std::profile gc_stats=1 report=false hints=false', 'std::fvm'])
    program = [line for line in result.stdout.splitlines() if line.startswith('v1 ')]
    spaces = []
    for line in result.stderr.splitlines():
        match = SPACES.match(line)
        if match:
            spaces.append(match.group(1))
    print('R13 probe ' + label + ' exit=' + str(result.returncode))
    print('R13 probe ' + label + ' program=' + (program[-1] if program else '(none)'))
    for index, body in enumerate(spaces):
        print('R13 probe ' + label + ' spaces' + str(index) + '=' + body)
    if not spaces:
        tail = (result.stderr or '').strip().splitlines()[-3:]
        print('R13 probe ' + label + ' stderr=' + ' | '.join(tail))
    return 0 if result.returncode == 0 else 1


def main():
    which = sys.argv[1] if len(sys.argv) > 1 else 'all'
    if which == 'all':
        codes = [fact_counts(), probe_run('default', []), probe_run('graph_mb64', ['--spaces', 'graph_mb=64'])]
        return 0 if all(code == 0 for code in codes) else 1
    if which == 'facts':
        return fact_counts()
    if which == 'probe_default':
        return probe_run('default', [])
    if which == 'probe_small_graph_space':
        return probe_run('graph_mb64', ['--spaces', 'graph_mb=64'])
    print('R13 unknown case ' + which)
    return 2


if __name__ == '__main__':
    sys.exit(main())