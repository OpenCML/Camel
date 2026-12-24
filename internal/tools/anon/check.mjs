#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The compliance checks a generated tree has to pass before it can leave the machine.
 *
 *   node internal/tools/anon/check.mjs <tree> [--binary <path>] [--program <file.lang>]
 *
 * Five checks, each printing its own evidence:
 *   1. banned words: the project's name in any case, the organisation, the machine's
 *      user name, the checkout paths and the tailnet host -- zero hits. The word list is
 *      `anon.mjs`'s table, imported here: the generator is the one source of it and this
 *      gate keeps no copy of its own;
 *   2. secrets: a second, independent scan (different file set and different patterns
 *      from the one `anon.mjs` uses while rewriting), zero hits;
 *   3. commit ids: no commit id of this repository resolves inside the tree;
 *   4. Chinese documents: the list, because the submission is English-only and the
 *      owner has to decide about each one;
 *   5. the tree's own binary, when `--binary` names one: `--version`, the first run of a
 *      program, and one deliberate error -- three outputs scanned for the same words and
 *      for build paths, with the position of every hit printed.
 *
 * Exit code 0 only when 1, 2, 3 and (when asked) 5 are zero. The Chinese list never
 * decides the exit.
 */
import { spawnSync } from '../../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import path from 'node:path'
import { tempDir } from '../../../scripts/lib/temp-dir.mjs'
import { tempDirExitProbe } from '../../../scripts/lib/temp-dir-probe.mjs'
import { BUILD_PATH_PATTERNS, IDENTITY_TOKENS, LABEL_PATTERNS, SCRUB_PATTERNS } from './anon.mjs'

if (process.argv.includes('--self-test')) {
    const probe = tempDirExitProbe({ fail: 'throw' })
    const ok = probe.status === 1 && probe.removed
    console.log(`anon check self-test: a failing child removes its temporary directory: ${ok}`)
    process.exit(ok ? 0 : 1)
}

// The generator's own table, one entry per word it replaces: a hit here is a word that should
// have been replaced and was not. The label families are checked the same way, because a code
// such as `E8-A` is replaced by a rule and not by a word.
const BANNED = [
    ...IDENTITY_TOKENS.map(({ from, to, why }) => [`${why} (${from} -> ${to})`, new RegExp(escape(from))]),
    ...LABEL_PATTERNS.map(({ source, flags, why }) => [`label (${why})`, new RegExp(source, flags)]),
]
const PATHS = SCRUB_PATTERNS.map(({ source, flags, why }) => [`${why}`, new RegExp(source, flags)])

// A second opinion on what the generator removes in the prose trees and would not rewrite in a
// sentence: a role name or a references to the private ledger. The generator is still the source
// for every identity word above.
const EXTRA = [
    ['private ledger path', /\binternal\//],
    ['role name', /(?:决策者|协调者|协调员|负责人|决策组|决者|代理)\b/],
]

const SECRETS = [
    ['private key block', /-----BEGIN (?:RSA |EC |OPENSSH |PGP )?PRIVATE KEY-----/],
    ['aws access key', /\bAKIA[0-9A-Z]{16}\b/],
    ['github token', /\bgh[pousr]_[A-Za-z0-9]{20,}\b/],
    ['slack token', /\bxox[abprs]-[A-Za-z0-9-]{10,}\b/],
    ['bearer literal', /\bBearer\s+[A-Za-z0-9._-]{24,}\b/],
]

const TEXT_EXT = new Set([
    '.md', '.txt', '.json', '.jsonl', '.toml', '.cml', '.lang', '.py', '.sh', '.ps1',
    '.mjs', '.js', '.ts', '.yml', '.yaml', '.cmake', '.cpp', '.h', '.c', '.hpp', '.in',
    '.cfg', '.ini', '.xml', '.rst', '.gitignore', '.gitattributes',
])

function escape(text) {
    return text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')
}

function walk(dir, out = []) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const p = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(p, out)
        else out.push(p)
    }
    return out
}

