// The graph `opt::cse` leaves for the function value `main` hands to `apply`, read from the JSON
// `std::jgir` prints. The two `x + 1` computations written inside `repeated` are one value after
// the sweep, and the one product reads that value twice. A pass that left the two writings, or
// merged the product into a constant, fails here.

import fs from 'node:fs'

const assert = (condition, message) => {
    if (!condition) throw new Error(message)
}

const input = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
const doc = JSON.parse(input.normalized.stdout)

const graph = doc.graphs.find((g) => g.name === 'repeated')
assert(graph, 'the graph `repeated` is not in the dump')

const normal = (g, id) =>
    g.edges
        .filter((e) => e.target === id && e.kind === 'normal')
        .sort((a, b) => a.targetIndex - b.targetIndex)
        .map((e) => g.nodes.find((n) => n.id === e.source))

const adds = graph.nodes.filter((n) => n.label === 'std:op/add_l')
assert(adds.length === 1, `the graph \`repeated\` has ${adds.length} sums, not the one value the sweep leaves`)

const products = graph.nodes.filter((n) => n.label === 'std:op/mul_l')
assert(products.length === 1, `the graph \`repeated\` has ${products.length} products, not the one the source wrote`)

const operands = normal(graph, products[0].id)
assert(
    operands.length === 2 && operands[0].id === operands[1].id,
    `the product of \`repeated\` does not read one value twice: ${operands.map((n) => n.id).join(', ')}`,
)
assert(
    operands[0].id === adds[0].id,
    `the product of \`repeated\` reads ${operands[0].label} (${operands[0].id}), not the one sum (${adds[0].id})`,
)
