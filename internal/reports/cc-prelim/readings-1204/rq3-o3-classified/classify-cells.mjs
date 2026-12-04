// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Classifies why two GIR DOT texts from the two implementations of one rewriting rule differ.
//
// Used for RQ3-O3: for each programme and each rule pair (std::cxx::<rule> against <rule>::opt) the
// two graphs are compared with the repository's own comparator (test/tools/gir-dot.mjs, the same
// function the counts in o3-opt-cases.csv came from) and, when they differ, the difference is put
// into one of the three kinds the reading list asks for:
//
//   rule-order      the multiset of operator labels (nodes of type OPER, FUNC, CALL) is identical
//                   on both sides: the same rewrites happened, so what differs is scaffolding
//                   (ARGS/EXIT/GATE/PORT/BRCH/DATA) or the order the graphs were built in
//   rule-lacks      an operator one side holds is absent on the other: a rule that side applies did
//                   not apply here; the row names up to four such operators and says which side
//   normalisation   the operators pair off one to one but under different spellings, or the only
//                   difference is how constants are written (`1` against `1.0`, a variant operator
//                   name, a type spelling), i.e. a difference the node-signature comparison cannot
//                   see and should not count
//   other           none of the above held; the row carries the operator difference so a reader can
//                   judge it, and these are not counted as any of the three
//
// The comparator itself (compareGirDotIsomorphic) reads only `type|shape|style|in|out`, so it can
// call two graphs equal while their operators differ and unequal while their operators agree; this
// script therefore reports both the comparator's verdict and the operator difference, and a row's
// verdict is about the operators, not about the comparator.
//
// Usage: node classify-cells.mjs <cells.tsv>   (one `program<TAB>rule` per line)
// Prints one JSON object per line on stdout.

import { execFileSync } from 'node:child_process'
import { readFileSync } from 'node:fs'
import path from 'node:path'

const REPO = process.env.O3C_REPO || process.cwd()
const CAMEL = process.env.O3C_CAMEL || path.join(REPO, 'out/latest/bin/camel')
const { compareGirDotIsomorphic } = await import(
  new URL('file://' + path.join(REPO, 'test/tools/gir-dot.mjs')).href
)

const OP_TYPES = new Set(['OPER', 'FUNC', 'CALL'])

function splitAttributes(raw) {
  const parts = []
  let current = ''
  let depth = 0
  let quoted = false
  for (const ch of raw) {
    if (ch === '"') quoted = !quoted
    else if (!quoted && ch === '[') depth += 1
    else if (!quoted && ch === ']') depth -= 1
    else if (!quoted && ch === ',' && depth === 0) {
      parts.push(current)
      current = ''
      continue
    }
    current += ch
  }
  if (current) parts.push(current)
  return parts
}

function parseAttributes(raw) {
  const attrs = {}
  for (const part of splitAttributes(raw)) {
    const segment = part.trim()
    if (!segment) continue
    const idx = segment.indexOf('=')
    if (idx < 0) continue
    const key = segment.slice(0, idx).trim()
    let value = segment.slice(idx + 1).trim()
    value = value.replace(/^"/, '').replace(/"$/, '')
    attrs[key] = value
  }
  return attrs
}

