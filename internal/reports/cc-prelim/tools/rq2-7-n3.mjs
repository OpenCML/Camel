#!/usr/bin/env node
// N3 for the cases under test/cases/opt: one rewriting pass, applied two ways.
//
// The command line applies the pass to the whole programme and dumps the canonical document; a
// wrapper programme imports nothing new, but calls the same pass on one of the case's functions from
// inside a programme and dumps the same canonical document for that one graph. The two documents are
// compared per function, and the programme's output is compared with and without the pass.
//
// Usage:
//   node internal/reports/cc-prelim/tools/rq2-7-n3.mjs --bin <camel> [options]
//
// Options:
//   --bin <path>      the camel executable to run (required)
//   --cases <dir>     the directory of case programmes (default test/cases/opt)
//   --out <dir>       where the csv and meta land (default ./rq2-7-n3-out)
//   --passes <list>   comma list of fold|cse|dce (default fold,cse,dce)
//   --jobs <n>        how many cases at once (default 6)
//   --limit <n>       stop after n cases, for a smoke run
//   --keep            keep the generated wrappers beside the output
//   --help            this text
//
// Exit code: 0 when every case was measured, 1 when a case could not be wrapped or run (its row is
// still written, with the reason), 2 on bad usage.

import { execFileSync } from 'node:child_process'
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, rmSync, statSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { dirname, join, relative, resolve } from 'node:path'
import crypto from 'node:crypto'

const argv = process.argv.slice(2)
const help = argv.includes('--help') || argv.includes('-h')
const flag = (name, fallback) => {
  const i = argv.indexOf(name)
  return i >= 0 && i + 1 < argv.length ? argv[i + 1] : fallback
}
if (help || argv.length === 0) {
  console.log(readFileSync(new URL(import.meta.url), 'utf8').split('\n').filter((l) => l.startsWith('//') || l.trim() === '').map((l) => l.replace(/^\/\/ ?/, '')).join('\n').trim())
  process.exit(help ? 0 : 2)
}

const bin = flag('--bin')
if (!bin) { console.error('rq2-7-n3: --bin is required (see --help)'); process.exit(2) }
const casesRoot = resolve(flag('--cases', 'test/cases/opt'))
const outDir = resolve(flag('--out', 'rq2-7-n3-out'))
const passes = flag('--passes', 'fold,cse,dce').split(',').filter(Boolean)
const jobs = Number(flag('--jobs', '6'))
const limit = Number(flag('--limit', '0'))
const keep = argv.includes('--keep')
const home = resolve(dirname(bin), '..')

const PASS = {
  fold: { word: 'opt::fold', inSource: 'opt::fold' },
  cse: { word: 'opt::cse', inSource: 'opt::cse' },
  dce: { word: 'opt::dce', inSource: 'opt::dce' }
}

function walk(dir) {
  const out = []
  for (const e of readdirSync(dir).sort()) {
    const p = join(dir, e)
    const s = statSync(p)
    if (s.isDirectory()) out.push(...walk(p))
    else if (e.endsWith('.cml')) out.push(p)
  }
  return out
}

