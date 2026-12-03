#!/usr/bin/env node
/**
 * Assemble an anonymised, history-free source tree of this repository for the paper's
 * artefact submission.
 *
 *   node internal/tools/anon/anon.mjs <commit> [--out <dir>] [--force]
 *
 * What it does, in order:
 *   1. `git archive <commit>` into <out>, so no `.git` and no history travel at all.
 *   2. Drops the paths that are ours alone: `internal/`, `agents/`, `AGENTS.md`, and
 *      `.github/` (its workflows and templates name the organisation).
 *   3. Replaces the identity of the project and of the machine it was built on (the
 *      table below), rewrites the copyright/SPDX headers, and renames `*.cml` to
 *      `*.lang`.
 *   4. Replaces every commit id that survived in the text with the null id.
 *   5. Writes a manifest of `sha256  path` outside the tree, so two runs of the same
 *      commit can be compared without a timestamp in either.
 *
 * The third-party tree keeps its own licences and authors: the replacement table never
 * touches `third_party/`.
 *
 * Nothing here is uploaded: the output lands under `<out-dir>\` (or `--out`),
 * outside any checkout, and this script has no network code at all.
 */
import { spawnSync } from 'node:child_process'
import { createHash } from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'

const REPO = path.resolve(import.meta.dirname, '..', '..', '..')
const DEFAULT_OUT_ROOT = 'D:\\Temp\\anon-out'

// The paper calls the language Lang. Longer names first, so `OpenCML` is not eaten by a
// shorter rule and `CAMEL_` never becomes `LANG_` twice.
const REPLACEMENTS = [
    ['OpenCML', 'Orgle'],
    ['opencml', 'orgle'],
    ['OPENCML', 'ORGLE'],
    ['CAMEL_', 'LANG_'],
    ['CAMEL', 'LANG'],
    ['Camel', 'Lang'],
    ['camel', 'lang'],
    ['.cml', '.lang'],
]

