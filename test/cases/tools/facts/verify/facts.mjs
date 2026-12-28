// Shared readings for the facts cases: the per-graph tallies, per-kind lines and
// revisions a rewriting pass leaves, and the labels and bracket lists the draft cases
// print. A case keeps its own numbers, graph names and lists.

// Kinds whose computation reads operator declarations: the read puts the declaration
// epoch into the fact's stamp (src/kernel/facts/facts.cpp#Store::find), so a new declaration invalidates it.
const readsDeclarations = new Set([
  'core.instance', 'core.reorder', 'core.effects', 'core.nodeEffects', 'core.regionEffects',
  'core.operatorEffects', 'core.resources', 'core.portNeedsWholeSequence'])
const readsNone = new Set(['core.shape', 'core.range', 'core.calls', 'core.controlRegions',
  'core.sequenceUse', 'core.loopDomain', 'core.constant'])
const KIND_LINE = /^FACTS graph kind (\S+) (\S+) valid=(\d+) revalidated=(\d+) stale=(\d+) gone=(\d+)$/

const num = (assert, out, re, what) => {
  const m = out.match(re)
  assert(m, `missing ${what}`)
  return Number(m[1])
}
const revision = (assert, out, prefix, graph) =>
  num(assert, out, new RegExp(`FACTS ${prefix} revision ${graph} (\\d+)`), `${prefix} revision of ${graph}`)
const kindsOf = (assert, out, g) => {
  const lines = out.split('\n').filter((l) => l.startsWith(`FACTS graph kind ${g} `))
  assert(lines.length > 0, `${g} has no per-kind line`)
  return lines.map((line) => {
    const m = line.match(KIND_LINE)
    assert(m, `unreadable per-kind line: ${line}`)
    return { kind: m[2], valid: Number(m[3]), revalidated: Number(m[4]), stale: Number(m[5]), gone: Number(m[6]) }
  })
}
const seedAndTally = (out) => {
  const seededGraph = {}, tallyGraph = {}
  for (const l of out.split('\n')) {
    let m = l.match(/^FACTS seeded graph (.+?) (\d+)$/)
    if (m) seededGraph[m[1]] = Number(m[2])
    m = l.match(/^FACTS graph (.+?) valid=(\d+) revalidated=(\d+) stale=(\d+) gone=(\d+)$/)
    if (m) tallyGraph[m[1]] = [Number(m[2]), Number(m[3]), Number(m[4]), Number(m[5])]
  }
  return { seededGraph, tallyGraph }
}
const tallyAddsUp = (assert, seededGraph, tallyGraph, g) => {
  assert(tallyGraph[g], `${g} has no per-graph tally`)
  const [v, r, s, go] = tallyGraph[g]
  assert(v + r + s + go === seededGraph[g],
    `${g}: the tally (valid=${v} revalidated=${r} stale=${s} gone=${go}) does not add up to the ${seededGraph[g]} seeded facts`)
}
const sumKinds = (assert, out, g, tallyGraph, who) => {
  let sum = [0, 0, 0, 0]
  for (const k of kindsOf(assert, out, g)) {
    sum = [sum[0] + k.valid, sum[1] + k.revalidated, sum[2] + k.stale, sum[3] + k.gone]
    if (readsDeclarations.has(k.kind)) {
      assert(k.valid < k.valid + k.revalidated + k.stale + k.gone,
        `${g} ${k.kind}: every seeded fact that reads declarations read valid on a graph ${who} rewrote`)
    }
  }
  assert(sum.join() === tallyGraph[g].join(), `${g}: the per-kind lines do not add up to the per-graph tally`)
}
const afterRecompute = (assert, out, { readable, sharedId }) => {
  assert(/FACTS recomputed [1-9]\d*/.test(out), 'nothing was recomputed')
  const after = out.match(/^FACTS after recompute valid=(\d+) stale=(\d+) gone=(\d+)$/m)
  assert(after, 'missing the after-recompute line')
  assert(after[2] === '0', `${after[2]} readable facts stayed stale after the recompute`)
  if (readable) assert(Number(after[1]) > 0, 'no fact was readable after the recompute')
  assert(Number(after[1]) + Number(after[2]) + Number(after[3]) === 373,
    `the after-recompute tally counts ${Number(after[1]) + Number(after[2]) + Number(after[3])} facts, not the 373 the seed left`)
  assert(/FACTS verify equal=\d+ differ=0\n/.test(out), 'every fact that verifies equals a fresh computation')
  if (sharedId) assert(!out.includes('shared id'), 'one graph per GraphId')
}

