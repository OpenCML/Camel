"""Exercise the f64 label loss, f32 logits gradient and their ordered entry faults."""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test' / 'tools'))
from camel_arg import camel_from_argv

EXE, MODES = camel_from_argv(ROOT)
CASE = Path(__file__).with_suffix('.cml')
LOSS = '667.5020727510375'
GRADIENT = ('[[0.12587859, -0.11087349, -0.015005096], [-0.055555556, 0.11111111, '
            '-0.055555556], [-0.16666667, 0.16666667, -0.0]]')


def check(domain, first, second, backward, device):
    op = 'softmax_cross_entropy_grad' if backward else 'softmax_cross_entropy'
    args = ['--arg', f'domain={domain}', '--arg', f'first={first}', '--arg', f'second={second}',
            '--arg', f'backward={str(backward).lower()}', '--arg', 'measure=false']
    passes = ['std::nvm'] if device == 'cpu' else ['tiles::compile', 'std::nvm']
    result = subprocess.run([EXE, '--devices', device, *args, CASE, *passes],
                            env=dict(os.environ, CAMEL_HOME=str(Path(EXE).resolve().parents[1])),
                            cwd=ROOT, capture_output=True, text=True, encoding='utf8', timeout=30)
    output = [line for line in result.stdout.splitlines() if not line.startswith('TILES_')]
    errors = [line for line in result.stderr.splitlines()
              if line.startswith('error[') or ': [Error]: ' in line]
    if domain == 0 and first == second == 1:
        correct = result.returncode == 0 and not errors and output == [GRADIENT if backward else LOSS]
    else:
        if domain == 3:
            name = 'RuntimeDiag::TensorDimensionMismatch'
            message = f"Array shape mismatch in '{op}': requires one label per logits row."
        elif domain == 1:
            kernel = 'softmax_cross_entropy_labels_grad' if backward else 'softmax_cross_entropy_labels'
            name = 'RuntimeDiag::RuntimeError'
            message = (f'An error has occurred: {kernel}: {op} '
                       'requires non-empty batch and class dimensions.')
        else:
            extent, bad = (0, 0) if domain == 2 else (3, first)
            name = 'RuntimeDiag::IndexOutOfRange'
            message = (f'Index {bad} is out of range for the class dimension of {op} '
                       f'of length {extent}.')
        token = 'return ' + op + '('
        source, = ((n, line) for n, line in enumerate(CASE.read_text().splitlines(), 1)
                   if token in line)
        site = f'{CASE.name}:{source[0]}:{source[1].index(op) + 1}'
        pretty = errors == [f'error[{name}]: {message}'] and site in result.stderr
        short = (len(errors) == 1 and f'{site}: [Error]: {message} ' in errors[0]
                 and f'(name={name}, code=' in errors[0])
        correct = result.returncode == 1 and not output and (pretty or short)
    if not correct:
        raise AssertionError(f'{device=} {domain=} {first=} {second=} {backward=}\n'
                             f'{result.stdout}\n{result.stderr}')


if __name__ == '__main__':
    if MODES not in (['cpu'], ['gpu']):
        raise SystemExit('usage: label_loss.py [--camel PATH] cpu|gpu')
    device = 'cpu' if MODES == ['cpu'] else '0'
    inputs = [
        (0, 1, 1), (0, -9007199254740995, 9007199254740993), (0, 4, -1),
        (1, 3, 1), (2, -1, 4), (3, -1, 4),
    ]
    for arguments in inputs:
        for backward in (False, True):
            check(*arguments, backward, device)
    print(f'label loss: forward and gradient passed for {len(inputs)} input cases on {MODES[0]}')