// Identity, paths and hosts. Each entry is [regex, replacement, why].
const SCRUBS = [
    [/zhenjie\s+zhu/gi, 'The Authors', 'author name'],
    [/\bZhenjie\b/g, 'The Authors', 'author name'],
    [/\bzjwei\b/g, 'user', 'machine user name'],
    [/zjwei/gi, 'user', 'machine user name'],
    [/CAMEL_HOME/g, 'LANG_HOME', 'environment variable of the install'],
    [/([A-Za-z]:\\[^\s"']*?)\\Camel[-]wt\\[^\s"']*/g, '$1\\lang-src', 'workstation checkout path'],
    [/([A-Za-z]:\\[^\s"']*?)\\Camel\\[^\s"']*/g, '$1\\lang-src', 'main checkout path'],
    [/\/home\/zjwei\/[^\s"']*/g, '/home/user/lang-src', 'build host path'],
    [/\b[\w.-]+\.ts\.net\b/gi, 'host.example.invalid', 'tailnet host'],
    [/github\.com\/OpenCML\/Camel/gi, 'github.com/orgle/lang', 'repository URL'],
    [/github\.com\/[A-Za-z0-9_.-]+\/(?:Camel|camel)/g, 'github.com/orgle/lang', 'repository URL'],
    [/pypi\.org\/project\/camel/gi, 'pypi.org/project/lang', 'package URL'],
    [/\bcamel-lanes\b/g, 'lang-lanes', 'container name'],
    [/Kogler7/gi, 'workstation', 'workstation name'],
    [/88z[j]wei/g, 'build-host', 'build host alias'],
    [/Camel-Archive/gi, 'lang-archive', 'archive directory'],
    [/ECOOP2027/gi, 'venue', 'venue tag'],
    [/ICPC2027/gi, 'venue', 'venue tag'],
    [/CC2027/gi, 'venue', 'venue tag'],
    [/([A-Za-z]:\\[^\s"']*?)\\Camel[-]wt\\[^\s"']*/g, '$1\\lang-src', 'workstation checkout path'],
    [/([A-Za-z]:\\[^\s"']*?)\\Camel[-]wt\b/g, '$1\\lang-src', 'workstation checkout path'],
    [/[A-Za-z]:\\Temp\\[^\s"']*/g, 'tmp\\', 'scratch path'],
]

const DROP_DIRS = ['internal', 'agents', '.github', 'promo', 'showcase']

// The paper's own evaluations. Everything else under `benchmarks/` is development
// material for lanes that never reached the paper; the run prints what it left out so
// the list can be corrected without editing this table twice.
const KEEP_BENCHMARKS = ['cc', 'rq1', 'rq2', 'rq3', 'classic', 'parallel', 'pipeline', 'mechanism', 'common']
const DROP_FILES = ['AGENTS.md']

const TEXT_LIMIT = 4 * 1024 * 1024

function git(args, opts = {}) {
    const r = spawnSync('git', args, { cwd: REPO, encoding: 'utf8', ...opts })
    if (r.status !== 0) throw new Error(`git ${args.join(' ')}: ${r.stderr || r.status}`)
    return (r.stdout || '').trim()
}

function walk(dir, out = []) {
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
        const p = path.join(dir, entry.name)
        if (entry.isDirectory()) walk(p, out)
        else out.push(p)
    }
    return out
}

function isText(file) {
    const st = fs.statSync(file)
    if (st.size > TEXT_LIMIT) return false
    const buf = fs.readFileSync(file)
    for (let i = 0; i < Math.min(buf.length, 8192); i += 1) if (buf[i] === 0) return false
    return true
}

function rewriteHeaders(text) {
    // Copyright lines and SPDX headers: the licence stays, the holder becomes the project.
    return text
        .replace(/^(\s*[#/*]+.*?SPDX-FileCopyrightText:\s*).*$/gm, '$1Lang contributors')
        .replace(/^(.*?Copyright\s*(?:\(c\))?\s*\d{4})\s*,?\s*.*?(?:All rights reserved\.?)?$/gim, '$1 Lang contributors')
        .replace(/SPDX-License-Identifier:\s*([A-Za-z0-9.+-]+)/g, 'SPDX-License-Identifier: $1')
}

function anonymiseTree(out, commit) {
    const counts = new Map()
    const touched = []
    for (const file of walk(out)) {
        if (!isText(file)) continue
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (rel.startsWith('third_party/')) continue // its authors and licences stay
        let text = fs.readFileSync(file, 'utf8')
        const before = text
        text = rewriteHeaders(text)
        for (const [from, to] of REPLACEMENTS) {
            const n = text.split(from).length - 1
            if (n > 0) {
                counts.set(`${from} -> ${to}`, (counts.get(`${from} -> ${to}`) || 0) + n)
                text = text.split(from).join(to)
            }
        }
        if (rel.startsWith('docs/') || rel.startsWith('docsgen/')) {
            // The prose trees cite the project's own notes and name the people who keep them.
            // Neither is part of a public copy: a path becomes a plain `notes/` reference and a
            // role becomes the maintainers.
            const beforeProse = text
            text = text.replace(/\binternal\//g, 'notes/')
            text = text.replace(/(?:决策者|协调者|协调员|负责人|决策组)/g, '维护者')
            if (text !== beforeProse) counts.set('scrub: private path and role in the prose trees', (counts.get('scrub: private path and role in the prose trees') || 0) + 1)
        }
        for (const [re, to, why] of SCRUBS) {
            const hits = text.match(new RegExp(re.source, re.flags.includes('g') ? re.flags : re.flags + 'g'))
            if (hits) {
                counts.set(`scrub: ${why}`, (counts.get(`scrub: ${why}`) || 0) + hits.length)
                text = text.replace(re, to)
            }
        }
        if (text !== before) {
            fs.writeFileSync(file, text)
            touched.push(rel)
        }
    }
    return { counts, touched, commit }
}

/** Every commit id that survived in the text becomes the null id. */
function scrubCommitIds(out, known) {
    let hits = 0
    const ID = /\b[0-9a-f]{7,40}\b/g
    for (const file of walk(out)) {
        if (!isText(file)) continue
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (rel.startsWith('third_party/')) continue
        const text = fs.readFileSync(file, 'utf8')
        const replaced = text.replace(ID, (m) => {
            const full = m.length === 40 ? m : known.get(m)
            if (!full) return m
            hits += 1
            return '0'.repeat(m.length)
        })
        if (replaced !== text) fs.writeFileSync(file, replaced)
    }
    return hits
}

const NAME_TOKENS = [
    ['OpenCML', 'Orgle'],
    ['opencml', 'orgle'],
    ['OPENCML', 'ORGLE'],
    ['Camel', 'Lang'],
    ['camel', 'lang'],
    ['CAMEL', 'LANG'],
]

/** Directory and file names carry the name too: `camel-lanes`, `camel_ast.cpp` and the rest. */
function renamePaths(out) {
    let n = 0
    const all = walk(out).sort((a, b) => b.length - a.length)
    for (const file of all) {
        let name = path.basename(file)
        let renamed = name
        for (const [from, to] of NAME_TOKENS) renamed = renamed.split(from).join(to)
        if (renamed !== name) {
            fs.renameSync(file, path.join(path.dirname(file), renamed))
            n += 1
        }
    }
    const dirs = []
    const collect = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            const p = path.join(dir, entry.name)
            if (entry.isDirectory()) {
                collect(p)
                dirs.push(p)
            }
        }
    }
    collect(out)
    for (const dir of dirs.sort((a, b) => b.length - a.length)) {
        let name = path.basename(dir)
        let renamed = name
        for (const [from, to] of NAME_TOKENS) renamed = renamed.split(from).join(to)
        if (renamed !== name && fs.existsSync(dir)) {
            fs.renameSync(dir, path.join(path.dirname(dir), renamed))
            n += 1
        }
    }
    return n
}

function renameExtensions(out) {
    let n = 0
    for (const file of walk(out)) {
        if (file.endsWith('.cml')) {
            fs.renameSync(file, file.slice(0, -4) + '.lang')
            n += 1
        }
    }
    return n
}

function manifest(out) {
    const rows = []
    for (const file of walk(out).sort()) {
        const rel = path.relative(out, file).split(path.sep).join('/')
        const hash = createHash('sha256').update(fs.readFileSync(file)).digest('hex')
        rows.push(`${hash}  ${rel}`)
    }
    return rows.join('\n') + '\n'
}

function knownShortIds(commit) {
    // A short id is a commit id only if git can resolve it; that keeps the scrub from
    // rewriting ordinary hex constants in the sources.
    const map = new Map()
    const ids = git(['rev-list', '--all', '--max-count=4000']).split('\n')
    for (const full of ids) {
        if (!full) continue
        map.set(full.slice(0, 12), full)
        map.set(full.slice(0, 8), full)
        map.set(full.slice(0, 7), full)
    }
    map.set(commit.slice(0, 12), commit)
    return map
}

function main() {
    const argv = process.argv.slice(2)
    const commitArg = argv.find((a) => !a.startsWith('--'))
    if (!commitArg) {
        console.error('usage: node internal/tools/anon/anon.mjs <commit> [--out <dir>] [--force]')
        process.exit(2)
    }
    const commit = git(['rev-parse', '--verify', `${commitArg}^{commit}`])
    const outIdx = argv.indexOf('--out')
    const root = outIdx >= 0 ? argv[outIdx + 1] : DEFAULT_OUT_ROOT
    const out = path.join(root, commit.slice(0, 12))
    if (fs.existsSync(out)) {
        if (!argv.includes('--force')) {
            console.error(`refusing to overwrite ${out}; pass --force`)
            process.exit(1)
        }
        fs.rmSync(out, { recursive: true, force: true })
    }
    fs.mkdirSync(out, { recursive: true })

    const tar = path.join(root, `.${commit.slice(0, 12)}.tar`)
    git(['archive', '--format=tar', '-o', tar, commit])
    const x = spawnSync('tar', ['-xf', tar, '-C', out], { encoding: 'utf8' })
    if (x.status !== 0) throw new Error(`tar: ${x.stderr}`)
    fs.rmSync(tar, { force: true })

    const dropped = []
    for (const dir of DROP_DIRS) {
        const p = path.join(out, dir)
        if (fs.existsSync(p)) {
            dropped.push(dir + '/')
            fs.rmSync(p, { recursive: true, force: true })
        }
    }
    const benchRoot = path.join(out, 'benchmarks')
    if (fs.existsSync(benchRoot)) {
        for (const entry of fs.readdirSync(benchRoot, { withFileTypes: true })) {
            if (entry.isDirectory() && !KEEP_BENCHMARKS.includes(entry.name)) {
                dropped.push(`benchmarks/${entry.name}/`)
                fs.rmSync(path.join(benchRoot, entry.name), { recursive: true, force: true })
            }
        }
    }
    for (const file of DROP_FILES) {
        const p = path.join(out, file)
        if (fs.existsSync(p)) {
            dropped.push(file)
            fs.rmSync(p, { force: true })
        }
    }

    const { counts } = anonymiseTree(out, commit)
    const commitHits = scrubCommitIds(out, knownShortIds(commit))
    const renames = renameExtensions(out)
    const pathRenames = renamePaths(out)

    const file = `${out}.manifest.txt`
    fs.writeFileSync(file, manifest(out))

    console.log(`tree        = ${out}`)
    console.log(`commit      = ${commit} (no .git, no history)`)
    console.log(`dropped     = ${dropped.join(', ') || '(nothing)'}`)
    console.log(`renamed     = ${renames} file(s) .cml -> .lang`)
    console.log(`paths       = ${pathRenames} name(s) carrying the old project name renamed`)
    console.log(`commit ids  = ${commitHits} occurrence(s) replaced with the null id`)
    console.log(`manifest    = ${file}`)
    console.log('replacements:')
    for (const [what, n] of [...counts].sort()) console.log(`  ${what}: ${n}`)
}

main()