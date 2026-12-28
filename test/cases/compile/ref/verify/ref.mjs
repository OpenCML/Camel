// Shared readings for the compile ref cases. A case keeps only the assertions
// about its own numbers; the reading and the shape of what it reads live here
// once instead of in every script.
export function foreignCounts(input, assert) {
  const line = input.normalized.stdout.split('\n').find((l) => l.startsWith('FOREIGN_RESOURCES '))
  assert(line !== undefined, 'the counted blocks are read at exit: ' + input.normalized.output.replace(/\n/g, ' | '))
  const counts = Object.fromEntries(
    line.trim().split(' ').slice(1).map((w) => w.split('=')).map(([k, v]) => [k, Number(v)]))
  return { line, counts }
}

export function girBlocks(input) {
  const blocks = []
  const stack = []
  for (const line of input.normalized.stdout.split('\n')) {
    const t = line.trim()
    if (t.startsWith('subgraph cluster_')) {
      stack.push({ name: null, nodes: [], edges: [] })
      continue
    }
    if (t === '}') {
      if (stack.length) blocks.push(stack.pop())
      continue
    }
    if (t.startsWith('label="')) {
      const m = t.match(/^label="(.*)";$/)
      if (m && stack.length && stack[stack.length - 1].name === null) stack[stack.length - 1].name = m[1]
      continue
    }
    if (!stack.length) continue
    const top = stack[stack.length - 1]
    const node = t.match(/^(N[0-9A-F]+) \[label="([^"]+)"(.*)$/)
    if (node) {
      const span = node[3].match(/span="(\d+):/)
      top.nodes.push({ id: node[1], label: node[2], line: span ? Number(span[1]) : null })
      continue
    }
    const edge = t.match(/^(N[0-9A-F]+) -> (N[0-9A-F]+) \[label="(ORDER|SYNC)"/)
    if (edge) top.edges.push({ from: edge[1], to: edge[2], kind: edge[3] })
  }
  return blocks
}
