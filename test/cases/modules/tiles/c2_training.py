# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Exercise the published C2 trainer on CPU and CUDA using shared synthetic data."""

import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

import numpy as np


ROOT = Path(__file__).resolve().parents[4]
SHOWCASE = ROOT / 'showcase' / 'c2-mlp-mnist'
sys.dont_write_bytecode = True
sys.path.insert(0, str(ROOT / 'test' / 'tools'))
sys.path.insert(0, str(SHOWCASE))
from camel_arg import camel_from_argv
from compare import compare_runs, parse_camel_output


STEPS = 4
SHAPES = {'w1': (784, 128), 'b1': (128,), 'w2': (128, 10), 'b2': (10,)}
SCOPES = ('logits', 'loss', 'initial_state', 'update_model', 'logits.pb')
# A loaded host can stretch one training child past the normal whole-case time.
SUBPROCESS_TIMEOUT = 180


def run(command, env, log, status=0):
    result = subprocess.run(command, cwd=ROOT, env=env, capture_output=True,
                            encoding='utf-8', errors='replace', timeout=SUBPROCESS_TIMEOUT)
    text = result.stdout + result.stderr
    log.write_text(text, encoding='utf-8')
    if result.returncode != status:
        message = f'{command} exited {result.returncode}, expected {status}'
        raise AssertionError(message + '\n' + '\n'.join(text.splitlines()[-30:]))
    return text


def prepare_data(folder, env):
    source = folder / 'source'
    run([sys.executable, SHOWCASE / 'make_data.py', '--out', source, '--source', 'synthetic',
         '--seed', '20261020', '--train', '16', '--val', '8', '--hidden', '128', '--epochs', '1'],
        env, folder / 'make_data.log')
    return source


def training_command(exe, device, destination, steps):
    return [
        exe, '--devices', device,
        '--arg', f'data={destination}', '--arg', f'steps={steps}', '--arg', 'batch=4',
        '--arg', 'lr=0.001', '--arg', 'log_every=1', '--arg', 'threads=1',
        SHOWCASE / 'train.cml', 'std::macro',
    ]


def train(exe, env, data, name, device, safe, folder):
    destination = folder / name
    shutil.copytree(data, destination)
    profile = folder / f'{name}.json'
    result = run(training_command(exe, device, destination, STEPS) + [
        'std::profile', f'json={profile}',
        'tiles::census', 'tiles::compile', f'safe_fp={str(safe).lower()}', 'std::gir', 'std::nvm',
    ], env, folder / f'{name}.log')
    metrics = parse_camel_output(result)
    leaves = read_checkpoint(destination)
    assert metrics['trained']['steps'] == STEPS, metrics
    assert [step for step, _ in metrics['steps']] == list(range(STEPS)), metrics
    assert metrics['checkpoint']['l1_drift'] == 0.0, metrics
    for key in ('val_loss', 'val_accuracy'):
        assert metrics['checkpoint'][key] == metrics['trained'][key], (name, metrics)
    assert 'TILES_CENSUS_GAP ' not in result, name
    assert 'TILES_CENSUS_DECOMPOSED nn:adam\n' in result, name
    assert 'TILES_CENSUS_DECOMPOSED nn:adam_state\n' in result, name
    for scope in SCOPES:
        assert f'Function(graph={scope}/tiles.region/' in result, (name, scope)
    assert 'tiles:exec_block' in result, name
    # What crosses to the host is the profile's own transfer count (`values.cn.md` 4: a value
    # the host reads is downloaded once, however many readers it has; a value the device keeps
    # across rounds is not downloaded at all).  The reading and this case are the same run:
    # STEPS steps of batch 4 over the synthetic data's eight validation rows (hidden 128,
    # ten classes).  Each item comes from its shape, as f32 unless named:
    #   leaves of the checkpointed model, each once from its own shape:
    #     w1 784 x 128 = 401,408, b1 128 = 512, w2 128 x 10 = 5,120, b2 10 = 40 -> 407,080 B;
    #   three validation passes, each the rows x classes logits: 8 x 10 x 4 = 320 -> 960 B;
    #   each step returns its loss scalar, f64: 8 B per step -> 8 * STEPS.
    # Nothing else crosses, so the total is 407,080 + 960 + 8 * STEPS; the per-step
    # difference is the residency entry's reading, not repeated here.
    assert 'no device for a #on(tiles::gpu(0)) scope' not in result, name
    if profile.exists():
        device_work = json.loads(profile.read_text(encoding='utf-8'))['device_work']
        rows = np.load(data / 'val_images.npy', allow_pickle=False).shape[0]
        classes = SHAPES['w2'][1]
        tree_bytes = sum(int(np.prod(shape)) * 4 for shape in SHAPES.values())
        evaluation_bytes = 3 * rows * classes * 4
        loss_bytes = STEPS * 8
        expected = tree_bytes + evaluation_bytes + loss_bytes if device != 'cpu' else 0
        assert device_work['to_host_bytes'] == expected, (name, device, device_work, expected)
        assert (device_work['kernels'] > 0) == (device != 'cpu'), (name, device_work)
    else:
        assert 'profile not recorded' in result, name
    return metrics, leaves, result