// std::cxx::inline adds no declaration, so the epoch holds and the graphs it left keep
// every seeded fact; the graphs it rewrote are new objects whose declaration-reading
// facts read stale or gone unless the inliner stored the same fact again.
export function rewriteInline(assert, input) {
  const out = input.normalized.stdout
  const seed = num(assert, out, /FACTS epoch seed=(\d+)/, 'seed epoch')
  const check = num(assert, out, /FACTS epoch check=(\d+)/, 'check epoch')
  assert(seed === check, `std::cxx::inline added a declaration (epoch ${seed} -> ${check}); this case asserts that it does not`)
  const { seededGraph, tallyGraph } = seedAndTally(out)
  let seeded = 0, goneOnGraphs = 0
  for (const g of ['__root__', 'count', 'countdown', 'layer', 'main', 'total', 'twice']) {
    tallyAddsUp(assert, seededGraph, tallyGraph, g)
    seeded += seededGraph[g]
    goneOnGraphs += tallyGraph[g][3]
  }
  assert(seeded + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>'] === 355,
    `the seed left ${seeded + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>']} facts, not 355`)
  assert(!tallyGraph['prelude::last<int, pure>'] && !tallyGraph['prelude::collect<int, pure>'],
    'prelude::last<int, pure> or prelude::collect<int, pure> has a tally although std::cxx::inline dropped it')
  assert(goneOnGraphs + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>'] === 201,
    `the per-graph tallies count ${goneOnGraphs + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>']} gone, not 201`)
  // The 18 seeded facts anchored on a graph the walk from the root does not reach have no
  // per-graph tally, so the total is 201 + 18.
  const goneTotal = out.match(/^FACTS gone (\d+)$/m)
  assert(goneTotal && Number(goneTotal[1]) === 201 + 18, `FACTS gone reads ${goneTotal && goneTotal[1]}, not 219`)
  // The graphs std::cxx::inline did not change: every seeded fact is valid, none stale,
  // none gone, and the revision held.
  for (const g of ['countdown', 'layer', 'total', 'twice']) {
    assert(revision(assert, out, 'seed', g) === revision(assert, out, 'check', g), `std::cxx::inline changed ${g}`)
    for (const k of kindsOf(assert, out, g)) {
      assert(k.valid > 0 && k.stale === 0 && k.gone === 0,
        `${g} ${k.kind}: a fact of a graph the pass did not change is not valid (valid=${k.valid} stale=${k.stale} gone=${k.gone})`)
    }
  }
  // main and count moved their revisions; the root graph is a new object whose revision
  // reads the same 1 as the seed's, so the count of its gone facts says it was replaced.
  for (const g of ['count', 'main']) {
    assert(revision(assert, out, 'seed', g) !== revision(assert, out, 'check', g), `std::cxx::inline did not change ${g}`)
  }
  assert(revision(assert, out, 'seed', '__root__') === revision(assert, out, 'check', '__root__'),
    'the root graph revision moved; the note on the root graph is stale')
  assert(tallyGraph['__root__'][3] > 0, 'no seeded fact of the root graph is gone although the inliner replaced it')
  for (const g of ['__root__', 'count', 'main']) sumKinds(assert, out, g, tallyGraph, 'std::cxx::inline')
  afterRecompute(assert, out, { readable: false, sharedId: true })
}

