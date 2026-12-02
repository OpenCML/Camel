"""Verify the public Adam operators before and after device-scoped decomposition."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[4]
scratch = Path(os.environ.get('CAMEL_TEST_TMPDIR', ROOT / 'tmp' / 'test'))
scratch.mkdir(parents=True, exist_ok=True)
sys.path.insert(0, str(ROOT / 'test' / 'tools'))
from camel_arg import camel_from_argv

EXE, ARGS = camel_from_argv(ROOT)
CASE = Path(__file__).with_suffix('.cml')
ENV = dict(os.environ, CAMEL_HOME=str(Path(EXE).resolve().parents[1]))


def run(device, *passes, bad=False):
    cmd = [EXE, '--devices', device, '--arg', 'bad=' + str(bad).lower(), CASE, *passes]
    proc = subprocess.run(cmd, cwd=ROOT, env=ENV, encoding='utf8', capture_output=True, timeout=60)
    assert proc.returncode == int(bad), (cmd, proc.stdout, proc.stderr)
    return proc.stdout + proc.stderr


def values(output):
    return [line for line in output.splitlines() if line.startswith('{ weights:')]


def graph():
    text = run('cpu', 'tiles::compile', 'std::jgir', 'std::nop')
    data = json.JSONDecoder().raw_decode(text[text.index('{\n'):])[0]
    graphs = {g['name']: g for g in data['graphs']}
    by_id = {g['id']: g for g in data['graphs']}

    def ops(g):
        return {n['label'] for n in g['nodes'] if n['kind'] == 'OPER'}

    assert {'nn:adam', 'nn:adam_state'} <= ops(graphs['host_step'])
    for name, stage in [('initial', 'nn:adam_zero_trees'), ('step', 'nn:adam_update_trees'),
                        ('tuned', 'nn:adam_update_trees')]:
        body = graphs[name]
        assert 'tiles:run_preferred_resident' in ops(body)
        assert 'nn:adam_pack' in ops(body)
        assert ('nn:adam_unpack' in ops(body)) == (name != 'initial')
        assert any(stage in ops(by_id[ref]) for ref in body['dependencies']), (name, stage)
    census = run('cpu', 'tiles::census', 'std::nop').splitlines()
    for uri in ('nn:adam', 'nn:adam_state'):
        assert f'TILES_CENSUS_DECOMPOSED {uri}' in census, census


if ARGS not in (['cpu'], ['gpu']):
    raise SystemExit('usage: adam_tree.py [--camel PATH] cpu|gpu')
device = 'cpu' if ARGS == ['cpu'] else '0'
if device == 'cpu':
    graph()
expected = values(run('cpu', 'std::nvm'))
weights = ['1.0, 0.125', '0.985, 0.14', '1.11, 0.09', '1.125, 0.075', '0.985, 0.14']
assert expected == ['{ weights: [' + w + '], version: 7, stamps: [17, -9007199254740993] }'
                    for w in weights], expected
with tempfile.TemporaryDirectory(dir=scratch) as tmp:
    profile = Path(tmp, 'adam.json')
    result = run(device, 'std::profile', f'json={profile}', 'tiles::compile', 'std::nvm')
    assert values(result) == expected, result
    if profile.exists():
        report = json.loads(profile.read_text())
        kernels = report['device_work']['kernels']
        assert (kernels > 0) == (device == '0'), report['device_work']
    else:
        assert 'profile not recorded' in result, result
fault = run(device, 'tiles::compile', 'std::nvm', bad=True)
for fragment in ['before invalid state', 'nn.adam: the state was created for a model of another shape',
                 'RuntimeDiag::RuntimeError', CASE.name + ':12:12']:
    assert fragment in fault, fault
assert 'after invalid state' not in fault and not values(fault), fault
print('Adam tree decomposition passed on ' + ARGS[0])