def read_checkpoint(data):
    directory = data / 'checkpoint'
    manifest = json.loads((directory / 'manifest.json').read_text(encoding='utf-8'))
    assert manifest['schema'] == 1, manifest
    assert manifest['dataset_manifest_sha256'] == (data / 'dataset.id').read_text().strip(), manifest
    assert manifest['tree']['kind'] == 'struct', manifest
    entries = manifest['tree']['members']
    assert [entry['name'] for entry in entries] == list(SHAPES), manifest
    assert {file.name for file in directory.iterdir()} == {'manifest.json', *(name + '.npy' for name in SHAPES)}
    result = {}
    for entry in entries:
        name, leaf = entry['name'], entry['type']
        assert leaf['file'] == name + '.npy' and leaf['path'] == name, leaf
        assert leaf['kind'] == 'tensor' and leaf['dtype'] == 'float32', leaf
        path = directory / leaf['file']
        raw = path.read_bytes()
        assert len(raw) == leaf['bytes'] and hashlib.sha256(raw).hexdigest() == leaf['sha256'], path
        array = np.load(path, allow_pickle=False)
        assert array.shape == tuple(leaf['shape']) == SHAPES[name] and array.dtype == np.float32, leaf
        assert np.isfinite(array).all(), path
        assert not np.array_equal(array, np.load(data / 'init' / path.name, allow_pickle=False)), name
        result[name] = array
    return result


def check_library_launches(exe, env, relaxed_output, folder):
    # Calibrate with the same executable, GPU and f32 GEMM runtime. The calibration reports
    # the backend that actually ran, so optional cuBLAS does not become a test dependency.
    probe = ROOT / 'test/cases/modules/tiles/dynamic_gpu_shapes.cml'
    output = run([exe, '--devices', '0', '--arg', 'mode=4', probe, 'std::nvm'], env,
                 folder / 'gemm-backend.log')
    report = next(json.loads(line) for line in output.splitlines() if line.startswith('{"'))
    implementation = report['optimized']['executed_implementations']
    assert implementation in (['cublas_f32'], ['standard']), implementation
    launches = len(re.findall(r'function[^\n]*\bcublasGemmEx\b[^\n]*called', relaxed_output, re.I))
    if implementation == ['cublas_f32']:
        assert launches > 0, 'C2 did not execute its available cuBLAS f32 GEMM path'
    return launches


def check_validation_classes(data, cases):
    images = np.load(data / 'val_images.npy', allow_pickle=False)
    labels = np.load(data / 'val_labels.npy', allow_pickle=False)
    expected = None
    for metrics, weights in cases:
        hidden = np.maximum(images @ weights['w1'] + weights['b1'], 0)
        classes = (hidden @ weights['w2'] + weights['b2']).argmax(axis=1)
        assert np.mean(classes == labels) == metrics['trained']['val_accuracy'], metrics
        if expected is None:
            expected = classes
        else:
            np.testing.assert_array_equal(classes, expected)


