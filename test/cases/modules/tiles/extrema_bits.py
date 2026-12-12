"""Raw IEEE extrema payloads through generated kernels and the CPU reference."""
import ast
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[4]
scratch = Path(os.environ.get('CAMEL_TEST_TMPDIR', root / 'tmp' / 'test'))
scratch.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(root / 'test' / 'tools'))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(root)
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler this case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])
env = os.environ.copy()
env['CAMEL_HOME'] = INSTALL
a = [0, 0x80000000, 0x7fc12345, 0xffc54321, 0x7f800001, 0x3f800000, 0xbf800000, 0xff800000]
b = [0x80000000, 0, 0xffc54321, 0x7fc12345, 0x3f800000, 0x7fa00001, 0xbf800000, 0x7f800000]
# A cell marked `nan` is a NaN, not that NaN's bits: `same` below judges a NaN as a NaN, so the
# canonical pattern the extrema answer with is written here only to say which cells are NaNs.
nan = 0x7fc00000
expected = {
    'hi': [0, 0, nan, nan, nan, nan, 0xbf800000, 0x7f800000],
    'lo': [0x80000000, 0x80000000, nan, nan, nan, nan, 0xbf800000, 0xff800000],
    'relu': [0, 0, nan, nan, nan, 0x3f800000, 0, 0],
    'fused': [0, 0, nan, nan, nan, nan, 0, 0x7f800000],
    'single': [0, 0x80000000, nan, nan, nan, 0x3f800000, 0xbf800000, 0xff800000],
}

def write(path, bits, shape):
    header = str(dict(descr='<f4', fortran_order=False, shape=shape))
    header += ' ' * ((-(10 + len(header) + 1)) % 64) + '\n'
    path.write_bytes(b'\x93NUMPY\x01\x00' + struct.pack('<H', len(header)) + header.encode() + struct.pack('<' + str(len(bits)) + 'I', *bits))

def read(path):
    raw = path.read_bytes()
    assert raw[:8] == b'\x93NUMPY\x01\x00'
    size = struct.unpack_from('<H', raw, 8)[0]
    header = ast.literal_eval(raw[10:10 + size].decode())
    assert header['descr'] == '<f4' and header['shape'] == (8,)
    return list(struct.unpack('<8I', raw[10 + size:]))

def is_nan(bits):
    return bits & 0x7f800000 == 0x7f800000 and bits & 0x007fffff != 0

def same(actual, expected):
    """The same values: a NaN for a NaN, every other cell bit for bit (the two zeros included).

    The expected table writes the canonical NaN the extrema answer with, but a NaN's payload and
    signalling bit are not part of the value (design principles, floating point; the author's
    rule), so a cell the table says is a NaN is satisfied by any NaN. Nothing else
    is loosened: a finite value, an infinity and a zero are still compared bit for bit.
    """
    return len(actual) == len(expected) and all(
        a == e or (is_nan(a) and is_nan(e)) for a, e in zip(actual, expected))

with tempfile.TemporaryDirectory(dir=scratch, prefix='camel-extrema-bits-') as folder:
    folder = Path(folder)
    env['TILES_TEST_OUT'] = str(folder)
    write(folder / 'a.npy', a, (8,))
    write(folder / 'b.npy', b, (8,))
    for vm in ['std::nvm', 'std::fvm', 'std::jit']:
        for width in [1, 127, 128, 257, 513]:
            # Put the second payload at opposite ends on adjacent rows.
            rows = []
            for row, (x, y) in enumerate(zip(a, b)):
                values = [x] * width
                if width > 1:
                    values[0 if row % 2 else -1] = y
                rows.extend(values)
            write(folder / 'rows.npy', rows, (8, width))
            result = subprocess.run([EXE, str(Path(__file__).with_suffix('.cml')), vm], cwd=root, env=env, capture_output=True, text=True, timeout=30)
            if result.returncode:
                raise RuntimeError(result.stdout + result.stderr)
            assert json.loads(result.stdout)['kernels'] == 1
            for name, bits in expected.items():
                for suffix in ['cpu', 'gpu'] + (['rev'] if name in ['hi', 'lo'] else []):
                    actual = read(folder / f'{name}_{suffix}.npy')
                    assert same(actual, bits), (vm, width, name, suffix, actual, bits)
            for suffix in ['cpu', 'gpu']:
                assert same(read(folder / f'rows_{suffix}.npy'), expected['single' if width == 1 else 'hi'])
        print(f'{vm}: canonical extrema payloads, zeros, singleton and parallel reductions passed')
