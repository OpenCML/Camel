#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// N3 over the case programmes: one rewriting pass, applied two ways.
//
// The command line applies the pass to the whole programme; a generated wrapper programme calls the
// same pass implementation on one of the case's functions from inside a programme. For each function
// the two readings are compared as graphs -- the repository's own comparator, the same one the other
// N3 tooling uses -- and, beside it, as canonical documents. The programme's own output is compared
// with and without the pass as well.
//
// Usage:
//   node internal/reports/cc-prelim/tools/rq2-7-n3.mjs --bin <camel> [options]
//
// Options:
//   --bin <path>      the camel executable to run (required)
//   --cases <dir>     the directory of case programmes (default test/cases/opt)
//   --out <dir>       where the csv and the notes land (default ./rq2-7-n3-out)
//   --passes <list>   comma list of fold|cse|dce (default fold,cse,dce)
//   --jobs <n>        how many cases at once (default 6)
//   --limit <n>       stop after n cases, for a smoke run
//   --keep            keep the generated wrappers beside the output
//   --help            this text
//
// Exit code: 0 when every case was measured, 1 when some case could not be measured (its row or its
// note says why), 2 on bad usage.

import { execFileSync } from 'node:child_process'
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { dirname, join, relative, resolve } from 'node:path'
import crypto from 'node:crypto'
import { fileURLToPath } from 'node:url'

const { compareGirDotIsomorphic } = await import(new URL('../../../../test/tools/gir-dot.mjs', import.meta.url).href)

const argv = process.argv.slice(2)
const help = argv.includes('--help') || argv.includes('-h')
const flag = (name, fallback) => {
  const i = argv.indexOf(name)
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback
}
if (help || argv.length === 0) {
  const text = readFileSync(fileURLToPath(import.meta.url), 'utf8')
  console.log(text.split('\n').filter((l) => l.startsWith('//') || l.trim() === '').map((l) => l.replace(/^\/\/ ?/, '')).join('\n').trim())
  process.exit(help ? 0 : 2)
}

const bin = resolve(flag('--bin'))
if (!argv.includes('--bin')) { console.error('rq2-7-n3: --bin is required (see --help)'); process.exit(2) }
const casesRoot = resolve(flag('--cases', 'test/cases/opt'))
const outDir = resolve(flag('--out', 'rq2-7-n3-out'))
const passes = flag('--passes', 'fold,cse,dce').split(',').filter(Boolean)
const jobs = Number(flag('--jobs', '6'))
const limit = Number(flag('--limit', '0'))
const keep = argv.includes('--keep')
const home = resolve(dirname(bin), '..')
const PASS = { fold: 'opt::fold', cse: 'opt::cse', dce: 'opt::dce' }

function walk(dir) {
  const out = []
  for (const e of readdirSync(dir).sort()) {
    const p = join(dir, e)
    if (statSync(p).isDirectory()) out.push(...walk(p))
    else if (e.endsWith('.cml')) out.push(p)
  }
  return out
}

