# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Measure incremental device traffic in the published C2 training loop."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from c2_cuda import SHOWCASE, installation

sys.path.insert(0, str(SHOWCASE))
from compare import parse_camel_output

COUNTERS = ('kernels', 'compiles', 'transfers', 'syncs', 'to_device_bytes', 'to_host_bytes')
INPUTS = ('train_images.npy', 'train_labels.npy', 'val_images.npy', 'val_labels.npy', 'train_order.npy')
WEIGHTS = ('w1', 'b1', 'w2', 'b2')


def stage_inputs(data, manifest, directory):
    (directory / 'init').mkdir(parents=True)
    digests = {name: manifest['files'][name]['sha256'] for name in INPUTS}
    digests.update({f'init/{k}.npy': manifest['init'][k]['sha256'] for k in WEIGHTS})
    for name, expected in digests.items():
        path = directory / name
        shutil.copyfile(data / name, path)
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError(f'input digest mismatch: {name}')
    dataset_id = (data / 'dataset.id').read_text(encoding='utf8')
    if dataset_id.strip() != manifest['dataset_id']:
        raise ValueError('dataset.id differs from manifest')
    (directory / 'dataset.id').write_text(dataset_id, encoding='utf8')


def observe(exe, data, steps, batch, device):
    profile = data / 'profile.json'
    options = ['--arg', f'data={data}', '--arg', f'steps={steps}', '--arg', f'batch={batch}',
               '--arg', 'lr=0.001', '--arg', 'log_every=1', '--arg', 'threads=1']
    cmd = [exe, '--devices', str(device), *options, SHOWCASE / 'train.cml',
           'std::macro', 'std::profile', f'json={profile}', 'tiles::compile', 'std::fvm']
    env = dict(os.environ, CAMEL_HOME=str(exe.parents[1]))
    env['PATH'] = str(exe.parent) + os.pathsep + env['PATH']
    child = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=120)
    if child.returncode or not profile.exists():
        raise RuntimeError('C2 requires a working profile build:\n' + child.stderr + child.stdout)
    metrics = parse_camel_output(child.stdout)
    if (metrics['trained'] is None or metrics['checkpoint'] is None or
            [i for i, _ in metrics['steps']] != list(range(steps)) or
            metrics['trained']['steps'] != steps or metrics['checkpoint']['l1_drift'] != 0):
        raise ValueError('the training or checkpoint reading is incomplete')
    report = json.loads(profile.read_text(encoding='utf-8-sig'))
    work = report['device_work']
    if report['device'] != f'cuda:{device}' or work['kernels'] < 1:
        raise ValueError(f'no kernels recorded on requested device: {report["device"]}')
    return {'steps': steps, 'losses': [loss for _, loss in metrics['steps']],
            'counters': {k: work[k] for k in COUNTERS}}


def reconcile_payload(batch, features, delta):
    images = batch * features * 4  # f32
    labels = batch * 8  # i64
    loss = 8  # f64
    expected = {'to_device_bytes': images + labels, 'to_host_bytes': loss}
    difference = {key: delta[key] - expected[key] for key in expected}
    negative = [key for key in COUNTERS if delta[key] < 0]
    if negative or delta['kernels'] == 0:
        status = 'inconclusive'
    elif any(difference.values()):
        status = 'differs_from_batch_and_loss'
    else:
        status = 'matches_batch_and_loss'
    return {
        'status': status,
        'logical_payload_bytes': {'batch_images': images, 'batch_labels': labels, 'loss': loss},
        'expected_delta': expected,
        'observed_minus_expected': difference,
        'negative_counter_deltas': negative,
        'extra_step_has_device_kernels': delta['kernels'] > 0,
        'measurement': 'Net difference of the two runs in std::profile device_work. '
                       'A surplus or shortfall does not identify an individual transfer.',
        'excluded_from_profile_transfer_counters': [
            'CUDA driver traffic, including kernel launch arguments',
            'Tiles kernel pointer table uploads',
            'Tiles device fault record initialization and readback',
        ],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--camel', type=Path, required=True, help='executable from npm run profile')
    parser.add_argument('--data', type=Path, required=True, help='C2 make_data.py output')
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--batch', type=int, default=4)
    parser.add_argument('--device', type=int, default=0)
    parser.add_argument('--before-steps', type=int, default=1)
    args = parser.parse_args()
    if args.out.exists():
        parser.error('--out must name a new report')
    exe = args.camel.resolve()
    info = installation(exe)
    manifest = json.loads((args.data / 'manifest.json').read_text(encoding='utf8'))
    if not 0 < args.batch <= manifest['train']:
        parser.error('batch must fit in the training set')
    batches = (manifest['train'] // args.batch) * manifest['epochs']
    if not 1 <= args.before_steps < batches:
        parser.error('saved epoch permutations must cover both runs')
    args.out.parent.mkdir(parents=True, exist_ok=True)
    observations = []
    with tempfile.TemporaryDirectory(dir=args.out.parent.resolve()) as tmp:
        for steps in (args.before_steps, args.before_steps + 1):
            data = Path(tmp) / f'steps-{steps}'
            stage_inputs(args.data, manifest, data)
            observations.append(observe(exe, data, steps, args.batch, args.device))
    before, after = observations
    if before['losses'] != after['losses'][:-1] or installation(exe) != info:
        raise ValueError('training prefix or installed executable changed between runs')
    delta = {k: after['counters'][k] - before['counters'][k] for k in COUNTERS}
    reconciliation = reconcile_payload(args.batch, manifest['features'], delta)
    report = {
        'installation': info, 'dataset_id': manifest['dataset_id'], 'device': args.device,
        'batch': args.batch, 'logical_batch_bytes': reconciliation['expected_delta']['to_device_bytes'],
        'runs': observations,
        'extra_step_delta': delta,
        'payload_reconciliation': reconciliation,
        'scope': 'Whole training process including evaluation and checkpoint reload. '
                 'The difference is for one extra update and does not label individual transfers.',
    }
    with args.out.open('x', encoding='utf8') as out:
        json.dump(report, out, indent=2, allow_nan=False)
        out.write('\n')


if __name__ == '__main__':
    main()
