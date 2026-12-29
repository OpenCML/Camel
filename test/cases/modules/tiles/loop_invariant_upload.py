# Copyright (c) the OpenCML Environment
# SPDX-License-Identifier: MIT

"""Check the transfers of a loop-invariant upload and of an upload in an if arm.

The case is `loop_invariant_upload.cml` (docs/design/targets/gpu/values.cn.md 4: a host value read
by a segment is uploaded once):

  * `repeated` reads the invariant `bias`, defined outside the loop, in a segment in the loop
    body. The upload is written where the loop runs, once, before the first round. The loop's
    state is produced by a round and carried on the device, and the loop's value is read once
    after the loop: one round and three rounds move the same bytes each way, while the rounds
    run one more kernel each.
  * `arm` reads `bias` only in the arm `flag` selects. The upload stops in that arm: with
    `flag=false` no kernel runs and nothing is transferred at all, not even the invariant; with
    `flag=true` the taken arm reads the invariant every round, so the upload grows with the
    rounds, while the download stays once, after the call.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test/tools'))
from camel_arg import camel_from_argv

CASE = Path(__file__).resolve().parent / 'loop_invariant_upload.cml'
F32 = 4
XS = [1.0, 2.0, 3.0]
BIAS = [10.0, 20.0, 30.0]
STATE_BYTES = F32 * len(XS)


def run(exe, env, folder, name, steps, mode, flag, expected):
    profile = folder / f'{name}.json'
    command = [
        exe, '--devices', '0', '--arg', f'steps={steps}', '--arg', f'mode={mode}',
        '--arg', f'flag={flag}', str(CASE), 'tiles::compile',
        'std::profile', f'json={profile}', 'std::fvm',
    ]
    child = subprocess.run(command, env=env, capture_output=True, encoding='utf8', timeout=60)
    assert child.returncode == 0, f'{name}:\n{child.stdout}{child.stderr}'
    printed = []
    for line in child.stdout.splitlines():
        text = line.strip()
        if text.startswith('PROFILE'):
            break
        if text and not text.startswith('TILES_'):
            printed.append(text)
    assert len(printed) == 1, f'{name}: expected one printed sum, got {printed}'
    assert abs(float(printed[0]) - expected) < 1e-5, f'{name}: wrong result {printed[0]}'
    work = json.loads(profile.read_text(encoding='utf-8-sig'))['device_work']
    return {key: work[key] for key in ('kernels', 'transfers', 'to_device_bytes', 'to_host_bytes')}


def main():
    exe, args = camel_from_argv(ROOT)
    if args:
        raise SystemExit('usage: loop_invariant_upload.py [--camel PATH]')
    env = dict(os.environ, CAMEL_HOME=str(Path(exe).resolve().parents[1]))
    with tempfile.TemporaryDirectory(dir=os.environ.get('CAMEL_TEST_TMPDIR')) as tmp:
        folder = Path(tmp)
        repeated = [
            run(exe, env, folder, f'repeated{steps}', steps, 0, 'false', sum(XS) + steps * sum(BIAS))
            for steps in (1, 2, 3)
        ]
        one, two, three = repeated
        assert one['kernels'] >= 1 and two['kernels'] > one['kernels'] and three['kernels'] > two['kernels'], \
            f'the rounds did not run one more kernel each: {repeated}'
        # A loop-invariant value read in the loop body would add an upload per round: the upload
        # must not grow with the rounds, and neither must the one download at the call.
        assert one['to_device_bytes'] == two['to_device_bytes'] == three['to_device_bytes'] > 0, \
            f'the invariant is uploaded again in a round: {repeated}'
        assert one['to_host_bytes'] == two['to_host_bytes'] == three['to_host_bytes'] > 0, \
            f'the download grew with the rounds: {repeated}'
        assert one['transfers'] == two['transfers'] == three['transfers'], \
            f'a later round moved device data: {repeated}'
        assert two['to_device_bytes'] <= 2 * STATE_BYTES and two['to_host_bytes'] >= STATE_BYTES, \
            f'the steady reading is not the state and the invariant, once: {repeated}'
        off = run(exe, env, folder, 'off', 2, 1, 'false', sum(XS))
        assert off['kernels'] == 0, f'the untaken arm ran a kernel: {off}'
        assert off['transfers'] == off['to_device_bytes'] == off['to_host_bytes'] == 0, \
            f'the untaken arm moved data, or its invariant was raised out of the arm: {off}'
        on = [
            run(exe, env, folder, f'on{steps}', steps, 1, 'true', sum(XS) + steps * sum(BIAS))
            for steps in (1, 2)
        ]
        assert on[1]['kernels'] > on[0]['kernels'] >= 1, on
        # The taken arm reads the invariant every round: its upload grows with the rounds, while
        # the download stays the one at the call, after the loop.
        assert on[1]['to_device_bytes'] > on[0]['to_device_bytes'], \
            f'the arm did not upload the invariant again in a second round: {on}'
        assert on[1]['to_host_bytes'] == on[0]['to_host_bytes'] > 0, \
            f'the arm downloaded once per round: {on}'
    print(f'repeated={repeated} arm_off={off} arm_on={on}')
    print('loop invariant upload, untaken arm and steady download passed')


if __name__ == '__main__':
    main()
