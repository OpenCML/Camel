"""Lexical numeric grants control only the authorized CUDA contraction."""
import json
import os
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[4]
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
for passes in [['std::nvm'], ['std::fvm'], ['std::jit'], ['std::cxx::inline', 'std::fvm'], ['std::opt', 'std::nvm']]:
    result = subprocess.run([EXE, str(Path(__file__).with_suffix('.cml')), *passes], cwd=root, env=env, capture_output=True, text=True, timeout=60)
    if result.returncode:
        raise RuntimeError(result.stdout + result.stderr)
    lines = result.stdout.splitlines()
    expected = [0.0, -6 * 2.0**-46, -6 * 2.0**-46, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]
    assert [float(x) for x in lines[:9]] == expected, (passes, lines[:9])
    plans = [json.loads(x) for x in lines[9:13]]
    assert plans[0]['numeric_permissions'] == [0, 0, 0, 2, 2], plans
    assert plans[1]['numeric_permissions'] == [0, 0, 0, 0, 0], plans
    assert plans[2]['numeric_permissions'] == [0, 0, 0, 0, 2], plans
    assert plans[3]['numeric_permissions'] == [0, 0, 0, 2, 0], plans
    assert all(p['kernels'] == 1 for p in plans), plans
    for plan in plans:
        assert plan["indexed_nodes"] == [3, 4], plan
        assert {c['identity'] for c in plan['operator_contracts']} == {'tensor:multiply@1.1', 'tensor:add@1.1'}, plan
        assert all(c['declared'] and c['numeric'] == 'correctly_rounded' for c in plan['operator_contracts']), plan
    assert '\n'.join(lines[13:]).count('=fmaf(') == 1
    print(' '.join(passes) + ': numeric permission boundaries, broadcast FMA and strict reuse passed')
