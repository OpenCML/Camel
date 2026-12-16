"""Compare native and device softmax at each documented floating-point boundary."""

import argparse
import json
import math
import os
from pathlib import Path
import struct
import subprocess


CASE = Path(__file__).with_suffix('.cml')


def f32(value):
    return struct.unpack('<f', struct.pack('<f', value))[0]


def words(*values):
    return struct.unpack(f'<{len(values)}I', struct.pack(f'<{len(values)}f', *values))


def nan(word):
    return (word & 0x7fffffff) > 0x7f800000


def run(camel, env, devices, *passes):
    result = subprocess.run(
        [str(camel), '--devices', devices, str(CASE), 'tiles::compile', *passes],
        env=env, capture_output=True, text=True, timeout=45,
    )
    assert result.returncode == 0, result.stdout + result.stderr
    assert 'no device for a #on(tiles::gpu(0)) scope' not in result.stderr, result.stderr
    return result.stdout


def tensors(output):
    lines = [line for line in output.splitlines() if not line.startswith('TILES_')]
    assert len(lines) % 3 == 0, output
    values = {}
    for name, shape, data in zip(lines[::3], lines[1::3], lines[2::3]):
        extents = json.loads(shape)
        count = math.prod(extents)
        values[name] = (extents, struct.unpack(f'<{count}I', bytes(json.loads(data))))
    return values


def assert_forward(values):
    dimensions, term_bits = values['terms']
    assert dimensions == [2, 3], dimensions
    terms = struct.unpack('<6f', struct.pack('<6I', *term_bits))
    result = []
    for row in range(0, len(terms), 3):
        lane = terms[row:row + 3]
        total = 0.0
        for term in lane:
            total += term
        result.extend(term / f32(total) for term in lane)
    canonical = words(*result)
    assert values['first'] == ([2, 3], canonical), values['first']
    assert values['first_transposed'] == ([3, 2], tuple(canonical[i] for i in [0, 3, 1, 4, 2, 5]))

    # Only the exp operation has a declared 2-ULP bound. All later stages above match exactly.
    expected = words(*(math.exp(x) for x in [0.0, -3.0, -0.5, -1.0, 0.0, -1.5]))
    assert all(abs(got - want) <= 2 for got, want in zip(term_bits, expected)), (term_bits, expected)


def assert_special(values, name, finite):
    shape, bits = values[name]
    assert shape == [6, 2]
    # CPU and CUDA are allowed different NaN representations. Finite outputs still use exact bits.
    for i, word in enumerate(bits):
        assert (word == finite[i] if i in finite else nan(word)), (name, i, hex(word))


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--camel', required=True, type=Path)
    camel = parser.parse_args().camel.resolve()
    env = dict(os.environ, CAMEL_HOME=str(camel.parent.parent))
    gir = run(camel, env, '0', 'std::gir', 'std::nop')
    assert 'tiles:run_preferred_resident' in gir, gir
    cpu = tensors(run(camel, env, 'cpu', 'std::nvm'))
    gpu = tensors(run(camel, env, '0', 'std::nvm'))

    expected_gradient = words(33554432.0, 0.0625, -33554432.0, 0.40625)
    for values in (cpu, gpu):
        assert_forward(values)
        assert values['rebound'] == ([3, 2], words(0, 1, 0, 1, 0, 1))
        assert values['rebound_transposed'] == ([2, 3], words(0, 0, 0, 1, 1, 1))
        assert values['empty'] == values['empty_gradient'] == ([2, 0], ())
        assert values['empty_transposed'] == values['empty_gradient_transposed'] == ([0, 2], ())
        assert values['gradient'] == ([1, 4], expected_gradient)
        assert values['gradient_transposed'] == ([4, 1], expected_gradient)
        assert values['single'] == ([1], words(1))
        assert_special(values, 'special', dict(zip([6, 7, 10, 11], words(1, 0, 0.5, 0.5))))
        assert_special(values, 'special_gradient', dict.fromkeys([6, 7, 10, 11], 0))
    print('softmax CPU/CUDA boundaries and gradient bits passed')


if __name__ == '__main__':
    main()
