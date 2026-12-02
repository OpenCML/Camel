"""Check which projected closure bodies inherit a required GPU call site."""
import json
from pathlib import Path
from dynamic_gpu_shapes import ARGS, cublas_calls, library_matmul_available, run

CASE = Path(__file__).with_suffix('.cml')
EXPECTED = [
    ['(11.0, [[3.0, 4.0]])'],
    ['[[11.0]]', '[11.0]'],
    ['[[11.0]]', '[11.0]'],
    ['[[11.0]]', '[[22.0]]', '[11.0]'],
]


def check_graph():
    result = run('cpu', 0, 'tiles::compile', 'std::jgir', 'std::nop', case=CASE)
    graph_text = result[result.index('{\n'):]
    graphs = json.JSONDecoder().raw_decode(graph_text)[0]['graphs']
    by_name = {g['name']: g for g in graphs}
    by_id = {g['id']: g for g in graphs}

    def ops(graph):
        return {n['label'] for n in graph['nodes'] if n['kind'] == 'OPER'}

    def captured_functions(factory):
        return [by_id[n['function']['graph']] for n in factory['nodes']
                if n.get('function', {}).get('tupleSlots', 0) > 0]

    pullback, = captured_functions(by_name['product.fwd'])
    assert 'tiles:run_preferred_resident' in ops(pullback), pullback['name']
    programs = [by_id[n['function']['graph']] for n in pullback['nodes'] if 'function' in n]
    outlined_ops = set().union(*(ops(program) for program in programs))
    assert {'tensor:matmul_grad_lhs', 'tensor:matmul_grad_rhs'} <= outlined_ops, outlined_ops

    for factory, count in [('shared', 1), ('pinned', 1), ('choose', 2)]:
        closures = captured_functions(by_name[factory])
        assert len(closures) == count, (factory, closures)
        for worker in closures:
            labels = ops(worker)
            assert 'tensor:matmul' in labels and 'tiles:run_preferred_resident' not in labels, labels


if ARGS == ['gpu']:
    device = '0'
    library = library_matmul_available()
elif ARGS == ['cpu']:
    device = 'cpu'
    library = False
    check_graph()
else:
    raise SystemExit('usage: projected_closures.py [--camel PATH] cpu|gpu')
for mode, expected in enumerate(EXPECTED):
    output = run(device, mode, 'tiles::compile', 'std::nvm', case=CASE)
    values = [line for line in output.splitlines() if line.startswith(('[', '('))]
    assert values == expected, (mode, values, expected)
    calls = cublas_calls(output)
    assert calls == (3 if mode == 0 and library else 0), (mode, calls)
    print(f'mode={mode} cuBLAS calls={calls}')
print('projected closure scopes passed on ' + ARGS[0])