function scan(tree, table, skipThirdParty) {
    const hits = []
    for (const file of walk(tree)) {
        const rel = path.relative(tree, file).split(path.sep).join('/')
        const ext = path.extname(file).toLowerCase()
        if (!TEXT_EXT.has(ext) && !['.gitignore', '.gitattributes', 'Makefile', 'CMakeLists.txt'].includes(path.basename(file))) continue
        const st = fs.statSync(file)
        if (st.size > 4 * 1024 * 1024) continue
        const buf = fs.readFileSync(file)
        if (buf.includes(0)) continue
        if (skipThirdParty && rel.startsWith('third_party/')) continue
        const text = buf.toString('utf8')
        for (const [label, re] of table) {
            if (label === 'private ledger path' && !(rel.startsWith('docs/') || rel.startsWith('docsgen/'))) continue
            const g = new RegExp(re.source, re.flags.includes('g') ? re.flags : re.flags + 'g')
            const found = text.match(g)
            if (found) hits.push({ file: rel, label, count: found.length, sample: found[0].slice(0, 60) })
        }
    }
    return hits
}

// One output's hits, with where they are: a report that only says "cleaned" cannot be checked.
function scanOutput(what, text, table) {
    const hits = []
    const lines = text.split(/\r?\n/)
    for (let i = 0; i < lines.length; i++) {
        for (const [label, re] of table) {
            const g = new RegExp(re.source, re.flags.includes('g') ? re.flags : re.flags + 'g')
            for (const m of lines[i].matchAll(g)) {
                hits.push({ output: what, line: i + 1, column: (m.index || 0) + 1, label, word: m[0].slice(0, 80), text: lines[i].trim().slice(0, 140) })
            }
        }
    }
    return hits
}

function knownIds(repo) {
    const r = spawnSync('git', ['rev-list', '--all', '--max-count=4000'], { cwd: repo, encoding: 'utf8' })
    if (r.status !== 0) return new Set()
    const ids = new Set()
    for (const full of (r.stdout || '').split('\n')) {
        if (!full) continue
        ids.add(full)
        ids.add(full.slice(0, 12))
        ids.add(full.slice(0, 8))
        ids.add(full.slice(0, 7))
    }
    return ids
}

function isChineseDocument(file) {
    const ext = path.extname(file).toLowerCase()
    if (!TEXT_EXT.has(ext) && !['.md', '.txt'].includes(ext)) return false
    const st = fs.statSync(file)
    if (st.size > 2 * 1024 * 1024) return false
    const buf = fs.readFileSync(file)
    if (buf.includes(0)) return false
    const cjk = buf.toString('utf8').match(/[\u4e00-\u9fff]/g)
    return cjk !== null && cjk.length >= 30
}

function parseArgs(argv) {
    const args = { tree: '', binary: '', program: '' }
    for (let i = 0; i < argv.length; i++) {
        if (argv[i] === '--binary') args.binary = argv[++i]
        else if (argv[i] === '--program') args.program = argv[++i]
        else if (!args.tree) args.tree = argv[i]
        else throw new Error(`check: unknown argument ${argv[i]}`)
    }
    return args
}

const args = parseArgs(process.argv.slice(2))
const tree = args.tree ? path.resolve(args.tree) : args.tree
if (!tree || !fs.existsSync(tree)) {
    console.error('usage: node internal/tools/anon/check.mjs <tree> [--binary <path>] [--program <file.lang>]')
    process.exit(2)
}
const repo = path.resolve(import.meta.dirname, '..', '..', '..')

let failed = false

console.log('== 1. banned words ==')
console.log(`  word list: ${BANNED.length} token(s) from internal/tools/anon/anon.mjs, ${PATHS.length} path pattern(s), ${EXTRA.length} local`)
// `third_party/` keeps other projects' words: a hit there is not our identity leaving the tree.
const banned = scan(tree, [...BANNED, ...PATHS, ...EXTRA], true)
if (banned.length === 0) console.log('  0 hit(s)')
else {
    failed = true
    for (const h of banned.slice(0, 40)) console.log(`  ${h.count}  ${h.label}  ${h.file}  (${h.sample})`)
    if (banned.length > 40) console.log(`  ... ${banned.length - 40} more file(s)`)
}