// std::opt's algebra phase loads the rules library, whose import declares its operators:
// a declaration change invalidates a fact even when its graph did not change. The graphs
// the pass did not change go stale where they read declarations and stay valid where
// they read none; the graphs it rewrote carry no fact from the old epoch as valid.
export function rewriteOpt(assert, input, who, explains) {
  const out = input.normalized.stdout
  const seed = num(assert, out, /FACTS epoch seed=(\d+)/, 'seed epoch')
  const check = num(assert, out, /FACTS epoch check=(\d+)/, 'check epoch')
  assert(check > seed, `${who} added no declaration (epoch ${seed} -> ${check})${explains ? '; this case explains the stale facts by a declaration-epoch change' : ''}`)
  const { seededGraph, tallyGraph } = seedAndTally(out)
  let seeded = 0, goneOnGraphs = 0
  for (const g of ['__root__', 'count', 'countdown', 'layer', 'total', 'twice']) {
    tallyAddsUp(assert, seededGraph, tallyGraph, g)
    seeded += seededGraph[g]
    goneOnGraphs += tallyGraph[g][3]
  }
  assert(!tallyGraph['main'], 'main has a tally although std::opt dropped it')
  assert(seeded + seededGraph['main'] + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>'] === 355,
    `the seed left ${seeded + seededGraph['main'] + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>']} facts, not 355`)
  assert(!tallyGraph['prelude::last<int, pure>'] && !tallyGraph['prelude::collect<int, pure>'],
    'prelude::last<int, pure> or prelude::collect<int, pure> has a tally although std::opt dropped it')
  assert(goneOnGraphs + seededGraph['main'] + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>'] === 253,
    `the per-graph tallies count ${goneOnGraphs + seededGraph['main'] + seededGraph['prelude::last<int, pure>'] + seededGraph['prelude::collect<int, pure>']} gone, not 253`)
  // The 18 seeded facts anchored on a graph the walk from the root does not reach have no
  // per-graph tally, so the total is 253 + 18.
  const goneTotal = out.match(/^FACTS gone (\d+)$/m)
  assert(goneTotal && Number(goneTotal[1]) === 253 + 18, `FACTS gone reads ${goneTotal && goneTotal[1]}, not 271`)
  // The graphs std::opt did not change: a fact that reads declarations or operator records
  // is stale (a pass that reads the same node again after the epoch moved can store it
  // again, as layer's core.nodeEffects does for one node, so only stale > 0 is asserted
  // while the tallies pin the rest), a fact that reads none is valid, and none is gone.
  for (const g of ['layer', 'total', 'twice']) {
    assert(revision(assert, out, 'seed', g) === revision(assert, out, 'check', g), `std::opt changed ${g}`)
    for (const k of kindsOf(assert, out, g)) {
      assert(k.gone === 0, `${g} ${k.kind}: a fact is gone although the pass changed neither its graph nor a declaration`)
      if (readsDeclarations.has(k.kind)) {
        assert(k.stale > 0, `${g} ${k.kind}: a fact that reads declarations did not go stale after the declaration-epoch change`)
      }
      if (readsNone.has(k.kind)) {
        assert(k.valid > 0 && k.stale === 0, `${g} ${k.kind}: a fact that reads no declaration is not valid (valid=${k.valid} stale=${k.stale})`)
      }
    }
  }
  // The graphs std::opt rewrote: each graph's per-kind lines add up to its tally, and no
  // declaration-reading kind reads all valid (a new graph object carries no fact from the
  // old epoch: what reads valid was computed again on it).
  for (const g of ['count', 'countdown', '__root__']) {
    assert(revision(assert, out, 'seed', g) !== revision(assert, out, 'check', g), `std::opt did not change ${g}`)
    sumKinds(assert, out, g, tallyGraph, 'std::opt')
  }
  afterRecompute(assert, out, { readable: true, sharedId: false })
}

// The line printed after a label; the label must be present and followed by one.
export function after(assert, lines, label) {
  const i = lines.indexOf(label)
  assert(i >= 0, `missing: ${label}`)
  assert(i + 1 < lines.length, `nothing after: ${label}`)
  return lines[i + 1]
}

// The items of one bracketed list, split at the top-level commas.
export function splitList(assert, text) {
  assert(text.startsWith('[') && text.endsWith(']'), `not a list: ${text}`)
  const inner = text.slice(1, -1)
  if (inner.trim() === '') return []
  const items = []
  let depth = 0, start = 0
  for (let i = 0; i < inner.length; i++) {
    const ch = inner[i]
    if (ch === '[') depth += 1
    else if (ch === ']') depth -= 1
    else if (ch === ',' && depth === 0) {
      items.push(inner.slice(start, i).trim())
      start = i + 1
    }
  }
  items.push(inner.slice(start).trim())
  return items
}
