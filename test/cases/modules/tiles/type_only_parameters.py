# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Check actual CUDA transfers for header-only, mixed-use and static shape arguments."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test/tools'))
from camel_arg import camel_from_argv

exe, _ = camel_from_argv(ROOT)
env = dict(os.environ, CAMEL_HOME=str(Path(exe).resolve().parents[1]))
source = """import { ones_like } from tensor
import tiles

func header(x: f32[...]) => f32[...] { return ones_like(x) }

func mixed(x: f32[...]) => f32[...] { return x + ones_like(x) }

func fixed(x: f32[3]) => f32[3] { return ones_like(x) }

func main(mode: int) sync {
    let a = [-9.0, 3.0, 10.0] as f32[3]
    let b = [[2.0, 0.0], [-7.0, 5.0]] as f32[2,2]
    if mode == 0 then println(tiles::download(tiles::run_preferred_resident<header>(a)))
    if mode == 1 then println(tiles::download(tiles::run_preferred_resident<header>(b)))
    if mode == 2 then println(tiles::download(tiles::run_preferred_resident<mixed>(a)))
    if mode == 3 then println(tiles::download(tiles::run_preferred_resident<mixed>(b)))
    if mode == 4 then println(tiles::download(tiles::run_preferred_resident<fixed>(a)))
}
"""
with tempfile.TemporaryDirectory(dir=os.environ.get('CAMEL_TEST_TMPDIR')) as tmp:
    case = Path(tmp, 'type_only.cml')
    case.write_text(source, encoding='utf8')
    # Four upload bytes are the fill scalar. Only a real data edge transfers x.
    for mode, (answer, upload, download) in enumerate((
        ([1, 1, 1], 4, 12),
        ([[1, 1], [1, 1]], 4, 16),
        ([-8, 4, 11], 16, 12),
        ([[3, 1], [-6, 6]], 20, 16),
        ([1, 1, 1], 4, 12),
    )):
        profile = Path(tmp, f'{mode}.json')
        run = subprocess.run([exe, '--devices', '0', '--arg', f'mode={mode}', case,
                              'std::profile', f'json={profile}', 'std::fvm'],
                             env=env, capture_output=True, encoding='utf8', timeout=30)
        assert run.returncode == 0, run.stdout + run.stderr
        rows = [json.loads(line) for line in run.stdout.splitlines() if line.startswith('[')]
        assert rows == [answer], (mode, rows)
        work = json.loads(profile.read_text())['device_work']
        got = (work['to_device_bytes'], work['to_host_bytes'], work['kernels'])
        assert got == (upload, download, 1), (mode, got)
print('CUDA type-only and mixed-use parameter checks passed')
