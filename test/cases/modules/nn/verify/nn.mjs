// Shared readings for the nn cases: the training reports and the operator
// inventory of a printed graph. A case keeps only the assertions about its own
// numbers or graph.

const shapes = {
  step10: {
    word: 'metrics',
    fields: ['before', 'step', 'after', 'train10'],
    check(v, assert, approx) {
      assert(v.before > 0, `expected positive initial loss, got ${v.before}`)
      assert(approx(v.step, v.before, 1e-9), `with_grad loss ${v.step} should equal pre-update loss ${v.before}`)
      assert(v.after < v.before, `expected one sgd step to lower the loss: before=${v.before}, after=${v.after}`)
      assert(v.train10 < v.after, `expected ten sgd steps to beat one: after=${v.after}, train10=${v.train10}`)
    },
  },
  step: {
    word: 'metrics',
    fields: ['before', 'step', 'after'],
    check(v, assert, approx) {
      assert(v.before > 0, `expected positive initial loss, got ${v.before}`)
      assert(approx(v.step, v.before, 1e-9), `with_grad loss ${v.step} should equal pre-update loss ${v.before}`)
      assert(v.after < v.before, `expected one sgd step to lower the loss: before=${v.before}, after=${v.after}`)
    },
  },
  train10: {
    word: 'metrics',
    fields: ['before', 'after', 'train10'],
    check(v, assert, approx) {
      assert(approx(v.before, 1, 1e-9), `expected initial loss 1, got ${v.before}`)
      assert(v.after < v.before, `expected one sgd step to lower the loss: before=${v.before}, after=${v.after}`)
      assert(v.train10 < v.after, `expected ten sgd steps to beat one: after=${v.after}, train10=${v.train10}`)
    },
  },
  adam: {
    word: '',
    fields: ['start', 'value', 'sgd', 'adam', 'depth'],
    check(v, assert, approx) {
      assert(v.start > 0, `expected positive initial loss, got ${v.start}`)
      assert(approx(v.value, v.start, 1e-9), `with_grad loss ${v.value} should equal the direct loss ${v.start}`)
      assert(v.sgd < v.start, `expected sgd training to lower the loss: start=${v.start}, sgd=${v.sgd}`)
      assert(v.adam < v.start, `expected adam training to lower the loss: start=${v.start}, adam=${v.adam}`)
      assert(v.depth === 2, `expected the int field to survive sgd updates unchanged, got depth=${v.depth}`)
    },
  },
}

export function training(input, helpers, name, shape = 'step10') {
  const { assert, approx, match } = helpers
  const spec = shapes[shape]
  const pattern = spec.fields.map((f) => f + '=([0-9.eE+-]+)').join(' ')
  const found = match(new RegExp([name, spec.word].filter(Boolean).join(' ') + ' ' + pattern), input.normalized.stdout)
  const values = {}
  spec.fields.forEach((f, i) => {
    values[f] = Number(found[i + 1])
  })
  assert(spec.fields.every((f) => f === 'depth' || Number.isFinite(values[f])), 'metrics are not finite')
  spec.check(values, assert, approx)
  return { ...values, out: input.normalized.stdout }
}

export function fieldLine(input, match, name, field) {
  return match(new RegExp(name + ' ' + field + '=(.*)'), input.normalized.stdout)[1]
}

export function fieldNumbers(input, match, name, field) {
  return (fieldLine(input, match, name, field).match(/-?[0-9]+[.]?[0-9]*(e[-+]?[0-9]+)?/g) || []).map(Number)
}

export function rankOne(assert, line, field) {
  assert(line.startsWith('[') && !line.startsWith('[['), `expected rank-1 ${field}, got ${line}`)
}

export function matchedNumbers(input, match, re) {
  return match(re, input.normalized.stdout).slice(1).map(Number)
}

export function allFinite(assert, values, what = 'metrics') {
  assert(values.every(Number.isFinite), what + ' are not finite')
  return values
}

export function graphOps(input) {
  const text = input.normalized.output
  const bs = String.fromCharCode(92)
  const ops = new Map()
  for (const chunk of text.split('tooltip="').slice(1)) {
    const end = chunk.indexOf('::node#')
    if (end < 0) continue
    const parts = chunk.slice(0, end).split(bs + 'n')
    if (parts.length !== 2) continue
    const [op, graph] = parts
    if (!ops.has(graph)) ops.set(graph, new Map())
    ops.get(graph).set(op, (ops.get(graph).get(op) || 0) + 1)
  }
  return ops
}

export function graphCount(ops, graph, op) {
  return (ops.get(graph) && ops.get(graph).get(op)) || 0
}

export function graphHas(assert, ops, graph, op) {
  assert(graphCount(ops, graph, op) > 0, `expected ${op} in graph ${graph}`)
}
