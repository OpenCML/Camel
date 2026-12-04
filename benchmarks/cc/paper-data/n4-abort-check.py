# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# One check, for the dev-side defect the spec calls `opt-abort-grad`: "`std::opt` aborts 0xC0000409
# on a program with `with_grad`, variant trace". The question is whether it still aborts on this
# tree; the answer is the exit code and the error text, not a number.
#
#   - `variant_trace`  `training-residual-chain.cml 'std::profile variant_trace=true' std::opt std::fvm`
#                      (a program whose `train` builds its step with `with_grad`, plus the trace the
#                      defect names);
#   - `plain`          the same command without `variant_trace`, so a failure in the trace is told
#                      apart from a failure of `std::opt` itself.
#
# The driver prints each command's exit code and the tail of its stderr and always exits 0: a check
# whose whole answer is "it aborted" is a reading, not a red test.

import json
import os
import platform
import shlex
import socket
import subprocess
import sys

PROGRAM = 'benchmarks/cc/paper-data/training-residual-chain.cml'
CASES = [
    ('variant_trace', ['std::profile variant_trace=true', 'std::opt', 'std::fvm']),
    ('plain', ['std::opt', 'std::fvm']),
]


def tree_root():
    d = os.path.dirname(os.path.abspath(__file__))
    while True:
        if os.path.exists(os.path.join(d, '.git')):
            return d
        parent = os.path.dirname(d)
        if parent == d:
            raise SystemExit('no .git above ' + os.path.abspath(__file__))
        d = parent


def git(root, *args):
    return subprocess.run(['git', '-C', root] + list(args), capture_output=True, text=True).stdout.strip()


def main():
    root = tree_root()
    binary = os.path.join(root, 'out', 'latest', 'bin', 'camel')
    if not os.path.exists(binary):
        raise SystemExit('no camel binary under out/latest/bin')
    out = []
    for name, passes in CASES:
        command = [binary, PROGRAM] + passes
        proc = subprocess.run(command, capture_output=True, text=True, cwd=root)
        entry = {
            'case': name,
            'command': ' '.join(shlex.quote(c) for c in command),
            'exit_code': proc.returncode,
            'stdout_tail': proc.stdout.strip().splitlines()[-4:],
            'stderr_tail': proc.stderr.strip().splitlines()[-12:],
            'stderr_line_count': len(proc.stderr.strip().splitlines()),
        }
        out.append(entry)
        print(f'N4CHECK {name} exit={proc.returncode} stderr_lines={entry["stderr_line_count"]}')
        for line in entry['stderr_tail']:
            print('    ' + line)
    meta = {
        'question': 'does std::opt still abort on a program with with_grad (defect opt-abort-grad)?',
        'tree': git(root, 'rev-parse', 'HEAD'),
        'binary': binary,
        'machine': {'hostname': socket.gethostname(), 'platform': platform.platform()},
        'cases': out,
    }
    print('===N4CHECK-META===')
    print(json.dumps(meta, indent=2, ensure_ascii=False))
    print('N4CHECK ' + ('still aborts' if any(e['exit_code'] != 0 for e in out) else 'no abort'))


if __name__ == '__main__':
    main()