function run(args) {
  try {
    const stdout = execFileSync(bin, args, { cwd: process.cwd(), env: { ...process.env, CAMEL_HOME: home }, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'], timeout: 180000 })
    return { code: 0, stdout: stdout.replace(/\r\n/g, '\n'), stderr: '' }
  } catch (error) {
    return { code: error.status ?? -1, stdout: String(error.stdout ?? '').replace(/\r\n/g, '\n'), stderr: String(error.stderr ?? '').replace(/\r\n/g, '\n') }
  }
}

function functionsOf(source) {
  const names = []
  for (const m of source.matchAll(/^[ \t]*(?:export[ \t]+)?func[ \t]+([A-Za-z_]\w*)[ \t]*[(<]/gm)) {
    if (m[1] !== 'main') names.push(m[1])
  }
  return [...new Set(names)]
}

// The case with its `main` set aside, and a `main` that applies one pass to one function and dumps
// the result -- as a graph (`gir`) or as the canonical document (`jgir<canonical: true>`).
function wrapperOf(source, fn, pass, form) {
  const lines = source.split('\n')
  let renamed = 0
  const body = lines.map((line) => {
    if (/^[ \t]*func[ \t]+main[ \t]*\(/.test(line)) { renamed += 1; return line.replace(/func[ \t]+main/, 'func main_set_aside') }
    return line
  })
  if (renamed === 0) return null
  if (!/^[ \t]*import[ \t]+opt\b/m.test(source)) body.unshift('import opt')
  if (!/^[ \t]*import[ \t]+\{[^}]*\b(gir|jgir)\b/m.test(source)) body.unshift(form === 'gir' ? 'import { gir } from std' : 'import { jgir } from std')
  const dumper = form === 'gir' ? 'gir' : 'jgir<canonical: true>'
  body.push(`
// The same pass implementation, on the same function, called where the programme calls it.
func main() sync {
    let f = ${fn}
    let g = match f->${PASS[pass]} {
        case error e => f
        case h => h
    }
    let d = match g->${dumper} {
        case error e => g
        case h => h
    }
    d
}
`)
  return body.join('\n')
}

// One function's own level out of a whole-programme DOT. The dump draws each function as a
// `subgraph cluster_*` whose first label is its name, and draws a function-valued node's own graph
// as a *nested* cluster inside it -- so the block, taken whole, carries other functions' nodes too.
// Only the lines at the block's own node indentation are this function's graph; deeper lines belong
// to the nested graphs. Graph references (`__g_123__`) are renumbered by order of first appearance,
// because the numbers are local to the document that carries them. Nothing else is normalised: the
// comparison is still the repository's.
function functionDot(whole, fn) {
  const lines = whole.split('\n')
  const hits = []
  for (let i = 0; i < lines.length; i += 1) {
    const open = /^(\s*)subgraph cluster_\w+ \{\s*$/.exec(lines[i])
    if (!open) continue
    const depth = open[1].length
    const close = new RegExp('^' + open[1] + '\\}\s*$')
    let j = i + 1
    while (j < lines.length && !close.test(lines[j])) j += 1
    if (j >= lines.length) continue
    const block = lines.slice(i, j + 1)
    let label = null
    for (const line of block.slice(1, 4)) {
      const m = /label="([^"]*)"/.exec(line)
      if (m) { label = m[1]; break }
    }
    if (label !== null && (label === fn || label.endsWith('::' + fn))) hits.push({ block, depth })
  }
  if (hits.length !== 1) return null
  const { block, depth } = hits[0]
  const own = []
  for (const line of block) {
    if (/^\s*/.exec(line)[0].length !== depth + 4) continue
    const text = line.trim()
    if (text.startsWith('subgraph ')) continue
    if (/\[.*\];?$/.test(text) || /->/.test(text)) own.push(text)
  }
  const refs = new Map()
  return ['digraph GraphIR {', '  subgraph cluster_view {', `    label="${fn}";`, ...own.map((l) => '    ' + l), '  }', '}']
    .join('\n')
    .replace(/__g_\d+__/g, (hit) => {
      if (!refs.has(hit)) refs.set(hit, `__g_ref${refs.size}__`)
      return refs.get(hit)
    })
}
const work = mkdtempSync(join(tmpdir(), 'rq2-7-n3-'))
const rows = []
const notes = []
const allCases = walk(casesRoot)
const selected = limit > 0 ? allCases.slice(0, limit) : allCases

function measureCase(file) {
  const rel = relative(process.cwd(), file).split('\\').join('/')
  const source = readFileSync(file, 'utf8')
  const fns = functionsOf(source)
  const plain = run([file, 'std::fvm'])
  if (plain.code !== 0) {
    notes.push(`${rel}: not measured, the programme itself exits ${plain.code}: ${(plain.stderr || plain.stdout).split('\n')[0]}`)
    return [{ program: rel, function: '', pass: '', exit_plain: plain.code, exit_cli: '', exit_wrap: '', same_graph: '', same_document: '', same_output: '', detail: 'the programme does not exit 0' }]
  }
  if (fns.length === 0) { notes.push(`${rel}: not measured, no function to apply a pass to`); return [] }
  const out = []
  for (const fn of fns) {
    for (const pass of passes) {
      const row = { program: rel, function: fn, pass, exit_plain: plain.code, exit_cli: '', exit_wrap: '', same_graph: '', same_document: '', same_output: '', detail: '' }
      const cliDot = run([file, PASS[pass], 'std::gir', 'std::nop'])
      const cliCanon = run([file, PASS[pass], 'std::jgir', 'canonical=true'])
      row.exit_cli = cliDot.code
      const wtxt = wrapperOf(source, fn, pass, 'gir')
      const wcanon = wrapperOf(source, fn, pass, 'jgir')
      if (wtxt === null) { row.detail = 'no main to set aside'; out.push(row); continue }
      const tag = crypto.createHash('sha1').update(rel + fn + pass).digest('hex').slice(0, 12)
      const wdot = join(work, `${tag}.dot.cml`)
      const wdoc = join(work, `${tag}.jgir.cml`)
      writeFileSync(wdot, wtxt)
      writeFileSync(wdoc, wcanon)
      const inDot = run([wdot])
      const inCanon = run([wdoc])
      row.exit_wrap = inDot.code
      if (cliDot.code === 0 && inDot.code === 0) {
        const a = functionDot(cliDot.stdout, fn)
        const b = functionDot(inDot.stdout, fn)
        if (a === null || b === null) row.detail += `graph not found (cli=${a === null ? 'missing' : 'ok'}, in-program=${b === null ? 'missing' : 'ok'}); `
        else {
          const verdict = compareGirDotIsomorphic(a, b)
          row.same_graph = verdict.ok === true
          if (verdict.ok !== true) row.detail += `graph: ${verdict.message}; `
        }
      } else {
        row.detail += `cli exit ${cliDot.code}, wrapper exit ${inDot.code}: ${(inDot.stderr || '').split('\n')[0]}; `
      }
      // the canonical documents, compared as they stand -- a secondary ruler, see the page
      if (cliCanon.code === 0 && inCanon.code === 0) row.same_document = cliCanon.stdout === inCanon.stdout
      const withPass = run([file, PASS[pass], 'std::fvm'])
      row.same_output = withPass.code === plain.code && withPass.stdout === plain.stdout
      if (row.same_output !== true) row.detail += `stdout differs under ${pass}; `
      out.push(row)
      if (keep) { writeFileSync(join(outDir, `wrapper-${fn}-${pass}.gir.cml`), wtxt); writeFileSync(join(outDir, `wrapper-${fn}-${pass}.jgir.cml`), wcanon) }
    }
  }
  return out
}

mkdirSync(outDir, { recursive: true })
let next = 0
const started = Date.now()
async function worker() {
  while (true) {
    const i = next++
    if (i >= selected.length) return
    try { rows.push(...measureCase(selected[i])) } catch (error) { notes.push(`${relative(process.cwd(), selected[i])}: threw ${error && error.message ? error.message : String(error)}`) }
    if ((i + 1) % 25 === 0) console.error(`rq2-7-n3: ${i + 1}/${selected.length} cases, ${rows.length} rows, ${Math.round((Date.now() - started) / 1000)}s`)
  }
}
await Promise.all(Array.from({ length: Math.max(1, jobs) }, () => worker()))

rows.sort((a, b) => (a.program + a.function + a.pass).localeCompare(b.program + b.function + b.pass))
const header = ['program', 'function', 'pass', 'exit_plain', 'exit_cli', 'exit_wrap', 'same_graph', 'same_document', 'same_output', 'detail']
const esc = (v) => (/[",\n]/.test(String(v ?? '')) ? `"${String(v ?? '').replace(/"/g, '""')}"` : String(v ?? ''))
const csv = join(outDir, 'n3-opt-cases.csv')
writeFileSync(csv, [header.join(','), ...rows.map((r) => header.map((h) => esc(r[h])).join(','))].join('\n') + '\n')
writeFileSync(join(outDir, 'n3-opt-cases.notes.txt'), notes.join('\n') + (notes.length ? '\n' : ''))

const measured = rows.filter((r) => r.same_graph !== '')
const byPass = {}
for (const r of measured) {
  byPass[r.pass] ||= { rows: 0, sameGraph: 0, sameDocument: 0, sameOutput: 0 }
  byPass[r.pass].rows += 1
  if (r.same_graph === true) byPass[r.pass].sameGraph += 1
  if (r.same_document === true) byPass[r.pass].sameDocument += 1
  if (r.same_output === true) byPass[r.pass].sameOutput += 1
}
console.log(JSON.stringify({
  bin, cases: selected.length, rows: rows.length, measuredRows: measured.length,
  sameGraph: measured.filter((r) => r.same_graph === true).length,
  sameDocument: measured.filter((r) => r.same_document === true).length,
  sameOutput: rows.filter((r) => r.same_output === true).length,
  byPass, notes: notes.length, csv, seconds: Math.round((Date.now() - started) / 1000)
}, null, 2))
if (!keep) rmSync(work, { recursive: true, force: true })
process.exit(notes.length === 0 && measured.length === rows.length ? 0 : 1)