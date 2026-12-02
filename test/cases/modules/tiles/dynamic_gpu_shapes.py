"""Exercise one generic graph with two matrix shapes and inspect its outlined CUDA calls."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test' / 'tools'))
from camel_arg import camel_from_argv

EXE, ARGS = camel_from_argv(ROOT)
CASE = Path(__file__).with_suffix('.cml')
EXPECTED = [
    ['[[22.0, 28.0], [9.0, 10.0]]', '[[5.0, -4.0, -6.0]]'],
    ['{ a: [[3.0, 7.0, 11.0], [3.0, 7.0, 11.0]], b: [[0.0, 0.0], [2.0, 2.0], [5.0, 5.0]] }',
     '{ a: [[1.0, 7.0]], b: [[2.0, 2.0, 2.0], [-1.0, -1.0, -1.0]] }'],
    ['[[0.7615942]]'],
    ['11.0'],
]


def run(device, mode, *passes, status=0, case=CASE):
    args = [EXE, '--devices', device, '--arg', f'mode={mode}', case, 'std::macro', *passes]
    env = dict(os.environ, CAMEL_HOME=str(Path(EXE).resolve().parents[1]))
    if device != 'cpu':
        env.update(CUBLAS_LOGINFO_DBG='1', CUBLAS_LOGDEST_DBG='stderr')
    result = subprocess.run(args, env=env, cwd=ROOT, encoding='utf8', capture_output=True, timeout=60)
    assert result.returncode == status, (args, result.stdout, result.stderr)
    return result.stdout + result.stderr


def check_values(text, expected):
    values = [line for line in text.splitlines() if line.startswith(('[', '{ ', '11.0'))]
    assert values == expected, (values, expected)


def check_graph():
    graph = run('cpu', 0, 'tiles::compile', 'std::gir', 'std::nop')
    for op in ('matmul', 'matmul_grad_lhs', 'matmul_grad_rhs'):
        assert re.search(fr'label="tensor:{op}"[^\n]*value_type="f32\[\.\.\.\]"', graph), op
    assert '(__tiles_input_0__: f32[...], __tiles_input_1__: f32[...]) => f32[...]' in graph
    assert re.search(r'label="tensor:tanh"[^\n]*tiles\.placement=\\"cpu\\"', graph)
    assert re.search(r'label="tiles:run_preferred_resident"[^\n]*Device<f32\[\.\.\.\]>', graph)


def library_matmul_available():
    # The driver can be installed without cuBLAS. Query an actual launch to distinguish
    # that configuration from an accidental host replay of every ordinary function call.
    calibration = run('0', 4, 'std::nvm')
    report = next(json.loads(line) for line in calibration.splitlines() if line.startswith('{"'))
    actual = report['optimized']['executed_implementations']
    assert actual in (['cublas_f32'], ['standard']), actual
    return actual == ['cublas_f32']


def cublas_calls(result):
    return len(re.findall(r'function[^\n]*\bcublasGemmEx\b[^\n]*called', result, re.I))


def device():
    library = library_matmul_available()
    for mode, products in enumerate((2, 6, 1)):
        result = run('0', mode, 'tiles::compile', 'std::nvm')
        check_values(result, EXPECTED[mode])
        calls = cublas_calls(result)
        assert calls == products * library, (mode, library, calls)
        print(f'mode={mode} cuBLAS calls={calls}')
    error = run('0', 3, 'tiles::compile', 'std::nvm', status=1)
    for detail in ('GpuScopeNoDeviceProgram', CASE.name + ':9:14', "scope 'product/tiles.region/0'",
                   "operator 'tensor:matmul'", 'rank >= 2'):
        assert detail in error, error
    check_values(error, [])


if __name__ == '__main__':
    if ARGS == ['cpu']:
        check_graph()
        for mode, values in enumerate(EXPECTED):
            check_values(run('cpu', mode, 'tiles::compile', 'std::nvm'), values)
    elif ARGS == ['gpu']:
        device()
    else:
        raise SystemExit('usage: dynamic_gpu_shapes.py [--camel PATH] cpu|gpu')
    print('dynamic GPU shapes passed on ' + ARGS[0])
