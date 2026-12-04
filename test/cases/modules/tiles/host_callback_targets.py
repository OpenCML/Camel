"""Check singleton and multi-target closure captures passed through a host callback."""
from pathlib import Path
from tempfile import TemporaryDirectory

from dynamic_gpu_shapes import ARGS, run


def check_host_callback(device):
    # Compile each program separately. Keeping the varying target in the
    # known program would turn the positive case into another multi-target call.
    body = """import tensor
import { timed } from time
type Worker = (x: f32[2]) => f32[2]
#gpu
func twice(x: f32[2]) => f32[2] { return x + x }
#cpu
func square(x: f32[2]) => f32[2] { return x * x }
#gpu
func card(f: Worker, x: f32[2]) => f32[2] { return f(x) }
func apply(f: Worker, x: f32[2]) => f32[2] sync {
    let callback = func (u: int) { return card(f, x) }
    return timed(callback, 0).0
}
"""
    with TemporaryDirectory() as temp:
        case = Path(temp) / 'captured_target.cml'
        for target, status in [('twice', 0), ('if mode == 0 then twice else square', 1)]:
            case.write_text(body + f"""func main(mode: int) sync {{
    let chosen = {target}
    println(apply(chosen, [2.0, 3.0] as f32[2]))
}}
""", encoding='utf8')
            output = run(device, 0, 'tiles::compile', 'std::fvm', status=status, case=case)
            if status == 0:
                assert '[4.0, 6.0]' in output.splitlines(), output
            else:
                assert 'GpuScopeUnsupported' in output and "scope 'card'" in output, output
                assert 'the callee has no proven device placement' in output, output


if ARGS not in (['cpu'], ['gpu']):
    raise SystemExit('usage: host_callback_targets.py [--camel PATH] cpu|gpu')
check_host_callback('0' if ARGS == ['gpu'] else 'cpu')
print('host callback targets passed on ' + ARGS[0])