def check_checkpoint_failure(exe, env, data, folder):
    destination = folder / 'blocked'
    shutil.copytree(data, destination)
    target = folder / 'untouched'
    target.mkdir()
    sentinel = target / 'keep.txt'
    sentinel.write_text('keep', encoding='utf-8')
    # Node creates a directory junction on Windows without requiring symbolic-link privilege.
    run(['node', '-e', "require('fs').symlinkSync(process.argv[1], process.argv[2], "
         "process.platform === 'win32' ? 'junction' : 'dir')", target, destination / 'checkpoint'],
        env, folder / 'checkpoint-link.log')
    output = run(training_command(exe, 'cpu', destination, 1) + ['tiles::compile', 'std::nvm'],
                 env, folder / 'checkpoint-refusal.log', status=1)
    for detail in ('RuntimeDiag::IOError', '<ckpt::save_tree>', 'symbolic link or a reparse point'):
        assert detail in output, output
    assert '\nc2 checkpoint ' not in output, output
    assert list(target.iterdir()) == [sentinel] and sentinel.read_text(encoding='utf-8') == 'keep'


def main():
    exe, args = camel_from_argv(ROOT)
    if args == ['--residency']:
        with tempfile.TemporaryDirectory(prefix='c2-residency-', dir=os.environ.get('CAMEL_TEST_TMPDIR')) as tmp:
            folder = Path(tmp)
            env = os.environ.copy()
            data = prepare_data(folder, env)
            report = folder / 'residency.json'
            run([sys.executable, ROOT / 'benchmarks/e16gpu/c2_residency.py', '--camel', exe,
                 '--data', data, '--batch', '4', '--out', report], env, folder / 'probe.log')
            reading = json.loads(report.read_text(encoding='utf8'))
            assert reading['payload_reconciliation']['status'] == 'matches_batch_and_loss', reading['extra_step_delta']
            assert reading['extra_step_delta']['kernels'] > 0, reading['extra_step_delta']
            assert reading['extra_step_delta']['compiles'] == 0, reading['extra_step_delta']
            print('C2 incremental CUDA payload matches batch and loss')
        return
    if args:
        raise SystemExit('usage: c2_training.py [--camel PATH] [--residency]')
    env = dict(os.environ, CAMEL_HOME=str(Path(exe).resolve().parents[1]),
               CUBLAS_LOGINFO_DBG='1', CUBLAS_LOGDEST_DBG='stderr')
    folder = Path(tempfile.mkdtemp(prefix='c2-training-', dir=os.environ.get('CAMEL_TEST_TMPDIR')))
    data = prepare_data(folder, env)
    cpu, cpu_leaves, _ = train(exe, env, data, 'cpu', 'cpu', True, folder)
    strict, strict_leaves, _ = train(exe, env, data, 'strict', '0', True, folder)
    relaxed, relaxed_leaves, gpu_output = train(exe, env, data, 'relaxed', '0', False, folder)
    for output in (strict, relaxed):
        rows, equivalent = compare_runs(cpu, output)
        assert equivalent, [row for row in rows if not row['passed']]
        assert output['init'][1] == cpu['init'][1], output
        assert output['trained']['val_accuracy'] == cpu['trained']['val_accuracy'], output
    assert strict['steps'] == cpu['steps'] and strict['init'] == cpu['init'], (cpu, strict)
    assert strict['checkpoint'] == cpu['checkpoint'], (cpu, strict)
    for name, expected in cpu_leaves.items():
        assert strict_leaves[name].tobytes() == expected.tobytes(), name
        np.testing.assert_allclose(relaxed_leaves[name], expected, rtol=1e-4, atol=1e-5, err_msg=name)
    check_validation_classes(data, ((cpu, cpu_leaves), (strict, strict_leaves), (relaxed, relaxed_leaves)))
    launches = check_library_launches(exe, env, gpu_output, folder)
    check_checkpoint_failure(exe, env, data, folder)
    print(f'C2 CPU/CUDA agreement: {STEPS} steps, {len(cpu_leaves)} checkpoint leaves, cuBLAS launches={launches}')


if __name__ == '__main__':
    main()