function run(args, cwd) {
  try {
    const stdout = execFileSync(bin, args, { cwd, env: { ...process.env, CAMEL_HOME: home }, encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'], timeout: 120000 })
    return { code: 0, stdout: stdout.replace(/\r\n/g, '\n'), stderr: '' }
  } catch (error) {
    return { code: error.status ?? -1, stdout: String(error.stdout ?? '').replace(/\r\n/g, '\n'), stderr: String(error.stderr ?? '').replace(/\r\n/g, '\n') }
  }
}

// The functions a case defines at its top level, in source order, `main` left out.
function functionsOf(source) {
  const names = []
  for (const m of source.matchAll(/^[ \t]*(?:export[ \t]+)?func[ \t]+([A-Za-z_]\w*)[ \t]*[(<]/gm)) {
    if (m[1] !== 'main') names.push(m[1])
  }
  return [...new Set(names)]
}

// The case, with its `main` put aside and a new `main` that applies one pass to one function and
// dumps the canonical document of the result.
function wrapperOf(source, fn, pass, form) {
  const lines = source.split('\n')
  let renamed = 0
  const body = lines.map((line) => {
    if (/^[ \t]*func[ \t]+main[ \t]*\(/.test(line)) { renamed += 1; return line.replace(/func[ \t]+main/, 'func main_set_aside') }
    return line
  })
  if (renamed === 0) return null
  if (!/^[ \t]*import[ \t]+opt\b/m.test(source)) body.unshift('import opt')
  if (!/^[ \t]*import[ \t]+\{[^}]*\bjgir\b/m.test(source)) body.unshift('import { jgir } from std')
  const call = PASS[pass].inSource
  body.push(`
// The same pass, on the same function, called where the programme calls it.
func main() sync {
    let f = ${fn}
    let g = match f->${call} {
        case error e => f
        case h => h
    }
    let d = match g->jgir${form === 'plain' ? '' : '<canonical: true>'} {
        case error e => g
        case h => h
    }
    d
}
`)
  return body.join('\n')
}

// The canonical form drops the function names, and the plain form keeps them: the plain document is
// read only to find which graph is the function's, and the canonical document is the one compared.
function graphOf(canonicalText, namedText, fn) {
  let canon, named
  try { canon = JSON.parse(canonicalText); named = JSON.parse(namedText) } catch { return { graph: null, why: 'not json' } }
  const cg = canon.graphs || []
  const ng = named.graphs || []
  if (cg.length !== ng.length) return { graph: null, why: `graph count differs between the two forms (${cg.length} vs ${ng.length})` }
  const ids = ng.map((g, i) => (typeof g.name === 'string' && (g.name === fn || g.name.endsWith('::' + fn)) ? i : -1)).filter((i) => i >= 0)
  if (ids.length !== 1) return { graph: null, why: `the function has ${ids.length} graphs in the plain form` }
  return { graph: cg[ids[0]], why: '' }
}

const work = mkdtempSync(join(tmpdir(), 'rq2-7-n3-'))
const cases = walk(casesRoot)
const rows = []
const notes = []

function measureCase(file) {
  const rel = relative(process.cwd(), file).split('\\').join('/')
  const source = readFileSync(file, 'utf8')
  const fns = functionsOf(source)
  const plain = run([file, 'std::fvm'], process.cwd())
  const t0 = Date.now()
  if (plain.code !== 0) {
    notes.push(`${rel}: not measured, the programme itself exits ${plain.code}: ${(plain.stderr || plain.stdout).split('\n')[0]}`)
    return [{ program: rel, function: '', pass: '', exit_plain: plain.code, exit_cli: '', exit_wrap: '', same_document: '', same_output: '', detail: 'the programme does not exit 0' }]
  }
  if (fns.length === 0) {
    notes.push(`${rel}: not measured, no function to apply a pass to`)
    return []
  }
  const out = []
  for (const fn of fns) {
    for (const pass of passes) {
      const row = { program: rel, function: fn, pass, exit_plain: plain.code, exit_cli: '', exit_wrap: '', same_document: '', same_output: '', detail: '' }
      // the command line: the pass over the whole programme, the canonical document, and beside it
      // the plain document, which is the only one that still carries the function names
      const cli = run([file, PASS[pass].word, 'std::jgir', 'canonical=true'], process.cwd())
      const namedCli = run([file, PASS[pass].word, 'std::jgir'], process.cwd())
      row.exit_cli = cli.code
      // the programme: the same pass on the one function, dumped the same two ways
      const wrapped = wrapperOf(source, fn, pass, 'canonical')
      const wrappedPlain = wrapperOf(source, fn, pass, 'plain')
      if (wrapped === null) { row.detail = 'no main to set aside'; out.push(row); continue }
      const tag = crypto.createHash('sha1').update(rel + fn + pass).digest('hex').slice(0, 12)
      const wpath = join(work, tag + '.cml')
      const wpathPlain = join(work, tag + '-plain.cml')
      writeFileSync(wpath, wrapped)
      writeFileSync(wpathPlain, wrappedPlain)
      const inprog = run([wpath], process.cwd())
      const namedWrap = run([wpathPlain], process.cwd())
      row.exit_wrap = inprog.code
      if (cli.code === 0 && inprog.code === 0) {
        const a = graphOf(cli.stdout, namedCli.stdout, fn)
        const b = graphOf(inprog.stdout, namedWrap.stdout, fn)
        if (a.graph === null || b.graph === null) row.detail = `graph not found (cli=${a.graph === null ? a.why : 'ok'}, in-program=${b.graph === null ? b.why : 'ok'})`
        else {
          row.same_document = JSON.stringify(a.graph) === JSON.stringify(b.graph)
          if (!row.same_document) row.detail += 'canonical document differs; '
        }
      } else {
        row.detail += `cli exit ${cli.code}, wrapper exit ${inprog.code}: ${(inprog.stderr || '').split('\n')[0]}; `
      }
      // the output: the programme run with the pass, against the programme run without it
      const withPass = run([file, PASS[pass].word, 'std::fvm'], process.cwd())
      row.same_output = withPass.code === plain.code && withPass.stdout === plain.stdout
      if (row.same_output !== true) row.detail += `stdout differs under ${pass}; `
      out.push(row)
      if (keep) writeFileSync(join(outDir, `wrapper-${fn}-${pass}.cml`), wrapped)
    }
  }
  return out
}

mkdirSync(outDir, { recursive: true })
const pool = []
let next = 0
const selected = limit > 0 ? cases.slice(0, limit) : cases
const started = Date.now()
async function worker() {
  while (true) {
    const i = next++
    if (i >= selected.length) return
    const file = selected[i]
    try {
      const rowsHere = measureCase(file)
      rows.push(...rowsHere)
    } catch (error) {
      notes.push(`${relative(process.cwd(), file)}: threw ${error && error.message ? error.message : String(error)}`)
    }
    if ((i + 1) % 25 === 0) console.error(`rq2-7-n3: ${i + 1}/${selected.length} cases, ${rows.length} rows, ${((Date.now() - started) / 1000).toFixed(0)}s`)
  }
}
await Promise.all(Array.from({ length: Math.max(1, jobs) }, () => worker()))

rows.sort((a, b) => (a.program + a.function + a.pass).localeCompare(b.program + b.function + b.pass))
const header = ['program', 'function', 'pass', 'exit_plain', 'exit_cli', 'exit_wrap', 'same_document', 'same_output', 'detail']
const esc = (v) => (/[",\n]/.test(String(v ?? '')) ? `"${String(v ?? '').replace(/"/g, '""')}"` : String(v ?? ''))
const csv = join(outDir, 'n3-opt-cases.csv')
writeFileSync(csv, [header.join(','), ...rows.map((r) => header.map((h) => esc(r[h])).join(','))].join('\n') + '\n')
writeFileSync(join(outDir, 'n3-opt-cases.notes.txt'), notes.join('\n') + (notes.length ? '\n' : ''))

const measured = rows.filter((r) => r.same_document !== '')
const both = measured.filter((r) => r.same_document === true)
const byPass = {}
for (const r of measured) {
  byPass[r.pass] ||= { rows: 0, sameDocument: 0, sameOutput: 0 }
  byPass[r.pass].rows += 1
  if (r.same_document === true) byPass[r.pass].sameDocument += 1
  if (r.same_output === true) byPass[r.pass].sameOutput += 1
}
console.log(JSON.stringify({
  bin, cases: selected.length, rows: rows.length, measuredRows: measured.length,
  sameDocument: both.length, sameOutput: rows.filter((r) => r.same_output === true).length,
  byPass, notes: notes.length, csv, seconds: Math.round((Date.now() - started) / 1000)
}, null, 2))
if (!keep) { /* the wrappers live in the temp dir and go with it */ }
process.exit(notes.length === 0 ? 0 : 1)