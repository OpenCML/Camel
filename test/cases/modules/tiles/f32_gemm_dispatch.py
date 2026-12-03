"""Check the selected plan, the kernels benchmarked, and cuBLAS calls during outlined execution."""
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
PRODUCT = '[[1.0000001, -1.0000001, 0.0, 2.0000002], [4.0, 6.0, 8.0, -2.0]]'
GRADIENT = ('{ a: [[2.0, 8.0, 6.0], [2.0, 8.0, 6.0]], '
            'b: [[1.0000001, 1.0000001, 1.0000001, 1.0000001], '
            '[2.0, 2.0, 2.0, 2.0], [0.0, 0.0, 0.0, 0.0]] }')
SPECIAL = '[[inf, -inf, nan, inf], [-inf, inf, nan, -inf]]'
EMPTY = '[[0.0, 0.0, 0.0, 0.0], [0.0, 0.0, 0.0, 0.0]]'


def run(device, mode, *, safe=False, outlined=False, tiles_safe=False, measure=False):
    args = [EXE, '--devices', device, '--arg', f'mode={mode}', '--arg',
            f'measure={str(measure).lower()}', CASE]
    if safe:
        args.extend(['tensor::fuse', 'safe_fp=true'])
    args.append('std::macro')
    if outlined:
        args.append('tiles::compile')
        if tiles_safe:
            args.append('safe_fp=true')
    env = dict(os.environ, CAMEL_HOME=str(Path(EXE).resolve().parents[1]))
    if device != 'cpu' and outlined:
        # The outline report describes an unbound template. These cuBLAS API calls are emitted
        # when the scope runs with its actual inputs, independently of the intended plan.
        env.update(CUBLAS_LOGINFO_DBG='1', CUBLAS_LOGDEST_DBG='stderr')
    result = subprocess.run([*args, 'std::nvm'], cwd=ROOT, env=env, capture_output=True,
                            encoding='utf8', timeout=60)
    assert result.returncode == 0, (args, result.stdout, result.stderr)
    lines = result.stdout.splitlines()
    values = [line for line in lines if line.startswith(('[', '{ '))]
    expected = {2: GRADIENT, 3: SPECIAL, 4: EMPTY, 5: GRADIENT}.get(mode, PRODUCT)
    assert values == [expected] * (2 if measure else 1), (args, values, expected)
    reports = [json.loads(line) for line in lines if line.startswith('{"')]
    calls = re.findall(r'function[^\n]*\bcublasGemmEx\b[^\n]*called', result.stdout + result.stderr,
                       flags=re.IGNORECASE)
    return reports, len(calls)


def plan_stages(report):
    plans = [s['plan'] for s in report['segments']] if 'segments' in report else [report]
    return [stage['implementation'] for plan in plans for stage in plan['stages']]


def plans():
    for outlined in (False, True):
        for mode, safe, implementation in [
            (0, False, 'cublas_f32'), (1, False, 'standard'), (0, True, 'standard'),
            (4, False, 'standard'),
        ]:
            reports, _ = run('cpu', mode, safe=safe, outlined=outlined)
            assert plan_stages(reports[0]) == [implementation], (mode, safe, outlined, reports[0])
    reports, _ = run('cpu', 0, outlined=True, tiles_safe=True)
    assert plan_stages(reports[0]) == ['standard'], reports[0]


def batch_dispatch(library_available):
    # Hand products A0B0, A0B1, A1B0, A1B1. Changing either batch must change its answer.
    p00, p01 = [[1, 4], [3, 8]], [[8, 5], [18, 11]]
    p10, p11 = [[-1, 0], [2, -4]], [[-2, -1], [-2, -2]]
    env = dict(os.environ, CAMEL_HOME=str(Path(EXE).resolve().parents[1]),
               CUBLAS_LOGINFO_DBG='1', CUBLAS_LOGDEST_DBG='stderr')
    for mode, expected, entry in [
        (6, [p00, p11], 'cublasGemmStridedBatchedEx'),
        (7, [p00, p01], None), (8, [p00, p10], 'cublasGemmEx'),
        (9, [[p00, p01], [p10, p11]], None), (10, [p00, p11], None),
    ]:
        cmd = [EXE, '--devices', '0', '--arg', f'mode={mode}',
               CASE.with_name('f32_gemm_batched.cml'), 'std::macro', 'std::nvm']
        result = subprocess.run(cmd, env=env, cwd=ROOT, capture_output=True, encoding='utf8', timeout=60)
        assert result.returncode == 0, (mode, result.stdout, result.stderr)
        plan, value = map(json.loads, result.stdout.strip().splitlines())
        assert value == expected, (mode, value)
        assert plan_stages(plan) == ['cublas_f32' if entry else 'standard'], (mode, plan)
        calls = re.findall(r'function[^\n]*\b(cublasGemm(?:StridedBatched)?Ex)\b[^\n]*called',
                           result.stderr, flags=re.I)
        assert calls == ([entry] if entry and library_available else []), (mode, calls)
        if calls == ['cublasGemmStridedBatchedEx']:
            for operand in 'ABC':
                assert re.search(rf'\bstride{operand}:.*?val=4\b', result.stderr, re.I), result.stderr


def device():
    default_calls = 0
    for mode, safe in [(0, False), (1, False), (0, True), (2, False), (5, False)]:
        reports, _ = run('0', mode, safe=safe, measure=True)
        bench = reports[-1]
        actual = bench['optimized']['executed_implementations']
        proposed = plan_stages(bench['optimized']['plan'])
        library_products = {0: 1, 2: 3}.get(mode, 0) if not safe else 0
        assert proposed.count('cublas_f32') == library_products, (mode, safe, proposed)
        assert not bench['reference_policy']['library_matmul']
        assert 'cublas_f32' not in bench['unfused']['executed_implementations']
        assert actual.count('cublas_f32') in (0, library_products), (mode, safe, actual)
        for comparison in [bench['correctness_before'], bench['correctness_after']]:
            assert comparison['mismatches'] == 0, comparison
        if mode in (0, 1):
            assert bench['identical_device_code'] == ('cublas_f32' not in actual), (mode, safe, actual)
        _, calls = run('0', mode, safe=safe, outlined=True)
        assert calls == actual.count('cublas_f32'), (mode, safe, calls, actual)
        if mode == 0 and not safe:
            default_calls = calls
        print(f'mode={mode} safe={safe}: direct {actual}; outlined cuBLAS calls={calls}')
    for mode in (0, 2):
        _, calls = run('0', mode, outlined=True, tiles_safe=True)
        assert calls == 0, (mode, 'tiles::compile safe_fp=true', calls)
    _, special_calls = run('0', 3, outlined=True)
    assert special_calls == default_calls, (special_calls, default_calls)
    _, empty_calls = run('0', 4, outlined=True)
    assert empty_calls == 0, empty_calls
    batch_dispatch(default_calls > 0)


if __name__ == '__main__':
    if ARGS == ['cpu']:
        plans()
    elif ARGS == ['gpu']:
        device()
    else:
        raise SystemExit('usage: f32_gemm_dispatch.py [--camel PATH] cpu|gpu')
    print(f'f32 GEMM dispatch passed on {ARGS[0]}')
