"""Check CPU loop boundaries, fault propagation and local benchmark grants."""
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test' / 'tools'))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is
# this tree's `out/latest/bin/camel`. One rule, in one place:
# test/tools/camel_arg.py. `ARGV` is this process's arguments without the `--camel` pair.
EXE, ARGV = camel_from_argv(ROOT)
GCC_CHECK = ['--gc-check', 'verify=both', '--gc-stress', 'safepoint=1']
# The install that binary lives in: the child is given it as CAMEL_HOME, so the compiler the case
# runs and the standard library it reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])
ENV = dict(os.environ, CAMEL_HOME=INSTALL)

def run(case, passes, env=ENV, options=()):
    return subprocess.run([EXE, *GCC_CHECK, *options, str(Path(__file__).with_name(case + '.cml')), *passes],
                          cwd=ROOT, env=env, capture_output=True, text=True, timeout=90)

# The boundaries case is written in the placement vocabulary: its three functions are `#on(tiles::gpu(0))` units
# (`public_pass.cml` states the same rule), so the `#on(tiles::gpu(0))` scopes are checked against a device's
# operator set and a run that names no device refuses every operator as having no implementation.
# The CPU device is the one these checks use on purpose -- the four back ends below are the CPU
# path, and `--devices cpu` is how the design says to run that path (`docs/design/targets/gpu/compile.cn.md`
# 8) -- so the case is compiled for it and the rounds still print from the host.
CPU_DEVICE = ['--devices', 'cpu']

def program_output(result):
    """The program's own output, without the report `tiles::compile` writes beside it.

    With device units in the program the pass reports what it outlined (`TILES_PLACEMENT`,
    `TILES_RESIDENCY`) on the same stream; which statements ran where is what this check is about,
    and the report itself is read by the region case beside this one (`regions.cml`).
    """
    return ''.join(line for line in result.stdout.splitlines(True) if not line.startswith('TILES_'))

for vm in ['std::nvm', 'std::fvm', 'std::jit', 'std::prl']:
    for hidden in [False, True]:
        env = dict(ENV)
        if hidden:
            env['CUDA_VISIBLE_DEVICES'] = '-1'
        for case, passes in [('loop_boundaries', ['tiles::compile', vm])]:
            result = run(case, passes, env, options=CPU_DEVICE)
            assert result.returncode == 0, (vm, hidden, case, result.stdout, result.stderr)
            assert program_output(result) == 'cpu round 1\ncpu round 2\n504.0\n12296.0\n36.0\n', result.stdout
    for case, marker, diagnostic in [
        ('loop_fault', 'before fault once', 'division by zero at Tiles node'),
        ('loop_benchmark_fault', 'benchmark before fault once', 'division by zero at Tiles node')]:
        result = run(case, [vm])
        text = result.stdout + result.stderr
        assert result.returncode == 1 and diagnostic in text, (vm, case, text)
        assert text.count(marker) == 1 and '\nafter fault\n' not in text, text
    result = run('loop_benchmark', [vm])
    assert result.returncode == 0, result.stdout + result.stderr
    report = json.loads(result.stdout)
    for phase in ['correctness_before', 'correctness_after']:
        assert report[phase]['bitwise_elements'] == 2, report[phase]
        assert report[phase]['relaxed_elements'] == 1, report[phase]
        assert report[phase]['mismatches'] == 0, report[phase]
    print(f'{vm}: LOOP CPU boundaries, faults and benchmark permissions PASS')

result = run('loop_boundaries', ['tiles::compile', 'std::jgir', 'std::nop'], options=CPU_DEVICE)
assert result.returncode == 0, result.stdout + result.stderr
graphs = {g['name']: g for g in json.loads(program_output(result))['graphs']}
for name in ['effect', 'crosslane']:
    nodes = graphs[name]['nodes']
    assert any(n['kind'] == 'LOOP' for n in nodes), (name, nodes)
    assert sum(n.get('label') == 'tiles:exec_block' for n in nodes) >= 2, (name, nodes)
# `conditional` stays the host's: its `while` compares f32 values and the device operator set has no
# floating-point comparison, so the function is not a `#on(tiles::gpu(0))` unit and the pass writes no block into
# its graph -- its LOOP is the host's loop, next to the two units above. That is a reading of this
# build, not a wish: `loop_boundaries.cml` names the refusal the compiler gives when it is marked.
nodes = graphs['conditional']['nodes']
assert any(n['kind'] == 'LOOP' for n in nodes), ('conditional', nodes)
assert sum(n.get('label') == 'tiles:exec_block' for n in nodes) == 0, ('conditional', nodes)
print('LOOP CPU boundaries: neighboring GPU regions preserved PASS')
