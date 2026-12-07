#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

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
 *   4. Replaces every commit id of this repository that survived in the text with the null id; a
 *      commit id of another repository (a peer's or a benchmark suite's pin) is public and stays.
 *   5. Writes a manifest of `sha256  path` outside the tree, so two runs of the same
 *      commit can be compared without a timestamp in either.
 *
 * The third-party tree keeps its own licences and authors: the replacement table never
 * touches `third_party/`.
 *
 * Nothing here is uploaded: the output lands under `<out-dir>\` (or `--out`),
 * outside any checkout, and this script has no network code at all.
 */
import { spawnSync } from '../../../scripts/lib/child-process.mjs'
import { createHash } from 'node:crypto'
import fs from 'node:fs'
import path from 'node:path'

const REPO = path.resolve(import.meta.dirname, '..', '..', '..')
const DEFAULT_OUT_ROOT = 'D:\\Temp\\anon-out'

// The paper calls the language Lang. Longer names first, so `OpenCML` is not eaten by a
// shorter rule and `CAMEL_` never becomes `LANG_` twice. The third element names the kind of
// identity a rule carries; `check.mjs` reads this table rather than keeping a second copy, so
// there is one word list and it is this one.
const REPLACEMENTS = [
    ['.opencmlrc', '.langrc', 'config file name'],
    ['opencmlrc', 'langrc', 'config file name'],
    // The paper's own filter (`scrub.pl`) calls the organisation Lang as well: one name for the
    // project and for the organisation that keeps it.
    ['OpenCML', 'Lang', 'organisation'],
    ['opencml', 'lang', 'organisation'],
    ['OPENCML', 'LANG', 'organisation'],
    ['CAMEL_', 'LANG_', 'prefix'],
    ['CAMEL', 'LANG', 'project name'],
    ['Camel', 'Lang', 'project name'],
    ['camel', 'lang', 'project name'],
    ['.cml', '.lang', 'source extension'],
    ['CML', 'LANG_SRC', 'source-tree shorthand'],
    ['cml_', 'lang_src_', 'source-tree shorthand'],
    ['cml', 'lang_src', 'source-tree shorthand'],
    ['OpenCmlRc', 'LangRc', 'config identifier'],
    ['openCmlRc', 'langRc', 'config identifier'],
    ['workstation', 'reference machine', 'machine wording'],
    ['Workstation', 'Reference machine', 'machine wording'],
    ['build host', 'reference machine', 'machine wording'],
    ['Build host', 'Reference machine', 'machine wording'],
    ['build machine', 'reference machine', 'machine wording'],
    ['shared build machine', 'shared machine', 'machine wording'],
    // The paper's filter names the reader wherever the notes named the person who owns them.
    ['owner-directed reframing', 'reframing', 'process note'],
    ["owner's provisional rulings", 'provisional rulings', 'process note'],
    ['owner-directed', 'directed', 'process note'],
    ["only with the owner's approval", 'only with approval', 'process note'],
    ['for the owner', 'for the reader', 'process note'],
    ['CLASSIFIER-RULES.md', 'the rules document', 'internal document name'],
    ['CLASSIFIER-RULES', 'the rules document', 'internal document name'],
    ['decision-maker', 'maintainer', 'role name'],
    ['coordinator', 'maintainer', 'role name'],
    ['prelim-not-quiet', 'not_quiet_machine', 'internal label'],
    ['preliminary_not_quiet', 'not_quiet_machine', 'internal label'],
    ['MLSys 2027', 'venue', 'venue tag'],
    ['paper S5.', 'the paper', 'internal section label'],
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
    [/\/home\/zjwei\/[^\s"']*/g, '/path/to/source', 'build host path'],
    [/\b[\w.-]+\.ts\.net\b/gi, 'host.example.invalid', 'tailnet host'],
    [/github\.com\/OpenCML\/Camel/gi, 'github.com/lang/lang', 'repository URL'],
    [/github\.com\/[A-Za-z0-9_.-]+\/(?:Camel|camel)/g, 'github.com/lang/lang', 'repository URL'],
    [/pypi\.org\/project\/camel/gi, 'pypi.org/project/lang', 'package URL'],
    [/\bcamel-lanes\b/g, 'lang-containers', 'container name'],
    [/\blang-lanes\b/g, 'lang-containers', 'container name'],
    [/\blanes\b/g, 'roles', 'internal wording'],
    [/\blane\b/g, 'role', 'internal wording'],
    [/lane\//g, 'branch/', 'internal wording'],
    [/\bdocker\b/gi, 'container', 'tool wording'],
    [/\/work\/[^\s"'`]*/g, '/path/to/source', 'build host path'],
    [/; new after [0-9a-f]{9}\b/g, '', 'commit marker'],
    [/\bdesign principles \d+(?:\.\d+)*/g, 'the language design', 'internal document reference'],
    [/\(docs\/design-principles\.cn\.md section \d+\)/g, '(the language design)', 'internal document reference'],
    // The paper's own filter replaces the author's names where they stand.
    [/\bstuart\b/gi, 'the authors', 'author name'],
    [/\bkogler\b/gi, 'the authors', 'author name'],
    [/\btangshan\b/gi, 'the authors', 'author name'],
    [/\bf1370\b/gi, 'the authors', 'machine name'],
    [/\bwzj\b/gi, 'user', 'machine user name'],
    [/\bfsh-dev\b/gi, 'main-dev', 'branch name'],
    [/\bgmail\b/gi, 'mail', 'mail provider'],
    [/Kogler7/gi, 'reference machine', 'workstation name'],
    [/88z[j]wei/g, 'build-host', 'build host alias'],
    [/Camel-Archive/gi, 'lang-archive', 'archive directory'],
    [/ECOOP2027/gi, 'venue', 'venue tag'],
    [/ICPC2027/gi, 'venue', 'venue tag'],
    [/CC2027/gi, 'venue', 'venue tag'],
    [/([A-Za-z]:\\[^\s"']*?)\\Camel[-]wt\\[^\s"']*/g, '$1\\lang-src', 'workstation checkout path'],
    [/([A-Za-z]:\\[^\s"']*?)\\Camel[-]wt\b/g, '$1\\lang-src', 'workstation checkout path'],
    [/[A-Za-z]:\\Temp\\[^\s"']*/g, 'tmp\\', 'scratch path'],
    // Any remaining absolute path on any drive, `C:` through `Z:`: the old rule was written as
    // `[a-z]:\\` and so missed `<out-dir>` and `G:\`; the drive letter and everything above the
    // named directory are ours, the path below it is what the sentence needs.
    [/\b([A-Za-z]):\\([^\s"'<>|]*)/g, 'path\\$2', 'drive-letter path on any drive'],
    // Conversation links are as identifying as repository links: the session is the author's.
    [/https?:\/\/(?:claude\.ai|chatgpt\.com|chat\.openai\.com|gemini\.google\.com|aistudio\.google\.com|chat\.deepseek\.com|kimi\.moonshot\.cn)\/[^\s)"'<>]*/gi, 'https://example.invalid/conversation', 'conversation link'],
    // The project's own item numbers, which order the private backlog and mean nothing outside it.
    [/\b[A-Z]{1,3}-\d{3,4}-\d{1,3}\b/g, 'TASK-000', 'internal item number'],
]

const DROP_DIRS = ['internal', 'agents', '.github', 'promo', 'showcase', 'docsgen']

/**
 * What a package carries whatever the manifest says: the language itself and what builds it. The
 * build scripts are followed from the three entry points by their relative imports, so a script the
 * build does not reach is not carried.
 */
// ZEN and ABOUT are text the sources include (`#include "ZEN"` in the `this` module and the CLI).
const ALWAYS_KEEP = ['ZEN', 'ABOUT', 'src/', 'cmake/', 'third_party/', 'CMakeLists.txt', 'CMakePresets.json', 'conanfile.txt', 'package.json', 'package-lock.json', 'LICENSE']
const BUILD_ENTRIES = ['scripts/build.js', 'scripts/debug.js', 'scripts/profile.js']

/**
 * The paths the manifest carries, in the names of the anonymised tree: the kernel and its build
 * scripts, every file an entry lists, and the documents it does not drop. Sections that name what is
 * left out or still missing (`excluded`, `path_gaps`, ...) carry nothing. A manifest that is a plain
 * `include` list is read as that list. A path is kept only when it names something in the tree; a
 * directory is kept whole.
 */
function manifestPaths(manifest, out) {
    const named = []
    if (Array.isArray(manifest.include)) named.push(...manifest.include)
    for (const section of ['kernel', 'kernel_build_scripts']) for (const row of manifest[section] ?? []) named.push(row.path)
    for (const entry of manifest.entries ?? []) for (const file of entry.files ?? []) named.push(file.path)
    for (const doc of manifest.docs ?? []) if (doc.decision !== 'drop') named.push(doc.path)
    const found = new Set()
    const missing = []
    for (const v of named) {
        if (typeof v !== 'string') continue
        const given = v.replace(/\\/g, '/').replace(/^\.\//, '')
        if (!given || given.startsWith('/') || /^[A-Za-z]:/.test(given)) continue
        // A path is written either as the source tree names it or as the package names it; the
        // renames are applied to it here as they were to the tree, so either spelling finds the file.
        const p = [given, anonPath(given)].find((q) => fs.existsSync(path.join(out, q)))
        if (p === undefined) {
            missing.push(given)
            continue
        }
        found.add(fs.statSync(path.join(out, p)).isDirectory() && !p.endsWith('/') ? p + '/' : p)
    }
    manifestPaths.missing = [...new Set(missing)]
    return [...found]
}

/** The name the renames give a source path: the extension, the code names, the shorthand. */
function anonPath(p) {
    const trailing = p.endsWith('/')
    const parts = p.split('/').filter(Boolean)
    const renamed = parts.map((seg, i) => {
        const isFile = i === parts.length - 1 && !trailing
        let name = seg
        if (isFile) {
            if (name.endsWith('.cml')) name = name.slice(0, -4) + '.lang'
            name = codeNamed(name).text
            for (const [from, to] of NAME_TOKENS) name = name.split(from).join(to)
            const ext = path.extname(name)
            const stem = name.slice(0, name.length - ext.length)
            if (ext !== '.lang') name = (stem === 'cml' ? 'lang_src' : stem.startsWith('cml_') ? 'lang_src_' + stem.slice(4) : stem) + ext
        } else {
            const parent = i > 0 ? parts[i - 1] : ''
            name = seg === 'n2' ? 'vmap' : seg === 'cml' ? 'lang_src' : seg === 'e9' && parent === 'opt' ? 'reduced_programs' : codeNamed(seg).text.replace(/^cml_/, 'lang_src_').replace(/(^|_)cml(_|$)/g, '$1lang$2')
            for (const [from, to] of NAME_TOKENS) name = name.split(from).join(to)
        }
        return name
    })
    return renamed.join('/') + (trailing ? '/' : '')
}

/**
 * The scripts reached from the given ones by their static relative `require` and `import ... from`
 * paths. A dynamic `import()` is not followed: it is how a script loads what only some of its modes
 * need (the test runner, which a package does not carry).
 */
function buildScripts(out, starts = BUILD_ENTRIES) {
    const seen = new Set()
    const queue = [...starts]
    while (queue.length > 0) {
        const rel = queue.shift()
        if (seen.has(rel) || !fs.existsSync(path.join(out, rel))) continue
        seen.add(rel)
        const text = fs.readFileSync(path.join(out, rel), 'utf8')
        for (const m of text.matchAll(/(?:require\(\s*|from\s+)['"](\.{1,2}\/[^'"]+)['"]/g)) {
            let next = path.posix.normalize(path.posix.join(path.posix.dirname(rel), m[1]))
            if (!/\.(c|m)?js$/.test(next)) next += fs.existsSync(path.join(out, next + '.js')) ? '.js' : '.mjs'
            queue.push(next)
        }
        // A data file a script reads by name beside itself (`ort-release.json` read by
        // `ort-release.mjs`) is part of the script: kept when a file of that name sits in its directory.
        if (/\.(c|m)?js$/.test(rel)) {
            for (const m of text.matchAll(/['"]([\w.-]+\.(?:json|toml|tsv|txt))['"]/g)) {
                const beside = path.posix.join(path.posix.dirname(rel), m[1])
                if (!seen.has(beside) && fs.existsSync(path.join(out, beside))) seen.add(beside)
            }
        }
    }
    return [...seen]
}

/**
 * Keeps the language, its build, and what the manifest names; removes everything else, tests
 * included. Returns how many files went, for the summary.
 */
function keepOnlyManifest(out, manifest) {
    const named = manifestPaths(manifest, out)
    // A script the manifest carries brings the scripts it imports, as a build entry does.
    const scripts = named.filter((p) => /\.(c|m)?js$/.test(p))
    const keep = [...ALWAYS_KEEP, ...buildScripts(out, [...BUILD_ENTRIES, ...scripts]), ...named]
    const kept = (rel) => keep.some((k) => (k.endsWith('/') ? rel.startsWith(k) : rel === k))
    let removed = 0
    for (const file of walk(out)) {
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (!kept(rel)) {
            fs.rmSync(file, { force: true })
            removed += 1
        }
    }
    // Directories the removal emptied go too.
    const prune = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            if (entry.isDirectory()) prune(path.join(dir, entry.name))
        }
        if (dir !== out && fs.readdirSync(dir).length === 0) fs.rmdirSync(dir)
    }
    prune(out)
    return { removed, named: manifestPaths(manifest, out).length }
}

/**
 * Files that belong to the project's own working process rather than to the language: the item
 * table, the promotion and gate scripts and the tests of the tooling under `internal/` (which is
 * dropped, so those tests would test nothing). A Chinese document (`*.cn.md`) is an internal note
 * by its kind and leaves whole; its English counterpart, where there is one, stays.
 */
const DROP_FILE_PATTERNS = [
    /\.cn\.md$/,
    /^scripts\/(work|work\.test|promote|reports-index|layout-move|context-keywords|check-invariant-owner|check-doc-links)\.mjs$/,
    /^scripts\/hooks\//,
    /^test\/tools\/(oversight-[^/]*|owner-rules|pre-push-[^/]*|hook-checker-contract|work-check)\.test\.mjs$/,
    /^test\/plans\/feat\/tools\//,
    // the project's own gates and inventories
    /^scripts\/(check-e9-full|plan-inventory|check-process-traces(\.test)?)\.mjs$/,
    // performance, stress and probe plans are the project's regression watch, not the paper's claims
    // (the paper's plans are under test/plans/feat/ and test/plans/gpu/), and the tools only they run
    /^test\/plans\/(perf|stress)\//,
    /^test\/plans\/probe\/(?!onnx_model_run\.plan\.toml$)/,
    /^test\/tools\/(para-speedup|startup-cost|child-cpu|count-library-lines\.test|check-doc-pass-forms)\.mjs$/,
    /^test\/tools\/perfbaseline\//,
    /^benchmarks\/cc\/paper-data\/merge-sort-[^/]*\.ps1$/,
    /^scripts\/backlog-[^/]*\.mjs$/,
    /^test\/tools\/(diff-gate|module-cache-units)\//,
    /^test\/tools\/(host-tokens-[^/]*|promotion-record\.test\.mjs|run-tests-gate\.test\.mjs)$/,
    /^docs\/tutorial\/tools\/render-graphs\.mjs$/,
    /^test\/cases\/tools\//,
]

// A prose file whose lines are mostly Chinese is an internal document whatever its extension says.
const MOSTLY_CHINESE = 0.2
function mostlyChinese(text) {
    const heading = text.split('\n').find((l) => /^#\s/.test(l))
    if (heading && /[\u4e00-\u9fff]/.test(heading)) return true
    const lines = text.split('\n').filter((l) => l.trim() !== '')
    if (lines.length === 0) return false
    const cjk = lines.filter((l) => /[一-鿿]/.test(l)).length
    return cjk / lines.length > MOSTLY_CHINESE
}

/**
 * Internal numbers that survived the label table: a comment line that names one is a note about
 * the project's backlog and leaves whole, not as a placeholder. In prose the number alone goes.
 */
const INTERNAL_NUMBER = /\bTASK-\d+\b/
function dropInternalNumberLines(text) {
    let n = 0
    const out = []
    for (const line of text.split('\n')) {
        if (INTERNAL_NUMBER.test(line)) {
            const t = line.trim()
            if (/^(\/\/|\/\*|\*|#|--|<!--|;)/.test(t)) {
                n += 1
                continue
            }
            const cut = line.replace(/\s*[([]?\bTASK-\d+\b[)\]]?[,:;]?/g, '')
            if (cut !== line) n += 1
            out.push(cut)
            continue
        }
        out.push(line)
    }
    return { text: out.join('\n'), n }
}

// What is left of the Chinese after the documents and comments went: a quoted rule in a test's
// description, a label a measuring script prints. Each run of it becomes one placeholder in English,
// so the line still reads and still parses; a line that states what a test expects is left as it is
// and reported, because changing it changes the test.
const CJK_RUN = /[\u3000-\u303f\u4e00-\u9fff\uff00-\uffef]+(?:[^\S\n]*[\u3000-\u303f\u4e00-\u9fff\uff00-\uffef]+)*/g
const FULLWIDTH = { '\uff08': '(', '\uff09': ')', '\uff1a': ': ', '\uff0c': ', ', '\uff1b': '; ', '\u3001': ', ', '\u3002': '. ', '\uff01': '!', '\uff1f': '?' }
const EXPECTATION = /^\s*(expect[a-z_]*|stdout|stderr|golden)\b/
function omitChinese(text, keepCode = false) {
    let n = 0
    const kept = []
    let fenced = false
    const out = text.split('\n').map((line, i) => {
        // In a document, code is data: a fenced block or an inline span keeps its characters (the
        // reference shows a Chinese string to say how strings are indexed); only prose is rewritten.
        if (keepCode && /^\s*```/.test(line)) {
            fenced = !fenced
            return line
        }
        if (keepCode && fenced) return line
        if (!/[\u3000-\u303f\u4e00-\u9fff\uff00-\uffef]/.test(line)) return line
        if (EXPECTATION.test(line)) {
            if (/[\u4e00-\u9fff]/.test(line)) kept.push(i + 1)
            return line
        }
        // Only a run that holds Chinese characters is text in another language; full-width
        // punctuation around English words is punctuation, and becomes its ASCII spelling.
        const rewrite = (part) =>
            part
                .replace(CJK_RUN, (run) => (/[\u4e00-\u9fff]/.test(run) ? '(text in the original language omitted)' : run))
                .replace(/[\uff08\uff09\uff1a\uff0c\uff1b\u3001\u3002\uff01\uff1f]/g, (c) => FULLWIDTH[c])
        const changed = keepCode ? line.split(/(`[^`]*`)/).map((part) => (part.startsWith('`') && part.endsWith('`') && part.length > 1 ? part : rewrite(part))).join('') : rewrite(line)
        if (changed !== line) n += 1
        // A line whose words were all in the other language goes whole rather than standing as a
        // placeholder; a line that keeps English words keeps them and loses only the runs.
        const words = changed.replace(/\(text in the original language omitted\)/g, '')
        if (changed !== line && !/[A-Za-z0-9]/.test(words.replace(/[`*_>#|\-\s.,:;()[\]]/g, ''))) return DROP_LINE
        return changed.replace(/\s*\(text in the original language omitted\)/g, '')
    })
    return { text: out.filter((l) => l !== DROP_LINE).join('\n'), n, kept }
}

// The experiment and check codes of the paper's drafts, written bare in the benchmark programs and
// the prose: they are applied only there, where `E8` or `N3` is a label, never an identifier.
const BARE_LABEL_SCRUBS = [
    [/\bE(10|[1-9])\b/g, 'LABEL-$1', 'bare experiment label'],
    [/\bN([1-5])\b/g, 'CHECK-$1', 'bare check label'],
    [/\bH(\d{4})\b/g, 'TASK-$1', 'internal label'],
]

/**
 * The paper's codes are not words: `E8-A`, `H365`, `FAULT-3`, `SUP-2`, `TILES-4` order the
 * private backlog and mean nothing outside it. `scrub.pl` spells what each family becomes, so this
 * table is that, and `check.mjs` imports it instead of writing the families down again.
 */
const LABEL_SCRUBS = [
    [/\bE8P-/g, 'COMMIT-PROGRAM-', 'internal label'],
    [/\bE8-(COST|DIFF|A|B|SIZE|PARTS|DONE)\b/g, 'COMMIT-$1', 'internal label'],
    [/\bE([0-9]{1,2})-([A-Z][A-Z0-9-]*)\b/g, 'LABEL-$2', 'internal label'],
    [/\be3_loc\b/g, 'count_loc', 'internal label'],
    [/\be8_commit\b/g, 'commit_cost', 'internal label'],
    [/\be8-(?:program-)?commit-gen\b/g, 'commit-gen', 'internal label'],
    [/\bH([0-9]{2,3})\b/g, 'TASK-$1', 'internal label'],
    [/\bRQ([0-9])-([A-Z]+)([0-9]+)\b/g, 'READING-$1-$3', 'internal label'],
    [/\bFAULT-[0-9]+\b/g, 'FAULT-CODE', 'internal label'],
    [/\bSUP-[0-9]+\b/g, 'SUPPORT-CODE', 'internal label'],
    [/\bTILES-[0-9]+\b/g, 'TILES-CODE', 'internal label'],
]

// The paper's own evaluations. Everything else under `benchmarks/` is development
// material for lanes that never reached the paper; the run prints what it left out so
// the list can be corrected without editing this table twice.
const KEEP_BENCHMARKS = ['cc', 'rq1', 'rq2', 'rq3', 'classic', 'parallel', 'pipeline', 'mechanism', 'common', 'e16gpu', 'tools']
const DROP_FILES = ['AGENTS.md']

const TEXT_LIMIT = 4 * 1024 * 1024

/** A line a rewrite removes whole; filtered out before the text is joined again. */
const DROP_LINE = "<<drop-line>>"

// The one word list. `check.mjs` imports these two arrays instead of keeping a copy: a gate with
// its own list is a second truth, and the two drift -- the gate starts passing trees the
// generator never cleaned, which is the one failure mode this tool exists to prevent.
export const IDENTITY_TOKENS = REPLACEMENTS.map(([from, to, why]) => ({ from, to, why }))
export const SCRUB_PATTERNS = SCRUBS.map(([re, to, why]) => ({ source: re.source, flags: re.flags, to, why }))
export const LABEL_PATTERNS = LABEL_SCRUBS.map(([re, to, why]) => ({ source: re.source, flags: re.flags, to, why }))

// Paths a compiled binary must not carry: the build tree the sources were compiled in. A source
// file's own path reaches the binary through `__FILE__` and through debug info, so the generated
// tree maps them away at configure time (`PREFIX_MAP_BLOCK` below) and the gate looks for what is
// left.
export const BUILD_PATH_PATTERNS = [
    { source: String.raw`[A-Za-z]:\\[^\s"']*(?:Camel[-]wt|Camel\\|anon-out|lang-src)`, flags: '', why: 'a build path of this workstation' },
    { source: String.raw`/home/[^\s"']*/(?:camel|lang)-[^\s"']*`, flags: '', why: 'a build path of the build host' },
    { source: String.raw`/tmp/[^\s"']*/build/`, flags: '', why: 'a build directory of the build host' },
]

function git(args, opts = {}) {
    // The list of every commit is a few megabytes; spawnSync's default buffer is one.
    const r = spawnSync('git', args, { cwd: REPO, encoding: 'utf8', maxBuffer: 64 * 1024 * 1024, ...opts })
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

/**
 * Non-ASCII outside CJK is typography nine times in ten: a dash drawn as one glyph, a quote, an
 * arrow, a circled number. The submission's prose is ASCII, so those are folded rather than left
 * for a reader to wonder about. CJK is left alone here -- a Chinese document is a decision the
 * owner makes entry by entry (docs), a Chinese comment is stripped where it is a comment.
 */
const ASCII_FOLD = new Map(Object.entries({
    '\u2014': '--', '\u2013': '-', '\u2012': '-', '\u2015': '--', '\u2212': '-', '\u00ad': '',
    '\u2018': "'", '\u2019': "'", '\u201a': "'", '\u201b': "'",
    '\u201c': '"', '\u201d': '"', '\u201e': '"', '\u201f': '"', '\u00ab': '<<', '\u00bb': '>>',
    '\u2026': '...', '\u00a0': ' ', '\u2007': ' ', '\u2009': ' ', '\u202f': ' ', '\u3000': ' ',
    '\u2192': '->', '\u2190': '<-', '\u2191': '^', '\u2193': 'v', '\u21d2': '=>', '\u21d4': '<=>', '\u21a6': '|->',
    '\u00d7': 'x', '\u00f7': '/', '\u2264': '<=', '\u2265': '>=', '\u2260': '!=', '\u2248': '~', '\u221e': 'inf',
    '\u00b1': '+/-', '\u2022': '*', '\u00b7': '.', '\u00b0': ' deg', '\u00bd': '1/2', '\u00bc': '1/4', '\u00be': '3/4',
    '\u00a7': 'S', '\u00b6': 'P', '\u00a9': '(c)', '\u00ae': '(R)', '\u2122': '(TM)',
    '\u00e9': 'e', '\u00e8': 'e', '\u00ea': 'e', '\u00eb': 'e', '\u00e0': 'a', '\u00e1': 'a', '\u00e2': 'a', '\u00e4': 'a',
    '\u00e7': 'c', '\u00ee': 'i', '\u00ef': 'i', '\u00f4': 'o', '\u00f6': 'o', '\u00f9': 'u', '\u00fb': 'u', '\u00fc': 'u',
    '\u00df': 'ss', '\u00f1': 'n',
    '\u2460': '(1)', '\u2461': '(2)', '\u2462': '(3)', '\u2463': '(4)', '\u2464': '(5)', '\u2465': '(6)',
    '\u2466': '(7)', '\u2467': '(8)', '\u2468': '(9)', '\u2469': '(10)', '\u246a': '(11)', '\u246b': '(12)',
    '\u246c': '(13)', '\u246d': '(14)', '\u246e': '(15)', '\u246f': '(16)', '\u2470': '(17)', '\u2471': '(18)',
    '\u2472': '(19)', '\u2473': '(20)',
    // Box drawing and blocks: the only thing they draw is a tree, and `-`, `|` and `+` draw it too.
    '\u2500': '-', '\u2502': '|', '\u250c': '+', '\u2510': '+', '\u2514': '+', '\u2518': '+', '\u251c': '+', '\u2524': '+',
    '\u252c': '+', '\u2534': '+', '\u253c': '+', '\u2550': '=', '\u2551': '|', '\u2588': '#', '\u2591': '.', '\u2592': ':', '\u2593': '#',
    '\u25ba': '>', '\u25b6': '>', '\u25c0': '<', '\u25cf': '*', '\u25a0': '#', '\u25a1': '#',
    // Superscripts and subscripts, which are exponents and indices written small.
    '\u00b9': '^1', '\u00b2': '^2', '\u00b3': '^3', '\u2070': '^0', '\u2074': '^4', '\u2075': '^5', '\u2076': '^6',
    '\u2077': '^7', '\u2078': '^8', '\u2079': '^9', '\u1d40': '^T',
    '\u2080': '_0', '\u2081': '_1', '\u2082': '_2', '\u2083': '_3', '\u2084': '_4', '\u2085': '_5', '\u2086': '_6',
    '\u2087': '_7', '\u2088': '_8', '\u2089': '_9',
    // Greek, named in the prose that uses it.
    '\u03b1': 'alpha', '\u03b2': 'beta', '\u03b3': 'gamma', '\u03b4': 'delta', '\u03b5': 'epsilon', '\u03b6': 'zeta',
    '\u03b7': 'eta', '\u03b8': 'theta', '\u03b9': 'iota', '\u03ba': 'kappa', '\u03bb': 'lambda', '\u03bc': 'mu',
    '\u03bd': 'nu', '\u03be': 'xi', '\u03c0': 'pi', '\u03c1': 'rho', '\u03c2': 'sigma', '\u03c3': 'sigma', '\u03c4': 'tau',
    '\u03c5': 'upsilon', '\u03c6': 'phi', '\u03c7': 'chi', '\u03c8': 'psi', '\u03c9': 'omega',
    '\u0393': 'Gamma', '\u0394': 'Delta', '\u0398': 'Theta', '\u039b': 'Lambda', '\u039e': 'Xi', '\u03a0': 'Pi',
    '\u03a3': 'Sigma', '\u03a6': 'Phi', '\u03a8': 'Psi', '\u03a9': 'Omega',
    // Operator and set notation.
    '\u2297': '(x)', '\u2295': '(+)', '\u2261': '===', '\u2262': '!==', '\u222a': 'union', '\u2229': 'intersect',
    '\u2227': 'and', '\u2228': 'or', '\u00ac': 'not', '\u2208': 'in', '\u2209': 'not in', '\u2200': 'forall',
    '\u2203': 'exists', '\u2211': 'sum', '\u220f': 'prod', '\u221a': 'sqrt', '\u2234': 'therefore', '\u2235': 'because',
    '\u22a5': 'undefined', '\u2243': '~=', '\u2245': '~=', '\u2248': '~', '\u221d': 'proportional to',
    '\u2020': '+', '\u2021': '++', '\u2194': '<->', '\u21a6': '|->', '\u2032': "'", '\u2033': '""',
    // Currency, which the prose names rather than draws.
    '\u20ac': 'EUR', '\u00a3': 'GBP', '\u00a5': 'JPY', '\u00a2': 'cent', '\u00b5': 'u',
    // CJK punctuation, which is punctuation and not a word: a comma between two English
    // clauses written with a Chinese comma is a comma.
    '\u3002': '.', '\u3001': ',', '\u300c': '"', '\u300d': '"', '\u300e': '"', '\u300f': '"', '\u3008': '<', '\u3009': '>',
    '\u3010': '[', '\u3011': ']', '\u3014': '(', '\u3015': ')', '\u30fb': '.', '\u2027': '.', '\u3000': ' ',
    // Emoji: a picture in a sentence about a programming language, and one of them is the animal
    // this project used to be named after.
    '\U0001F600': '(emoji)', '\U0001F42A': '(emoji)', '\U0001F680': '(emoji)', '\U0001F4A1': '(emoji)', '\u2705': '(ok)', '\u274c': '(x)',
    '\u270b': '(hand)', '\u26a0': '(warning)', '\u2b50': '(star)', '\u2764': '(heart)',
}))

function foldAscii(text) {
    let n = 0
    let unmapped = 0
    let out = ''
    for (const ch of text) {
        const code = ch.codePointAt(0)
        if (code < 128) { out += ch; continue }
        // A Chinese word stays: whether the document leaves is the owner's decision. Its
        // punctuation does not stay -- the mapping above spells it.
        if (code >= 0x4e00 && code <= 0x9fff) { out += ch; continue }
        if (code >= 0xff01 && code <= 0xff5e) { out += String.fromCharCode(code - 0xfee0); n += 1; continue }
        const folded = ASCII_FOLD.get(ch)
        if (folded !== undefined) { out += folded; n += 1; continue }
        const stripped = ch.normalize('NFD').replace(/[\u0300-\u036f]/g, '')
        if (stripped && stripped !== ch && !/[^\x00-\x7F]/.test(stripped)) { out += stripped; n += 1; continue }
        out += ch
        unmapped += 1
    }
    return { text: out, n, unmapped }
}

/**
 * The kind a file is read as: its extension, except that a CMakeLists.txt is CMake code and not a
 * text document -- its comments are stripped like a .cmake file's, and it is never left out as a
 * document that holds Chinese (the build needs every one of them).
 */
function kindOf(file) {
    return path.basename(file) === 'CMakeLists.txt' ? '.cmake' : path.extname(file).toLowerCase()
}

const CODE_EXT = new Set(['.cpp', '.h', '.hpp', '.c', '.py', '.mjs', '.js', '.ts', '.ps1', '.sh', '.lang', '.cml', '.cmake', '.in', '.toml', '.yml', '.yaml'])

/**
 * Where the comment on each line starts, read the way the compiler reads it.
 *
 * Two mistakes taught this. A line was called a comment because it contained `;` -- and a
 * diagnostic message that is Chinese in the sources lives in a string, where `;` is a character
 * of the message; the tree's own catalogue check refused the build (`semantic.cpp` no longer
 * matched `registry.tsv`). Then a line was called a comment because it began with `*` -- and in
 * C++ that is a dereference, so `*owner << list;` became `*reader << list;` while the parameter
 * above it kept its name, and the compiler refused that too.
 *
 * So: a string literal is not a comment, a dereference is not a comment, and `/*` opens a block
 * comment that stays open across lines until `*\/` closes it.
 */
const HASH_COMMENT = new Set(['.py', '.ps1', '.sh', '.toml', '.cmake', '.in', '.yml', '.yaml'])
const DASH_COMMENT = new Set(['.toml', '.lang', '.cml', '.yml', '.yaml'])

function commentStarts(text, ext) {
    const starts = []
    let inBlock = false
    for (const line of text.split('\n')) {
        if (inBlock) {
            starts.push(0)
            if (line.includes('*/')) inBlock = false
            continue
        }
        const at = commentStartOnLine(line, ext)
        if (at >= 0) {
            const rest = line.slice(at)
            if (rest.startsWith('/*') && !rest.slice(2).includes('*/')) inBlock = true
        }
        starts.push(at)
    }
    return starts
}

function commentStartOnLine(line, ext) {
    const trimmed = line.trimStart()
    const indent = line.length - trimmed.length
    if (trimmed.startsWith('//') || trimmed.startsWith('/*') || trimmed.startsWith('<!--') || trimmed.startsWith('%')) return indent
    if (trimmed.startsWith('#') && HASH_COMMENT.has(ext)) return indent
    if (trimmed.startsWith('--') && DASH_COMMENT.has(ext)) return indent
    let quote = null
    for (let i = 0; i < line.length; i += 1) {
        const c = line[i]
        if (quote) {
            if (c === '\\') { i += 1; continue }
            if (c === quote) quote = null
            continue
        }
        if (c === '"' || c === "'" || c === '`') { quote = c; continue }
        const next = line[i + 1]
        if (c === '/' && (next === '/' || next === '*')) return i
        if (c === '#' && HASH_COMMENT.has(ext)) return i
        if (c === '-' && next === '-' && DASH_COMMENT.has(ext)) return i
    }
    return -1
}

/**
 * The person the notes name is called the reader, and it is a word of the prose: written over a
 * whole file it also renamed a local variable `owner`, which met the `reader` beside it and the
 * compiler refused the tree. So the noun is rewritten where the line is a comment and a code
 * identifier keeps its name, and the gate reports what is left in code.
 */
const COMMENT_WORDS = [
    [/\bowners\b/g, 'readers'],
    [/\bowner's\b/g, "reader's"],
    [/\bowner\b/g, 'reader'],
]

function rewriteCommentWords(text, ext) {
    let n = 0
    const lines = text.split('\n')
    const starts = commentStarts(text, ext)
    const out = lines.map((line, i) => {
        if (!/owner/i.test(line)) return line
        const at = starts[i]
        if (at < 0) return line
        let tail = line.slice(at)
        for (const [re, to] of COMMENT_WORDS) tail = tail.replace(re, () => { n += 1; return to })
        return line.slice(0, at) + tail
    })
    return { text: out.join('\n'), n }
}

/**
 * A comment is not a document: the submission's sources are read as code, and a Chinese sentence
 * inside `//` is text the reader cannot use. It is replaced where it stands, so the line stays
 * where it was; Chinese outside a comment (a string literal, a message a test compares) is
 * reported, never rewritten -- that would change what the program does.
 */
function stripChineseComments(text, ext) {
    const lines = text.split('\n')
    const starts = commentStarts(text, ext)
    let stripped = 0
    let outside = 0
    const out = lines.map((line, i) => {
        if (!/[\u4e00-\u9fff]/.test(line)) return line
        const at = starts[i]
        if (at < 0) { outside += 1; return line }
        const head = line.slice(0, at)
        const tail = line.slice(at)
        if (!/[\u4e00-\u9fff]/.test(tail)) { outside += 1; return line }
        stripped += 1
        // The Chinese runs go; a comment left with no words goes whole, and a line left with
        // nothing but the comment it lost goes too, so no placeholder stands where text was.
        const rest = tail.replace(/[\u4e00-\u9fff\u3000-\u303f\uff01-\uff5e][\u4e00-\u9fff\u3000-\u303f\uff01-\uff5e\s]*/g, ' ').replace(/[ \t]+$/, '')
        if (/[A-Za-z0-9]/.test(rest.replace(/^\s*(\/\/+|#+|\/\*+|\*+|--|;+)/, ''))) return head + rest
        return /\S/.test(head) ? head.replace(/[ \t]+$/, '') : DROP_LINE
    })
    return { text: out.filter((l) => l !== DROP_LINE).join('\n'), stripped, outside }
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
    const chineseComments = []
    const chineseOutside = []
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
        for (const [re, to, why] of LABEL_SCRUBS) {
            const hits = text.match(new RegExp(re.source, re.flags.includes('g') ? re.flags : re.flags + 'g'))
            if (hits) {
                counts.set(`label: ${why}`, (counts.get(`label: ${why}`) || 0) + hits.length)
                text = text.replace(re, to)
            }
        }
        if (rel.startsWith('benchmarks/') || kindOf(file) === '.md') {
            for (const [re, to, why] of BARE_LABEL_SCRUBS) {
                const hits = text.match(re)
                if (hits) {
                    counts.set(`label: ${why}`, (counts.get(`label: ${why}`) || 0) + hits.length)
                    text = text.replace(re, to)
                }
            }
        }
        for (const [re, to, why] of SCRUBS) {
            const hits = text.match(new RegExp(re.source, re.flags.includes('g') ? re.flags : re.flags + 'g'))
            if (hits) {
                counts.set(`scrub: ${why}`, (counts.get(`scrub: ${why}`) || 0) + hits.length)
                text = text.replace(re, to)
            }
        }
        const named = codeNamed(text)
        if (named.n > 0) {
            counts.set('reference to a code-named file renamed', (counts.get('reference to a code-named file renamed') || 0) + named.n)
            text = named.text
        }
        const numbered = dropInternalNumberLines(text)
        if (numbered.n > 0) {
            counts.set('line(s) naming an internal number removed', (counts.get('line(s) naming an internal number removed') || 0) + numbered.n)
            text = numbered.text
        }
        // The test tree keeps its own bytes: a fixture that contains a non-ASCII character is
        // testing that character, and folding it would test a different thing.
        const keepsBytes = rel.startsWith('test/') || rel === 'src/kernel/diagnostics/registry.tsv' || rel.startsWith('src/kernel/core/error/diagnostics/messages/')
        if (!keepsBytes) {
            const folded = foldAscii(text)
            if (folded.n > 0) {
                counts.set('non-ASCII folded to ASCII', (counts.get('non-ASCII folded to ASCII') || 0) + folded.n)
                text = folded.text
            }
            if (folded.unmapped > 0) counts.set('non-ASCII glyph with no ASCII spelling left in place', (counts.get('non-ASCII glyph with no ASCII spelling left in place') || 0) + folded.unmapped)
        }
        if (CODE_EXT.has(kindOf(file))) {
            const ext = kindOf(file)
            const words = rewriteCommentWords(text, ext)
            if (words.n > 0) {
                counts.set('comment word(s) rewritten', (counts.get('comment word(s) rewritten') || 0) + words.n)
                text = words.text
            }
            const cjk = stripChineseComments(text, ext)
            if (cjk.stripped > 0) {
                counts.set('Chinese in code comments', (counts.get('Chinese in code comments') || 0) + cjk.stripped)
                chineseComments.push(`${rel} (${cjk.stripped} line(s))`)
            }
            if (cjk.outside > 0) {
                counts.set('Chinese outside a code comment (reported, not rewritten)', (counts.get('Chinese outside a code comment (reported, not rewritten)') || 0) + cjk.outside)
                chineseOutside.push(`${rel} (${cjk.outside} line(s))`)
            }
            text = cjk.text
        }
        // An English document opens with the switch to its Chinese twin (`[中文简体](cli.cn.md) | English`).
        // The twin is not carried, so the switch goes, and the document is then judged by what is left.
        if (DOC_EXT.has(kindOf(file))) {
            // A switch line is nothing but links and language names joined by `|`, one of them Chinese.
            const SWITCH = /^[ \t]*(?:\[[^\]\n]*\]\([^)\n]*\)|[A-Za-z一-鿿 ]+)(?:[ \t]*\|[ \t]*(?:\[[^\]\n]*\]\([^)\n]*\)|[A-Za-z一-鿿 ]+))+[ \t]*\n?/gm
            const switched = text.replace(SWITCH, (line) => (/[一-鿿]/.test(line) && /\]\(/.test(line) ? '' : line))
            if (switched !== text) {
                counts.set('language switch line(s) removed', (counts.get('language switch line(s) removed') || 0) + 1)
                text = switched
            }
        }
        // References to what the package does not carry, once the switch lines (which are such
        // references themselves) are gone.
        for (const [re, to] of TEXT_SCRUBS) text = text.replace(re, to)
        // Chinese inside code -- a fenced block or an inline span -- is a document's data (the reference
        // shows how a string of Chinese characters is indexed), not its language; only prose counts.
        const prose = DOC_EXT.has(kindOf(file)) ? text.replace(/```[\s\S]*?```/g, '').replace(/`[^`\n]*`/g, '') : text
        if (!rel.startsWith('test/') && (DOC_EXT.has(kindOf(file)) || kindOf(file) === '.svg') && /[一-鿿]/.test(prose)) {
            CJK_RUN.lastIndex = 0
            fs.rmSync(file, { force: true })
            counts.set('document(s) still holding Chinese, left out', (counts.get('document(s) still holding Chinese, left out') || 0) + 1)
            continue
        }
        CJK_RUN.lastIndex = 0
        const omitted = omitChinese(text, DOC_EXT.has(kindOf(file)))
        if (omitted.n > 0) {
            counts.set('line(s) with Chinese outside a comment, the Chinese omitted', (counts.get('line(s) with Chinese outside a comment, the Chinese omitted') || 0) + omitted.n)
            text = omitted.text
        }
        if (omitted.kept.length > 0) chineseOutside.push(`${rel} (expectation line(s) kept: ${omitted.kept.join(', ')})`)
        if (text !== before) {
            fs.writeFileSync(file, text)
            touched.push(rel)
        }
    }
    return { counts, touched, commit, chineseComments, chineseOutside }
}

/**
 * Every commit id of this repository that survived in the text becomes the null id. Only ids git
 * resolves here are this repository's: a 40-digit pin of another repository (Rodinia, AWFY, the
 * Energy-Languages collection, a peer's revision) is what a reader needs to fetch the same code, and
 * it stays as written.
 */
function scrubCommitIds(out, known) {
    let hits = 0
    const ID = /\b[0-9a-f]{7,40}\b/g
    for (const file of walk(out)) {
        if (!isText(file)) continue
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (rel.startsWith('third_party/')) continue
        const text = fs.readFileSync(file, 'utf8')
        const replaced = text.replace(ID, (m) => {
            const full = known.get(m)
            if (!full) return m
            hits += 1
            return '0'.repeat(m.length)
        })
        if (replaced !== text) fs.writeFileSync(file, replaced)
    }
    return hits
}

/**
 * Names that carry a draft's experiment or check code (`e8-commit-cost.mjs`, `rq3-l3-driver.py`,
 * `rq3/n2/`). One table renames the file and every reference to it, so a script still finds the
 * program it runs. Longest first, so a longer name is not cut by a shorter one inside it.
 */
/**
 * The package carries no tests: of `test/` it keeps only the files a reproduction script, its data,
 * or the reproduction guide names (a program a figure runs, the corpus a comparison reads), and the
 * directories those names point into. Returns how many files went.
 */
function keepNamedTests(out, reproduce) {
    const sources = walk(path.join(out, 'benchmarks')).concat(walk(path.join(out, 'scripts')))
    // The build names test sources too (a check tool compiled from `test/cases/...`); those stay.
    for (const file of walk(out)) {
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (!rel.startsWith('test/') && /(^|\/)CMakeLists\.txt$|\.cmake$/.test(rel)) sources.push(file)
    }
    if (reproduce && fs.existsSync(reproduce)) sources.push(reproduce)
    const named = new Set()
    for (const file of sources) {
        if (!isText(file)) continue
        const build = /(^|[\\/])CMakeLists\.txt$|\.cmake$/.test(file)
        for (const m of fs.readFileSync(file, 'utf8').matchAll(/test\/(?:cases|plans|tools)\/[A-Za-z0-9_.\/-]*[A-Za-z0-9_]/g)) {
            // A source the build compiles brings the directory it includes its headers from.
            named.add(build && /\.(c|cc|cpp|h|hpp)$/.test(m[0]) ? path.posix.dirname(m[0]) : m[0])
        }
    }
    const keep = [...named]
    let removed = 0
    const testRoot = path.join(out, 'test')
    if (!fs.existsSync(testRoot)) return 0
    for (const file of walk(testRoot)) {
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (keep.some((k) => rel === k || rel.startsWith(k + '/'))) continue
        fs.rmSync(file, { force: true })
        removed += 1
    }
    const prune = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) if (entry.isDirectory()) prune(path.join(dir, entry.name))
        if (fs.readdirSync(dir).length === 0) fs.rmdirSync(dir)
    }
    prune(testRoot)
    return removed
}

const ABOUT_BANNER = String.raw`R"(
 _
| |     __ _  _ __    __ _
| |    / _` + "`" + String.raw` || '_ \  / _` + "`" + String.raw` |
| |___| (_| || | | || (_| |
|_____|\__,_||_| |_| \__, |
                     |___/

Copyright (c) 2024 Lang contributors
Lang is licensed under the MIT license.
)"
`

/** Rewrites of text only (never of a file's name): references to what the package does not carry. */
const TEXT_SCRUBS = [
    [/\[([^\]\n]+)\]\([^)\n]*\.cn\.md[^)\n]*\)/g, '$1'],
    [/[\w./-]*\.cn\.md(#[\w-]+)?/g, 'the design notes'],
    [/\bAGENTS\.md\b/g, 'the contributor guide'],
    [/\bagents\/[\w./-]+/g, 'the contributor guide'],
    [/\bruling A\d+\b/g, 'design rule'],
    [/\borigin\/develop\b/g, 'HEAD'],
    [/\bmain-dev\b/g, 'main'],
    [/\b[\w-]*-WORKSTAT\b/g, 'reference-machine'],
    [/\/home\/user\/lang-work\//g, '/path/to/build/'],
    [/\b[A-Z]:[\\/](?:Projects|Temp)[\\/][^\s`'")\]]+/g, '<path>'],
]

const CODE_NAMES = [
    [/\be8-program-commit-(cost|gen)\b/g, 'program-commit-$1'],
    [/\be8-commit-(cost|diff|gen)\b/g, 'commit-$1'],
    [/\be3-recount\b/g, 'loc-recount'],
    [/\bn4-abort-check\b/g, 'chain-abort-check'],
    [/\bn4-chain\b/g, 'training-chain-check'],
    [/\brq1-r3-fact-counts\b/g, 'fact-counts'],
    [/\brq1-r4-first-execution\b/g, 'first-execution'],
    [/\brq3-l3-driver\b/g, 'commit-count-driver'],
    [/\brq3-l3\b/g, 'commit-count'],
    [/\brq3\/n2\b/g, 'rq3/vmap'],
    [/\bn2_(?=[a-z])/g, 'vmap_'],
    [/\bh4-n3-driver\b/g, 'two-callers-driver'],
    [/\be16gpu\b/g, 'tiles-vs-pytorch'],
    [/\btiles-c2-standard-b100-\d{8}-\d{6}\b/g, 'tiles-c2-standard-b100'],
    [/\bsharp-[0-9a-f]{12}\b/g, 'sharp'],
    [/\borigin\/integration\b/g, 'HEAD'],
    [/`agents\/`, /g, ''],
    [/the plan files `agents\/test\.md` forbids on a shared host/g, 'the plans the test policy keeps off a shared host'],
    [/\bopt\/e9\b/g, 'opt/reduced_programs'],
    [/\bopt\.e9\b/g, 'opt.reduced_programs'],
    [/\be9\.plan\.toml\b/g, 'reduced_programs.plan.toml'],
    [/\be3_loc\b/g, 'count_loc'],
    [/\bmlp-e-size\b/g, 'mlp-training-size'],
    [/\bq_a1_inline_capture\b/g, 'inline-captured-weight'],
    [/\bq_a2_add_constant\b/g, 'add-constant'],
    [/\bq_a3_inline_literal\b/g, 'inline-literal'],
    [/\bq_b_closure\b/g, 'closure-weight'],
    [/\bq_c_arg\b/g, 'argument-weight'],
    [/\bq_d_with\b/g, 'with-parameter'],
    [/\bq_e_ctl\b/g, 'quantize-control'],
    [/\bq_e_pass\b/g, 'quantize_pass'],
    [/\bq_f_train\b/g, 'train-weights'],
]
function codeNamed(text) {
    let n = 0
    for (const [re, to] of CODE_NAMES) {
        const hits = text.match(re)
        if (hits) {
            n += hits.length
            text = text.replace(re, to)
        }
    }
    return { text, n }
}

const NAME_TOKENS = [
    ['opencmlrc', 'langrc'],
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
        let renamed = codeNamed(name).text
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
        const parent = path.basename(path.dirname(dir))
        let renamed = name === 'n2' ? 'vmap' : name === 'cml' ? 'lang_src' : name === 'e9' && parent === 'opt' ? 'reduced_programs' : codeNamed(name).text.replace(/^cml_/, 'lang_src_').replace(/(^|_)cml(_|$)/g, '$1lang$2')
        for (const [from, to] of NAME_TOKENS) renamed = renamed.split(from).join(to)
        if (renamed !== name && fs.existsSync(dir)) {
            fs.renameSync(dir, path.join(path.dirname(dir), renamed))
            n += 1
        }
    }
    // A file named after the shorthand (`cml.h`, `cml.cpp`, `cml_x.h`) is renamed by the same words
    // the text table uses, so an include written in a file (`.../lang_src/lang_src.h`) still names it.
    for (const file of walk(out)) {
        const base = path.basename(file)
        const ext = path.extname(base)
        const stem = base.slice(0, base.length - ext.length)
        // A program file named after the shorthand (`cml_canon_attr_a.lang`, `cmlpass.lang`) takes the
        // language's name in its place; nothing in the tree names these files by path.
        const renamed =
            ext === '.lang' || ext === '.cml'
                ? stem.startsWith('cml') ? 'lang' + stem.slice(3) : stem
                : stem.endsWith('.cml')
                  ? stem.slice(0, -4) + '.lang'
                  : stem === 'cml' ? 'lang_src' : stem.startsWith('cml_') ? 'lang_src_' + stem.slice(4) : stem
        if (renamed !== stem) {
            fs.renameSync(file, path.join(path.dirname(file), renamed + ext))
            n += 1
        }
    }
    // Vendored code keeps its text, except the notes the project wrote into it under its own name.
    const vendored = path.join(out, 'third_party')
    if (fs.existsSync(vendored)) {
        for (const file of walk(vendored)) {
            if (!isText(file)) continue
            const text = fs.readFileSync(file, 'utf8')
            let next = text
            for (const [from, to] of NAME_TOKENS) next = next.split(from).join(to)
            if (next !== text) fs.writeFileSync(file, next)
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

/**
 * What is still not ASCII, and what it is. The paper's own check fails on any non-ASCII byte; the
 * text of the project's documents is Chinese on purpose and the owner decides about those file by
 * file, so this run counts them apart: a document is not shipped with the package, and a string
 * in a source file is a message the program prints and is reported, never rewritten.
 */
const DOC_EXT = new Set(['.md', '.txt', '.rst'])

function nonAsciiFiles(out) {
    const documents = []
    const others = []
    // The first line and column of the first byte above ASCII, so the registry can be checked
    // against the file rather than believed.
    const firstAt = (rel, buf) => {
        const lines = buf.toString('utf8').split('\n')
        for (let i = 0; i < lines.length; i += 1) {
            for (let j = 0; j < lines[i].length; j += 1) {
                if (lines[i].charCodeAt(j) > 127) return { line: i + 1, column: j + 1 }
            }
        }
        return { line: 1, column: 1 }
    }
    for (const file of walk(out).sort()) {
        const st = fs.statSync(file)
        if (st.size > 4 * 1024 * 1024) continue
        const buf = fs.readFileSync(file)
        let ascii = true
        for (const b of buf) if (b > 127) { ascii = false; break }
        if (ascii) continue
        const rel = path.relative(out, file).split(path.sep).join('/')
        const at = firstAt(rel, buf)
        const row = { path: rel, line: at.line, column: at.column }
        if (DOC_EXT.has(kindOf(file))) documents.push(row)
        else others.push(row)
    }
    return { documents, others }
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

// Our own repository is rewritten to a name that is nobody's; everything else on `github.com/` is
// a third-party citation, and the paper keeps those so a reader can check the artifact.
const OUR_URL = /github\.com\/lang\/lang\b/i
const LINK_EXT = new Set(['.md', '.txt', '.json', '.toml', '.lang', '.cml', '.py', '.sh', '.ps1', '.mjs', '.js', '.ts', '.yml', '.yaml', '.cpp', '.h', '.hpp', '.c', '.in', '.cmake'])

function thirdPartyLinks(out) {
    const hits = []
    const own = []
    for (const file of walk(out).sort()) {
        if (!LINK_EXT.has(kindOf(file))) continue
        const st = fs.statSync(file)
        if (st.size > 4 * 1024 * 1024) continue
        const text = fs.readFileSync(file, 'utf8')
        if (!text.includes('github.com/')) continue
        const rel = path.relative(out, file).split(path.sep).join('/')
        text.split('\n').forEach((line, i) => {
            for (const m of line.matchAll(/https?:\/\/[^\s)"'<>`]*github\.com\/[^\s)"'<>`]*/g)) {
                if (OUR_URL.test(m[0])) {
                    own.push({ file: rel, line: i + 1, column: m.index + 1, url: m[0] })
                    continue
                }
                hits.push({ file: rel, line: i + 1, column: m.index + 1, url: m[0], why: 'third-party repository the paper cites; kept so the reading can be checked' })
            }
        })
    }
    return { hits, own }
}

/**
 * A source file's own path reaches the binary twice: through `__FILE__` (and `__func__`-like
 * macros) and through the debug information a configure keeps. Both are the building machine's
 * directory, so the generated tree compiles with the path mapped to `.` and the build directory to
 * `build` -- the compiler does the rewriting, so no later pass has to look at a binary.
 */
const PREFIX_MAP_BLOCK = `
# An anonymised build: neither the source tree nor the build tree reaches the binary or its
# diagnostics, and the mapping is done by the compiler rather than by a later pass over the binary.
if(NOT MSVC)
    add_compile_options(-ffile-prefix-map=\${CMAKE_SOURCE_DIR}=. -fmacro-prefix-map=\${CMAKE_SOURCE_DIR}=.)
    add_compile_options(-ffile-prefix-map=\${CMAKE_BINARY_DIR}=build -fdebug-prefix-map=\${CMAKE_BINARY_DIR}=build)
else()
    add_compile_options("/pathmap:\${CMAKE_SOURCE_DIR}=." "/pathmap:\${CMAKE_BINARY_DIR}=build")
endif()
`

// `--version` prints `Build <footprint>`, and the build script hands configure a footprint of
// `key.slice(0,12) + '_' + git describe` -- a hash of the machine's repository, its ref and, when
// the ref is a branch of a working tree, a commit id. None of that belongs in a copy that is meant
// to be read as an artifact. The rule `scripts/common.js` follows is not changed here; the name this
// copy builds under is pinned, which is what the packager would otherwise pass on the command line.
const FOOTPRINT_BLOCK = `
# The version string names the source content, never the machine that built it. A checkpoint of this
# tree cannot print a repository name, a date or a commit id, and a \`-DBUILD_FOOTPRINT\` handed to
# configure by the build script is replaced as well: this is a \`CACHE ... FORCE\` set, so it wins.
set(BUILD_FOOTPRINT "anonymous" CACHE STRING "build name this copy prints" FORCE)
set(BUILD_FOOTPRINT_FOR_CLI "anonymous" CACHE STRING "build name the CLI compiles in" FORCE)
`

function hardenBuild(out) {
    const file = path.join(out, 'CMakeLists.txt')
    if (!fs.existsSync(file)) return { paths: false, footprint: false }
    let text = fs.readFileSync(file, 'utf8')
    // A package carries no tests, so the targets the build adds from a directory the package does
    // not carry (the test passes and the test tools) are left out of the build rather than failing it.
    text = text.replace(/^([ \t]*)add_subdirectory\(([^)\s$]+)\)[ \t]*$/gm, (line, indent, dir) =>
        fs.existsSync(path.join(out, dir, 'CMakeLists.txt')) ? line : `${indent}# ${dir} is not in this package`)
    const paths = !text.includes('CMAKE_SOURCE_DIR}=.')
    if (paths) {
        // After `project(...)`, because `add_compile_options` reaches the targets defined after it.
        const at = text.search(/^\s*project\s*\(/m)
        if (at < 0) return { paths: false, footprint: false }
        const close = text.indexOf(')', text.indexOf('(', at))
        if (close < 0) return { paths: false, footprint: false }
        const end = text.indexOf('\n', close) + 1
        text = text.slice(0, end) + PREFIX_MAP_BLOCK + text.slice(end)
    }
    // Before the first `configure_file`, and after the defaults: a forced cache value must overwrite
    // the one configure received.
    let footprint = false
    if (!text.includes('BUILD_FOOTPRINT "anonymous"')) {
        const at = text.indexOf('set(CMAKE_EXPORT_COMPILE_COMMANDS ON)')
        if (at >= 0) {
            text = text.slice(0, at) + FOOTPRINT_BLOCK.trimStart() + '\n' + text.slice(at)
            footprint = true
        }
    }
    if (paths || footprint) fs.writeFileSync(file, text)
    return { paths, footprint }
}

function knownShortIds(commit) {
    // An id is this repository's only if it names one of its commits; that keeps the scrub from
    // rewriting ordinary hex constants in the sources and another repository's pins.
    const map = new Map()
    const ids = git(['rev-list', '--all']).split('\n')
    for (const full of ids) {
        if (!full) continue
        map.set(full, full)
        map.set(full.slice(0, 12), full)
        map.set(full.slice(0, 10), full)
        map.set(full.slice(0, 8), full)
        map.set(full.slice(0, 7), full)
    }
    map.set(commit, commit)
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
    // Run inside the output directory with a relative archive path: GNU tar (the one Git for Windows
    // puts first on PATH) reads `C:\...` as `host:path` and refuses it; a relative path has no colon.
    const x = spawnSync('tar', ['-xf', path.relative(out, tar)], { encoding: 'utf8', cwd: out })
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
    // With a manifest the whitelist decides which benchmarks go; the fixed list is the rule only for
    // a tree made without one.
    const benchRoot = path.join(out, 'benchmarks')
    if (fs.existsSync(benchRoot) && !argv.includes('--manifest')) {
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
    let droppedByPattern = 0
    let droppedChinese = 0
    for (const file of walk(out)) {
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (rel.startsWith('third_party/')) continue
        const loose = /^benchmarks\/e\d+_[^/]*$/.test(rel) // a draft's experiment script beside the paper's sets
        if (loose || DROP_FILE_PATTERNS.some((re) => re.test(rel))) {
            fs.rmSync(file, { force: true })
            droppedByPattern += 1
            continue
        }
        if (DOC_EXT.has(kindOf(file)) && isText(file) && mostlyChinese(fs.readFileSync(file, 'utf8'))) {
            fs.rmSync(file, { force: true })
            droppedChinese += 1
        }
    }
    if (droppedByPattern > 0) dropped.push(`${droppedByPattern} file(s) of the working process`)
    if (droppedChinese > 0) dropped.push(`${droppedChinese} Chinese document(s)`)

    const { counts, chineseComments, chineseOutside } = anonymiseTree(out, commit)
    const commitHits = scrubCommitIds(out, knownShortIds(commit))
    const renames = renameExtensions(out)
    const pathRenames = renamePaths(out)
    // The manifest names the package in the anonymised tree's own names (`.lang`, the renamed
    // directories), so it is applied after every rename and before the build is hardened.
    const manifestIdx = argv.indexOf('--manifest')
    if (manifestIdx >= 0) {
        const manifest = JSON.parse(fs.readFileSync(argv[manifestIdx + 1], 'utf8'))
        const { removed, named } = keepOnlyManifest(out, manifest)
        dropped.push(`${removed} file(s) outside the manifest (${named} manifest path(s) carried, with the language and its build)`)
        for (const p of manifestPaths.missing ?? []) console.warn(`manifest path not in the tree: ${p}`)
    }
    // The banner `--about` prints spells the project's name in letters; the package's banner spells
    // the name the package gives the language. The file is a raw string the CLI includes.
    const aboutFile = path.join(out, 'ABOUT')
    if (fs.existsSync(aboutFile)) {
        fs.writeFileSync(aboutFile, ABOUT_BANNER)
    }
    if (manifestIdx >= 0) {
        const overlayAt = argv.indexOf('--overlay')
        const reproduce = overlayAt >= 0 ? path.join(argv[overlayAt + 1], 'REPRODUCE.md') : null
        dropped.push(`${keepNamedTests(out, reproduce)} test file(s) no reproduction names`)
    }
    // A document's example of a multi-byte string is written in Latin letters with the same counts.
    for (const file of walk(out)) {
        if (!file.endsWith('.md') || !isText(file)) continue
        const text = fs.readFileSync(file, 'utf8')
        if (!/[一-鿿]/.test(text)) continue
        const next = text
            .split('\\xE4\\xB8\\xAD').join('\\xC3\\xA9')
            .split("'\\xE4'").join("'\\xC3'")
            .replace(/中/g, 'é').replace(/文/g, 'ß').replace(/字/g, 'ø')
            .replace(/[一-鿿]+/g, '')
        fs.writeFileSync(file, next)
    }
    // The build files' notes of when a change was made by hand are the project's history.
    for (const file of walk(out)) {
        const rel = path.relative(out, file).split(path.sep).join('/')
        if (!/(^|\/)CMakeLists\.txt$|\.cmake$/.test(rel) || rel.startsWith('third_party/')) continue
        const text = fs.readFileSync(file, 'utf8')
        const next = text.split('\n').filter((l) => !(/^\s*#/.test(l) && /\b20\d\d-\d\d-\d\d\b|BY HAND/.test(l))).join('\n')
        if (next !== text) fs.writeFileSync(file, next)
    }
    // The package's own front documents (its README and the reproduction guide) are written for the
    // package and laid over the tree's root as they are, replacing the project's README.
    const overlayIdx = argv.indexOf('--overlay')
    if (overlayIdx >= 0) {
        const from = argv[overlayIdx + 1]
        const laid = []
        for (const file of walk(from)) {
            const rel = path.relative(from, file).split(path.sep).join('/')
            fs.mkdirSync(path.dirname(path.join(out, rel)), { recursive: true })
            fs.copyFileSync(file, path.join(out, rel))
            laid.push(rel)
        }
        dropped.push(`${laid.length} package document(s) laid over the root (${laid.join(', ')})`)
    }
    const hardened = hardenBuild(out)

    const file = `${out}.manifest.txt`
    fs.writeFileSync(file, manifest(out))

    // The links the paper cites stay in, and the package's own check greps every `github.com/`
    // link, so each one is written down beside the tree with its position and why it is there.
    // `check.mjs` reads this list and says which of its hits this list already answers.
    const links = thirdPartyLinks(out)
    const knownHits = `${out}.anon-known-hits.json`
    fs.writeFileSync(knownHits, JSON.stringify({
        note: 'third-party repositories the paper cites; kept on purpose. `own_links` point at the rewritten repository name and are ours',
        hits: links.hits,
        own_links: links.own,
    }, null, 2))

    // The bytes that are not ASCII, split by whether the file is a document of the project's own
    // (internal, not part of the package) or a string inside a source file (a message, reported).
    const nonascii = nonAsciiFiles(out)
    const nonasciiFile = `${out}.anon-nonascii.json`
    fs.writeFileSync(nonasciiFile, JSON.stringify({
        note: 'internal documents are the project\u2019s own and do not ship with the package; the rest are strings in sources or data, reported and not rewritten',
        internal_documents: nonascii.documents,
        other_text: nonascii.others,
    }, null, 2))

    // One table for the whole tree: every thing this run left in place on purpose, where it is,
    // whether it was dealt with, why, and whose decision it is. The three lists above are the
    // evidence; this file is the list a reviewer reads end to end.
    const csvCell = (v) => {
        const s = String(v)
        return /[",\n]/.test(s) ? `"${s.replace(/"/g, '""')}"` : s
    }
    const registry = [['kind', 'path', 'line', 'column', 'subject', 'handled', 'reason', 'owner']]
    for (const h of links.hits) {
        registry.push(['third_party_link', h.file, h.line, h.column, h.url, 'kept',
            'the paper cites it, and the check lists it so a reader can tell a citation from a leak', 'none'])
    }
    for (const h of links.own) {
        registry.push(['own_link', h.file, h.line, h.column, h.url, 'yes',
            'points at the repository name this run rewrote; kept so the text still says where the artifact lives', 'the generator'])
    }
    for (const d of nonascii.documents) {
        registry.push(['nonascii_document', d.path, d.line, d.column, '', 'no',
            'the project\u2019s own document; not shipped with the package, so not translated', 'the owner'])
    }
    for (const d of nonascii.others) {
        registry.push(['nonascii_text', d.path, d.line, d.column, '', 'no',
            'a string the program prints or a data file; rewriting it changes what the program does', 'the owner'])
    }
    const registryFile = `${out}.anon-registry.csv`
    fs.writeFileSync(registryFile, registry.map((row) => row.map(csvCell).join(',')).join('\n') + '\n')

    console.log(`tree        = ${out}`)
    console.log(`commit      = ${commit} (no .git, no history)`)
    console.log(`dropped     = ${dropped.join(', ') || '(nothing)'}`)
    console.log(`renamed     = ${renames} file(s) .cml -> .lang`)
    console.log(`paths       = ${pathRenames} name(s) carrying the old project name renamed`)
    console.log(`build       = ${hardened.paths ? 'source and build paths mapped to . and build' : 'CMakeLists.txt not found, paths not mapped'}; ${hardened.footprint ? 'footprint pinned to "anonymous"' : 'footprint not pinned'}`)
    console.log(`commit ids  = ${commitHits} occurrence(s) replaced with the null id`)
    console.log(`manifest    = ${file}`)
    console.log(`links       = ${links.hits.length} third-party link(s) listed in ${knownHits}; ${links.own.length} link(s) to the rewritten repository name`)
    console.log(`nonascii    = ${nonascii.documents.length + nonascii.others.length} file(s): ${nonascii.documents.length} internal document(s), ${nonascii.others.length} other text; ${nonasciiFile}`)
    console.log(`registry    = ${registry.length - 1} row(s) in ${registryFile}`)
    // The one thing this tool cannot do, said where the tree is made rather than found later.
    console.log('packaging   = `--version` prints `Build <footprint>`; the footprint is `scripts/common.js`')
    console.log('              `key.slice(0,12) + "_" + gitVersion`, so build the export as it stands: a tree')
    console.log('              without a repository answers no `git describe` and prints `Build <12 hex>`. For a')
    console.log('              fixed string configure with `-DBUILD_FOOTPRINT=<value>` (CMakeLists.txt keeps a')
    console.log('              BUILD_FOOTPRINT that is DEFINED). This tool does not replace the version string.')
    console.log('replacements:')
    for (const [what, n] of [...counts].sort()) console.log(`  ${what}: ${n}`)
    // What the run did to Chinese is a list, not a count: a comment it rewrote is a decision read
    // back, and a literal it left alone is a decision still to make.
    fs.writeFileSync(`${out}.chinese.txt`,
        '# Chinese inside code comments was replaced; Chinese outside a comment was left alone.\n' +
        `# comments (${chineseComments.length} file(s)):\n` + chineseComments.map((l) => `comment  ${l}`).join('\n') + '\n' +
        `# outside a comment (${chineseOutside.length} file(s)), for the owner to decide:\n` + chineseOutside.map((l) => `outside  ${l}`).join('\n') + '\n',
        'utf8')
    console.log(`chinese     = ${chineseComments.length} file(s) of comments rewritten, ${chineseOutside.length} file(s) outside a comment left alone (${out}.chinese.txt)`)
}

if (process.argv[1] && path.resolve(process.argv[1]) === path.resolve(import.meta.filename)) main()