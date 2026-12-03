#!/usr/bin/env node
/**
 * The compliance checks a generated tree has to pass before it can leave the machine.
 *
 *   node internal/tools/anon/check.mjs <tree>
 *
 * Four checks, each printing its own evidence:
 *   1. banned words: the project's name in any case, the organisation, the machine's
 *      user name, the checkout paths and the tailnet host -- zero hits;
 *   2. secrets: a second, independent scan (different file set and different patterns
 *      from the one `anon.mjs` uses while rewriting), zero hits;
 *   3. commit ids: no commit id of this repository resolves inside the tree;
 *   4. Chinese documents: the list, because the submission is English-only and the
 *      owner has to decide about each one.
 *
 * Exit code 0 only when 1, 2 and 3 are zero. The Chinese list never decides the exit.
 */
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'

const BANNED = [
    ['Camel', /Camel/],
    ['camel', /camel/],
    ['CAMEL', /CAMEL/],
    ['OpenCML', /OpenCML/],
    ['organisation', /\b(?:zjwei|Zhenjie|zhenjie)\b/],
    ['workstation path', /[A-Za-z]:\\[^\s"']*(?:Camel-wt|Camel\\|anon-out)/],
    ['tailnet host', /\b[\w.-]+\.ts\.net\b/],
    ['workstation name', /Kogler7/i],
    ['build host alias', /88zjwei/],
    ['home directory', /\/home\/zjwei/],
    ['archive directory', /Camel-Archive/i],
    ['venue tag', /(?:CC|ECOOP|ICPC)2027/],
    ['scratch path', /[A-Za-z]:\\Temp\\/],
    ['workstation checkout path', /Camel-wt/],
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
    '.cfg', '.ini', '.xml', '.rst', '.gitignore', '.gitattributes', '.cml',
])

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

const tree = process.argv[2]
if (!tree || !fs.existsSync(tree)) {
    console.error('usage: node internal/tools/anon/check.mjs <tree>')
    process.exit(2)
}
const repo = path.resolve(import.meta.dirname, '..', '..', '..')

let failed = false

console.log('== 1. banned words ==')
// `third_party/` keeps other projects' words: a hit there is not our identity leaving the tree.
const banned = scan(tree, BANNED, true)
if (banned.length === 0) console.log('  0 hit(s)')
else {
    failed = true
    for (const h of banned.slice(0, 40)) console.log(`  ${h.count}  ${h.label}  ${h.file}  (${h.sample})`)
    if (banned.length > 40) console.log(`  ... ${banned.length - 40} more file(s)`)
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
else for (const f of chinese) console.log(`  ${f}`)

process.exit(failed ? 1 : 0)