console.log('== 1b. third-party links ==')
// The package's own check greps every `github.com/` link, and the paper keeps the third-party
// references so a reader can check the artefact. The generator writes each one into a sidecar
// beside the tree; this says which of the hits that sidecar already answers, so a red here is
// never silent and never mistaken for a leak of our own repository.
const linkFile = `${tree}.anon-known-hits.json`
const linkKnown = fs.existsSync(linkFile) ? (JSON.parse(fs.readFileSync(linkFile, 'utf8')).hits || []) : null
const own = ['rewritten repository name', /github\.com\/lang\/lang\b/i]
const linkHits = scan(tree, [['third-party repository link', /https?:\/\/[^\s)"'<>`]*github\.com\/(?!lang\/lang\b)[^\s)"'<>`]*/gi]], true)
const ownHits = scan(tree, [own], true).reduce((n, h) => n + h.count, 0)
if (ownHits > 0) console.log(`  ${ownHits} link(s) to the rewritten repository name (ours, not a citation)`)
if (linkKnown === null) {
    console.log(`  no sidecar at ${linkFile}: ${linkHits.reduce((n, h) => n + h.count, 0)} link hit(s), none registered`)
    if (linkHits.length > 0) failed = true
} else {
    let unregistered = 0
    for (const h of linkHits) {
        const rows = linkKnown.filter((k) => k.file === h.file)
        if (rows.length === 0) { unregistered += h.count; console.log(`  UNREGISTERED  ${h.count}  ${h.file}  (${h.sample})`) }
    }
    const total = linkHits.reduce((n, h) => n + h.count, 0)
    if (unregistered === 0) console.log(`  ${total} hit(s) over ${linkHits.length} file(s), every one listed in ${path.basename(linkFile)}`)
    else { failed = true; console.log(`  ${unregistered} hit(s) not listed in ${path.basename(linkFile)}`) }
}

console.log('== 2. secrets (second, independent scan) ==')
const secrets = scan(tree, SECRETS)
if (secrets.length === 0) console.log('  0 hit(s)')
else {
    failed = true
    for (const h of secrets.slice(0, 40)) console.log(`  ${h.count}  ${h.label}  ${h.file}  (${h.sample})`)
}

console.log('== 3. commit ids ==')
const ids = knownIds(repo)
let idHits = 0
for (const file of walk(tree)) {
    const ext = path.extname(file).toLowerCase()
    if (!TEXT_EXT.has(ext)) continue
    const st = fs.statSync(file)
    if (st.size > 4 * 1024 * 1024) continue
    const buf = fs.readFileSync(file)
    if (buf.includes(0)) continue
    const rel = path.relative(tree, file).split(path.sep).join('/')
    for (const m of buf.toString('utf8').matchAll(/\b[0-9a-f]{7,40}\b/g)) {
        if (ids.has(m[0])) {
            idHits += 1
            if (idHits <= 20) console.log(`  id  ${m[0]}  ${rel}`)
        }
    }
}
if (idHits === 0) console.log('  0 hit(s)')
else failed = true

console.log('== 4. Chinese documents ==')
const chinese = walk(tree).filter(isChineseDocument).map((f) => path.relative(tree, f).split(path.sep).join('/')).sort()
if (chinese.length === 0) console.log('  none')
else {
    for (const f of chinese) console.log(`  ${f}`)
    failed = true
}
// The paper's check fails on any non-ASCII byte. The project's own documents are Chinese on
// purpose and are not shipped with the package, so the generator writes what is left of the bytes
// outside ASCII and what class each file is; a source string in that list is still a red, because
// it is a message the program prints.
const naFile = `${tree}.anon-nonascii.json`
if (fs.existsSync(naFile)) {
    const na = JSON.parse(fs.readFileSync(naFile, 'utf8'))
    console.log(`  non-ASCII accounting (${path.basename(naFile)}): ${na.internal_documents.length} internal document(s) -- the project's own, not shipped with the package; ${na.other_text.length} other text file(s) -- messages and data, reported and not rewritten`)
}

console.log('== 4b. internal numbers and labels ==')
// The project's backlog numbers and the drafts' experiment and check codes: a placeholder that
// survived (`TASK-000`) is as much a leak of the process as a real number. Program output labels
// that a script defines (`COMMIT-A`, `COMMIT-B`) are names, not numbers, and are not counted.
const internalCodes = [
    ['task number', /\bTASK-\d+\b/g],
    ['bare experiment label', /\bE(?:10|[1-9])\b/g],
    ['bare check label', /\bN[1-5]\b/g],
    ['internal label', /\bH\d{2,4}\b/g],
]
// A task number is a leak wherever it stands. A bare `E9` or `N3` is a label only in the paper's
// benchmarks and in prose; in code and tests the same letters name a rule or an identifier
// (`N1` to `N5` are the namespace rules of the language), so there they are listed, not failed.
const labelPlace = (h) => h.label === 'task number' || h.file.startsWith('benchmarks/') || h.file.endsWith('.md')
const allCodeHits = scan(tree, internalCodes, true)
const codeHits = allCodeHits.filter(labelPlace)
const elsewhere = allCodeHits.filter((h) => !labelPlace(h))
if (elsewhere.length > 0) console.log(`  (not counted: ${elsewhere.reduce((n, h) => n + h.count, 0)} bare label(s) in code and tests, ${elsewhere.length} file(s) -- names, not the drafts' codes)`)
const codeCount = codeHits.reduce((n, h) => n + h.count, 0)
if (codeCount === 0) console.log('  0 hit(s)')
else {
    for (const h of codeHits.slice(0, 40)) console.log(`  ${h.file}: ${h.label} x${h.count} (${h.sample})`)
    if (codeHits.length > 40) console.log(`  ... and ${codeHits.length - 40} more file(s)`)
    console.log(`  ${codeCount} hit(s) in ${codeHits.length} file(s)`)
    failed = true
}

if (args.binary) {
    console.log('== 5. what the tree\'s binary prints ==')
    const binary = path.resolve(args.binary)
    if (!fs.existsSync(binary)) {
        console.log(`  no binary at ${binary}`)
        failed = true
    } else {
        let program = args.program ? path.resolve(args.program) : ''
        if (!program) {
            const candidates = walk(tree)
                .filter((f) => f.endsWith('.lang'))
                .map((f) => ({ f, size: fs.statSync(f).size }))
                .sort((a, b) => a.size - b.size)
            program = candidates.length ? candidates[0].f : ''
        }
        const scratch = tempDir('anon-scan-')
        const broken = path.join(scratch, 'broken.lang')
        fs.writeFileSync(broken, 'func main() {\n    let x = \n}\n', 'utf8')
        const cases = [
            ['--version', [binary, '--version']],
            ['first run', program ? [binary, program, 'std::fvm'] : [binary, '--version']],
            ['one error', [binary, broken, 'std::fvm']],
        ]
        const table = [...BANNED, ...PATHS, ...BUILD_PATH_PATTERNS.map(({ source, flags, why }) => [why, new RegExp(source, flags)])]
        // The version string is built by the machine, not written in the tree: `BUILD_FOOTPRINT`
        // is `scripts/common.js`'s `key.slice(0,12) + '_' + gitVersion`, and `gitVersion` comes
        // from the build host's bare repository ref. A tree whose own sources are clean still
        // prints `_archive/bare_integration_<date>_<time>_g<sha>` unless the build is told
        // otherwise, so the gate looks for that shape in what the binary says.
        table.push(['build footprint in the version string', /_archive\/|bare_integration|_g[0-9a-f]{7,40}\b/])
        // A diagnostic names the file the user passed, and that path is the user's, not the
        // build's; the paths this run itself created are masked, and the report says so.
        const mask = (text) => text.split(scratch).join('<scratch>').split(broken).join('<broken>')
            .split(program).join('<program>')
        let printed = 0
        for (const [what, command] of cases) {
            const r = spawnSync(command[0], command.slice(1), { encoding: 'utf8', timeout: 300000 })
            const text = mask(`${r.stdout || ''}${r.stderr || ''}`)
            const hits = scanOutput(what, text, table)
            console.log(`  ${what}: exit ${r.status}, ${text.length} B of output, ${hits.length} hit(s)`)
            for (const h of hits) {
                printed += 1
                failed = true
                if (printed <= 40) console.log(`    ${h.label} @ ${h.output} line ${h.line} col ${h.column}: ${h.word}`)
            }
            if (hits.length === 0) {
                const first = text.trim().split(/\r?\n/).slice(0, 3).join(' | ')
                console.log(`    output: ${first.slice(0, 200)}`)
            }
        }
        fs.rmSync(scratch, { recursive: true, force: true })
    }
}

process.exit(failed ? 1 : 0)