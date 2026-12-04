# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Count the labels a Tiles pass leaves in the graph, on the install the case runs against.

The public pass case (`test/cases/modules/tiles/public_pass_graph.py`) asserts an exact number of
`tiles:run_preferred_resident` nodes and prints nothing before the assertion holds, so a failure
there leaves no number behind. This driver runs the same command the case runs and prints the
counts instead of asserting them: one line per label the case cares about, then every label the
document carries, so a count that moved can be read as "one region fewer" or "one name changed".

It reads the dump, not the program: `std::jgir` prints the document and `std::nop` drops the graph,
because a program run would follow the JSON with its own output.
"""
import json
import os
import subprocess
import sys
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = 'test/cases/modules/tiles/public_pass.cml'
PASS = 'tiles::compile'
LABELS = (
    'tiles:run_preferred_resident',
    'tiles:exec_block',
    'tiles:download_block',
    'tiles:retain_preferred',
    'tiles:download',
)


def binary_path():
    named = os.environ.get('CAMEL_BIN')
    if named:
        return Path(named)
    return ROOT / 'out' / 'latest' / 'bin' / ('camel.exe' if os.name == 'nt' else 'camel')


def main():
    exe = binary_path()
    env = dict(os.environ, CUDA_VISIBLE_DEVICES='-1')
    cmd = [str(exe), '--devices', 'cpu', PROGRAM, PASS, 'std::jgir', 'std::nop']
    print('LABELS command=' + ' '.join(cmd))
    result = subprocess.run(cmd, cwd=str(ROOT), env=env, capture_output=True, text=True)
    print('LABELS exit=' + str(result.returncode))
    if result.returncode != 0:
        tail = (result.stderr or '').strip()
        print('LABELS stderr=' + (tail[-2000:] if tail else '(empty)'))
        return 1
    data = json.loads(result.stdout)
    nodes = [node for graph in data['graphs'] for node in graph['nodes']]
    labels = Counter((node.get('label') or '(none)') for node in nodes)
    print('LABELS graphs=' + str(len(data['graphs'])) + ' nodes=' + str(len(nodes)))
    for name in LABELS:
        print('LABELS ' + name + '=' + str(labels.get(name, 0)))
    print('LABELS all=' + json.dumps(dict(sorted(labels.items())), ensure_ascii=False))
    return 0


if __name__ == '__main__':
    sys.exit(main())