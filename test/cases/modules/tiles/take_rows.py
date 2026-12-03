"""Compare a strict CUDA take and its resident entry with NodeVM on the same indices."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test' / 'tools'))
from camel_arg import camel_from_argv

EXE, MODES = camel_from_argv(ROOT)
CASE = Path(__file__).with_suffix('.cml')
SOURCE_LINE, = [(number, line) for number, line in enumerate(CASE.read_text().splitlines(), 1)
                if 'return take(values, indices)' in line]
TAKE_SITE = f'{CASE.name}:{SOURCE_LINE[0]}:{SOURCE_LINE[1].index("take(") + 1}'


def reading(device, kind, first, second, empty, resident):
    flags = dict(kind=kind, first=first, second=second, empty=empty, resident=resident)
    args = [part for key, value in flags.items()
            for part in ('--arg', f'{key}={str(value).lower()}')]
    pipeline = ['tiles::compile', 'std::nvm'] if device != 'cpu' else ['std::nvm']
    result = subprocess.run([EXE, '--diag-format', 'text', '--devices', device, *args, CASE, *pipeline], cwd=ROOT,
                            env=dict(os.environ, CAMEL_HOME=str(Path(EXE).resolve().parents[1])),
                            capture_output=True, text=True, encoding='utf-8', timeout=30)
    output = [line for line in result.stdout.splitlines() if not line.startswith('TILES_')]
    errors = [line for line in result.stderr.splitlines() if line.startswith('error[')]
    rows = [[[9007199254740993, -9007199254740995], [3, 4], [5, -7]], [[], [], []], []][kind]
    indices = [] if empty else [0, first, second]
    invalid = next((index for index in indices if not 0 <= index < len(rows)), None)
    if invalid is None:
        expected = [str([len(indices), 0 if kind == 1 else 2]), str([rows[i] for i in indices])]
        if resident:
            expected.insert(0, 'resident call returned')
        check = result.returncode == 0 and output == expected and not errors
    else:
        expected = (f'error[RuntimeDiag::IndexOutOfRange]: Index {invalid} is out of range '
                    f'for the first dimension of the input tensor of length {len(rows)}.')
        check = (result.returncode == 1 and not output and errors == [expected]
                 and TAKE_SITE in result.stderr)
    if not check:
        raise AssertionError(f'{device=} {flags=} (exit {result.returncode}):\n'
                             f'{result.stdout}\n{result.stderr}')


if __name__ == '__main__':
    if MODES not in (['cpu'], ['gpu']):
        raise SystemExit('usage: take_rows.py [--camel PATH] cpu|gpu')
    cases = [
        (0, 2, 0, False), (0, -1, 3, False), (0, 9007199254740993, -9, False),
        (1, 2, 0, False), (1, -9007199254740995, 3, False),
        (2, -1, 3, False), (2, 2, 0, True), (0, 2, 0, True),
    ]
    for case in cases:
        reading('cpu', *case, resident=False)
        if MODES == ['gpu']:
            reading('0', *case, resident=False)
            reading('0', *case, resident=True)
    print(f'take: {len(cases)} input cases passed on {MODES[0]}')
