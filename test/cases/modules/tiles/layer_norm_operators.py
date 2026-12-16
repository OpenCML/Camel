"""Compare LayerNorm and each VJP output before and after CUDA lowering."""

import argparse
import json
import math
import os
from pathlib import Path
import struct
import subprocess


CASE = Path(__file__).with_suffix('.cml')


def run(camel, env, devices, *passes):
    result = subprocess.run(
        [str(camel), '--devices', devices, str(CASE), 'tiles::compile', *passes],
        env=env, capture_output=True, text=True, timeout=45,
    )
    assert result.returncode == 0, result.stdout + result.stderr
    assert 'no device for a #on(tiles::gpu(0)) scope' not in result.stderr, result.stderr
    return result.stdout


def read(output):
    lines = [line for line in output.splitlines() if not line.startswith('TILES_')]
    assert len(lines) % 3 == 0, output
    tensors = {}
    for name, shape, payload in zip(lines[::3], lines[1::3], lines[2::3]):
        extents = json.loads(shape)
        data = bytes(json.loads(payload))
        tensors[name] = (extents, struct.unpack(f'<{math.prod(extents)}I', data))
    return tensors


def f32_bits(*values):
    return struct.unpack(f'<{len(values)}I', struct.pack(f'<{len(values)}f', *values))


def is_nan(word):
    return (word & 0x7fffffff) > 0x7f800000


def main():
    cli = argparse.ArgumentParser()
    cli.add_argument('--camel', required=True, type=Path)
    camel = cli.parse_args().camel.resolve()
    env = dict(os.environ, CAMEL_HOME=str(camel.parent.parent))
    graph = run(camel, env, '0', 'std::gir', 'std::nop')
    for label in ('tensor:layer_norm', 'tensor:layer_norm_grad', 'tiles:run_preferred_resident'):
        assert f'label="{label}"' in graph, graph
    cpu = read(run(camel, env, 'cpu', 'std::nvm'))
    gpu = read(run(camel, env, '0', 'std::nvm'))
    assert gpu.keys() == cpu.keys()
    for name, (shape, values) in cpu.items():
        device_shape, actual = gpu[name]
        assert device_shape == shape, (name, shape, device_shape)
        for i, (want, got) in enumerate(zip(values, actual)):
            assert got == want or (is_nan(got) and is_nan(want)), (name, i, hex(want), hex(got))
    assert gpu['shifted'] == ([2, 2], f32_bits(0.0, 2.0, -2.0, 0.0))
    assert gpu['shifted_input'] == ([2, 2], f32_bits(0.0, 0.0, 0.0, 0.0))
    assert gpu['shifted_gamma'] == ([2], f32_bits(1.0, 12.0))
    assert gpu['shifted_beta'] == ([2], f32_bits(-1.0, 12.0))
    assert gpu['default'] == gpu['explicit_default']
    assert gpu['no_rows'] == ([0, 2, 3], ())
    assert gpu['no_columns'] == gpu['empty_input'] == ([2, 0], ())
    assert gpu['empty_gamma'] == gpu['empty_beta'] == ([0], ())
    assert all(map(is_nan, gpu['invalid_sqrt'][1]))
    assert gpu['beta_only'] == gpu['shifted_beta']
    print('layer norm CPU/CUDA forward and all gradient bits passed')


if __name__ == '__main__':
    main()
