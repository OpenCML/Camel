"""Check the explicit CUDA context fence from ordinary Camel code."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test/tools'))
from camel_arg import camel_from_argv

exe, args = camel_from_argv(ROOT)
if args not in (['cpu'], ['gpu']):
    raise SystemExit('expected cpu or gpu')
device = 'cpu' if args == ['cpu'] else '0'
with tempfile.TemporaryDirectory(dir=os.environ.get('CAMEL_TEST_TMPDIR')) as tmp:
    case = Path(tmp, 'synchronize.cml')
    profile = Path(tmp, 'profile.json')
    case.write_text("""import { synchronize } from tiles
func main() sync {
    synchronize()
    synchronize()
    println('fences complete')
}
""", encoding='utf8')
    cmd = [exe, '--devices', device, case, 'std::profile', f'json={profile}', 'std::fvm']
    run = subprocess.run(cmd, env=dict(os.environ, CAMEL_HOME=str(Path(exe).resolve().parents[1])),
                         capture_output=True, encoding='utf8', timeout=30)
    text = run.stdout + run.stderr
    if device == 'cpu':
        assert run.returncode == 1 and 'fences complete' not in text, text
        assert 'RuntimeDiag::DeviceNotSelected' in text and 'tiles:synchronize' in text, text
        assert 'the run selected the host only (--devices cpu)' in text, text
    else:
        assert run.returncode == 0 and 'fences complete' in text, text
        if profile.exists():
            counts = json.loads(profile.read_text())['device_work']
            assert counts['syncs'] == 2, counts
            assert counts['to_device_bytes'] == counts['to_host_bytes'] == counts['kernels'] == 0, counts
        else:
            assert 'profile not recorded' in text, text
print('Tiles synchronize passed on ' + args[0])