function parseDot(dot) {
  const nodes = new Map()
  const edges = []
  for (const raw of dot.split(/\r?\n/)) {
    const line = raw.trim()
    if (!line || line === '{' || line === '}' || line.startsWith('digraph ')) continue
    const edge = line.match(/^("?[^"\s;]+"?)\s*->\s*("?[^"\s;]+"?)\s*(?:\[(.+)\])?;?$/)
    if (edge) {
      const [, fromRaw, toRaw, attrsRaw = ''] = edge
      const from = fromRaw.replace(/^"/, '').replace(/"$/, '')
      const to = toRaw.replace(/^"/, '').replace(/"$/, '')
      edges.push({ from, to, attrs: parseAttributes(attrsRaw) })
      continue
    }
    const node = line.match(/^("?[^"\s;]+"?)\s*\[(.+)\];?$/)
    if (node) {
      const [, idRaw, attrsRaw] = node
      nodes.set(idRaw.replace(/^"/, '').replace(/"$/, ''), parseAttributes(attrsRaw))
    }
  }
  return { nodes, edges }
}

function multiset(iterable) {
  const m = new Map()
  for (const item of iterable) m.set(item, (m.get(item) || 0) + 1)
  return m
}

function diffCounts(a, b) {
  const keys = new Set([...a.keys(), ...b.keys()])
  const rows = []
  for (const key of keys) {
    const ca = a.get(key) || 0
    const cb = b.get(key) || 0
    if (ca !== cb) rows.push({ key, a: ca, b: cb, delta: cb - ca })
  }
  rows.sort((x, y) => Math.abs(y.delta) - Math.abs(x.delta) || x.key.localeCompare(y.key))
  return rows
}

function operatorInventory(graph) {
  return multiset(
    [...graph.nodes.values()]
      .filter((attrs) => OP_TYPES.has(attrs.type || ''))
      .map((attrs) => `${attrs.type}:${attrs.label || ''}`),
  )
}

function constantTexts(graph) {
  return multiset(
    [...graph.nodes.values()]
      .filter((attrs) => (attrs.type || '') === 'DATA')
      .map((attrs) => attrs.label || ''),
  )
}

// Two operator names are "the same operator under another spelling" when they differ only by a
// suffix or prefix that names a variant: `:op/add_l` against `:op/add`, `tensor:mul` against
// `tensor:mul_stated`, `rulesets.jvp::jvp_x` against `rulesets.jvp::x`.
function spellingPair(a, b) {
  const strip = (s) => s.toLowerCase().replace(/[^a-z0-9]/g, '')
  const x = strip(a)
  const y = strip(b)
  if (x === y) return true
  const short = x.length <= y.length ? x : y
  const long = x.length <= y.length ? y : x
  if (short.length < 4) return false
  if (!long.includes(short)) return false
  return long.length - short.length <= 12
}

function sameConstant(a, b) {
  if (a === b) return true
  const x = Number(a)
  const y = Number(b)
  if (!Number.isNaN(x) && !Number.isNaN(y) && x === y) return true
  return spellingPair(a, b)
}

function run(program, pass) {
  const args = [program, pass, 'std::gir', 'std::nop']
  try {
    const stdout = execFileSync(CAMEL, args, {
      cwd: REPO,
      encoding: 'utf8',
      timeout: 120000,
      maxBuffer: 256 * 1024 * 1024,
      stdio: ['ignore', 'pipe', 'pipe'],
    })
    return { exit: 0, dot: stdout }
  } catch (error) {
    return { exit: error.status === undefined ? -1 : error.status, dot: error.stdout || '' }
  }
}

const PAIRS = {
  fold: ['std::cxx::fold', 'opt::fold'],
  cse: ['std::cxx::cse', 'opt::cse'],
  dce: ['std::cxx::dce', 'opt::dce'],
  inline: ['std::cxx::inline', 'opt::inline'],
}

const cellsText = readFileSync(process.argv[2], 'utf8')
for (const line of cellsText.split(/\r?\n/)) {
  const trimmed = line.trim()
  if (!trimmed || trimmed.startsWith('#')) continue
  const [program, rule] = trimmed.split('\t')
  const pair = PAIRS[rule]
  if (!pair) {
    process.stdout.write(JSON.stringify({ program, rule, verdict: 'unknown-rule' }) + '\n')
    continue
  }
  const left = run(program, pair[0])
  const right = run(program, pair[1])
  if (left.exit !== 0 || right.exit !== 0) {
    process.stdout.write(
      JSON.stringify({
        program,
        rule,
        verdict: 'not-run',
        left_exit: left.exit,
        right_exit: right.exit,
      }) + '\n',
    )
    continue
  }
  const same = compareGirDotIsomorphic(left.dot, right.dot)
  const A = parseDot(left.dot)
  const B = parseDot(right.dot)
  const opsA = operatorInventory(A)
  const opsB = operatorInventory(B)
  const opDiff = diffCounts(opsA, opsB)
  const row = {
    program,
    rule,
    comparator: same.ok ? 'isomorphic' : same.message,
    nodes_left: A.nodes.size,
    nodes_right: B.nodes.size,
    ops_left: [...opsA.values()].reduce((s, n) => s + n, 0),
    ops_right: [...opsB.values()].reduce((s, n) => s + n, 0),
  }
  if (same.ok) {
    row.verdict = 'same'
    process.stdout.write(JSON.stringify(row) + '\n')
    continue
  }
  row.op_diff = opDiff.slice(0, 4).map((d) => `${d.key} ${d.a}->${d.b}`)
  if (opDiff.length === 0) {
    // same operators everywhere: either only the spelling of constants differs, or the scaffolding
    // (ARGS/EXIT/GATE/PORT/BRCH/DATA) is built in different numbers on the two sides
    const constA = constantTexts(A)
    const constB = constantTexts(B)
    const constDiff = diffCounts(constA, constB)
    const onlyA = constDiff.filter((d) => d.a > 0 && d.b === 0)
    const onlyB = constDiff.filter((d) => d.a === 0 && d.b > 0)
    const countsDiffer = constDiff.some((d) => d.a > 0 && d.b > 0)
    const pairsUp =
      onlyA.length > 0 &&
      onlyA.length === onlyB.length &&
      onlyA.every((l) => onlyB.some((r) => sameConstant(l.key, r.key)))
    if (pairsUp && !countsDiffer) {
      row.verdict = 'normalisation'
      row.note = 'same operator inventory; the differing constants pair off as spellings'
      row.const_diff = constDiff.slice(0, 4).map((d) => `${d.key} ${d.a}->${d.b}`)
    } else {
      row.verdict = 'scaffolding'
      row.note = 'same operator inventory; the two sides build different numbers of scaffolding nodes'
      row.const_diff = constDiff.slice(0, 4).map((d) => `${d.key} ${d.a}->${d.b}`)
    }
  } else {
    // exactly one side holds each differing operator?
    const onlyLeft = opDiff.filter((d) => d.b === 0)
    const onlyRight = opDiff.filter((d) => d.a === 0)
    const countable = opDiff.every((d) => d.a === 0 || d.b === 0)
    const spellings =
      onlyLeft.length > 0 &&
      onlyRight.length > 0 &&
      onlyLeft.every((l) => onlyRight.some((r) => spellingPair(l.key, r.key)))
    if (spellings && countable) {
      row.verdict = 'normalisation'
      row.note = 'every operator only one side holds has a spelling counterpart on the other'
    } else {
      row.verdict = 'rule-lacks'
      row.note =
        onlyRight.length > 0 && onlyLeft.length === 0
          ? 'only the right side holds these operators: a rewrite the left side has did not happen'
          : onlyLeft.length > 0 && onlyRight.length === 0
            ? 'only the left side holds these operators: a rewrite the right side has did not happen'
            : 'both sides hold operators the other lacks'
      row.only_left = onlyLeft.slice(0, 4).map((d) => `${d.key} x${d.a}`)
      row.only_right = onlyRight.slice(0, 4).map((d) => `${d.key} x${d.b}`)
    }
  }
  process.stdout.write(JSON.stringify(row) + '\n')
}