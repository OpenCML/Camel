#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Checks the relative links of the Markdown documents: the target file exists and, for a link
// with a fragment into a Markdown file, a heading with that anchor exists.
//
//   node scripts/check-doc-links.mjs            the reader-facing documents (see SCOPE)
//   node scripts/check-doc-links.mjs --default-roots  the same, ignoring a script path argument
//   node scripts/check-doc-links.mjs --all      every tracked *.md of the repository
//   node scripts/check-doc-links.mjs --source-line-citations  outside internal no source is cited
//                                               by line (a line moves with every edit; name the symbol)
//   node scripts/check-doc-links.mjs --technical-index  every page under docs/technical is listed
//                                               in docs/technical/README.md (the list is the tree)
//   node scripts/check-doc-links.mjs --citations  every *.md path cited anywhere in the tree — in a
//                                               document, a code or .cml comment, a plan — exists, and
//                                               every `path#Symbol` citation names a file that exists
//                                               and still names that symbol: a qualified name as
//                                               written, or its last component inside the declaration
//                                               of the class it qualifies; a citation with a line
//                                               number is a defect, because a line number moves with
//                                               every edit
//   node scripts/check-doc-links.mjs --citations --root DIR
//                                               check a fixture tree instead of the repository
//   node scripts/check-doc-links.mjs --self-test  a cache or virtual-environment directory beside
//                                               the checkout is not scanned, and the checkout is
//                                               (the trees in SKIP_DIRS, on a tree it writes itself)
//   node scripts/check-doc-links.mjs FILE DIR  the given files and directories
//
// Over a developer's checkout a `--citations` run reads the checkout and not the trees a build, a
// Python environment or a dependency download leaves beside it (they are the names in SKIP_DIRS).
// Before those names were skipped, one run of this check over such a checkout had not finished
// after 46 minutes and was taken for a hang by two lanes in one night. So: if a run over a
// developer checkout does not end in seconds, it is walking a tree that belongs in that set -- the
// answer is to add the name, never to wait an hour or to read the wait as a red check.
//
// Exit status 1 when a link is broken or a citation does not resolve, 2 when the scope is empty or
// names a missing entry: a check of nothing is refused, never reported as a pass. External links
// (http, mailto) are not fetched.

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from './lib/child-process.mjs'
import { tempDir } from './lib/temp-dir.mjs'
import { tempDirExitProbe } from './lib/temp-dir-probe.mjs'
import { fileURLToPath } from 'node:url'
import { isRunnerOutput } from '../test/tools/runner-output.mjs'
import { parseOptions } from './lib/args.mjs'

parseOptions(process.argv.slice(2), {
    label: 'check-doc-links',
    usage:
        'node scripts/check-doc-links.mjs [--root <dir>] [--all | --default-roots | <path>...] ' +
        '[--citations] [--self-test] [--technical-index] [--source-line-citations]',
    options: [
        { name: '--root', value: true },
        { name: '--all' },
        { name: '--default-roots' },
        { name: '--citations' },
        { name: '--self-test' },
        { name: '--technical-index' },
        { name: '--source-line-citations' },
        // Declared so the walk below can answer them in its own words; both end the run with exit 2.
        { name: '--questions-index' },
        { name: '--questions-defaults' },
    ],
})
const args = process.argv.slice(2)
const rootFlag = args.indexOf('--root')
const scriptRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const root = rootFlag < 0 ? scriptRoot : path.resolve(args[rootFlag + 1] ?? '')
if (rootFlag >= 0 && (args[rootFlag + 1] === undefined || !fs.existsSync(root))) {
    console.log(`--root ${args[rootFlag + 1] ?? ''}: no such directory`)
    process.exit(2)
}

// Two modes were retired with the handover directories they read. Every flag this script does not
// declare is refused by name before the walk starts (see `parseOptions` above), so a caller that
// still asks for one of these gets the report that the mode is gone rather than a green reading of a
// different scope; the sentence below is what that refusal says for these two, which is more than
// "unknown option" -- the mode has a history worth naming.
for (const retired of ['--questions-index', '--questions-defaults']) {
    if (args.includes(retired)) {
        console.log(
            `${retired}: retired with the handover directories it read; no page of that kind is in the tree`
        )
        process.exit(2)
    }
}

const SCOPE = [
    'README.md',
    'CONTRIBUTING.md',
    'SECURITY.md',
    'CODE_OF_CONDUCT.md',
    'docs/README.cn.md',
    'docs/design-principles.cn.md',
    'docs/design-principles.en.md',
    'docs/cli.md',
    'docs/cli.cn.md',
    'docs/language',
    'docs/tutorial',
    'docs/technical/README.md',
    'examples',
]

// `fixture` trees are inputs of the checks themselves (test/plans/feat/*/fixture): their
// citations are deliberately wrong, so the whole-tree runs must not read them.
//
// A developer's checkout also carries trees that are not its content, and they were the whole cost
// of a `--citations` run on this machine: `.venv` (29,926 files, 826.4 MB) and `.cache` (15,481
// files, 1,047.0 MB) -- 45,407 files and 1.87 GB together, 24,886 of them carrying an extension
// this scan reads (2,922 `.py`, 1,166 `.cml`, 1,624 `.h` and 490 `.ts` of the packages and headers
// that live there) -- and `vendor/`, the dependency trees (744 files). A run that entered them took
// longer than ten minutes and was read as a hang or as a red check rather than as a walk of the
// repository.
//
// `vendor` is here for two reasons of content and one of cost. Content: git ignores it, so it is
// not content of a checkout, exactly like `sdks`; and its files cite *their own* paths, so the
// check reported citations of this repository that nobody made and the run went red for files of
// other projects (a page named `README` under the other project's `docs`, a `src/shape/...` of
// another project in Eigen's) -- two such rows on this developer checkout. Cost: two of its
// headers send the citation patterns into catastrophic backtracking --
// `nlohmann/detail/meta/type_traits.hpp` costs 208.5 s in the symbol pattern and 205.7 s in the
// line pattern, one vendored DSL header 82.7 s and 82.8 s, both for zero matches. Every one of
// those four measurements is on one 28.8 KB or 4.0 KB file, so it is the pattern and not the walk.
// (No literal path of that kind is written here: this file is scanned too, and the first draft of
// this very paragraph was reported as a citation it never made.)
//
// Git ignores every name below, so none of them is content of a checkout: with them skipped the
// run verifies the same citations and the walk is the repository's own. `venv` is named beside
// `.venv` because a checkout that a build runs in holds either name; `.cache` and `.ccache` are the
// tool and compiler caches a build leaves at the root; `__pycache__` is the bytecode of both.
const SKIP_DIRS = new Set([
    '.git',
    'node_modules',
    'third_party',
    'out',
    'build',
    'tmp',
    'dist',
    'sdks',
    'fixture',
    '.venv',
    'venv',
    '.cache',
    '.ccache',
    '__pycache__',
    'vendor'
])
// 'sdks' is upstream CPython: its headers cite CPython's own documentation, not ours.

function markdownFiles(entry) {
    const abs = path.resolve(root, entry)
    if (!fs.existsSync(abs)) return []
    if (fs.statSync(abs).isFile()) return abs.endsWith('.md') ? [abs] : []
    const out = []
    for (const name of fs.readdirSync(abs)) {
        if (SKIP_DIRS.has(name)) continue
        const child = path.join(abs, name)
        // A tree a run writes is not part of the checkout: `isRunnerOutput` is the one answer to
        // which trees those are (test/tools/runner-output.mjs). A developer tree can hold hundreds
        // of thousands of files there, which is also why the walkers collect one file at a time
        // instead of spreading a directory's whole subtree into one push (that overflowed the stack
        // on such a tree).
        if (fs.statSync(child).isDirectory() && isRunnerOutput(child, root)) continue
        out.push(...markdownFiles(path.join(abs, name)))
    }
    return out
}

// The anchor GitHub gives a heading: lower case, punctuation dropped, spaces to hyphens.
function slug(heading) {
    return heading
        .trim()
        .replace(/!?\[([^\]]*)\]\([^)]*\)/g, '$1')
        .replace(/[`*_~]/g, (c) => (c === '_' ? '_' : ''))
        .toLowerCase()
        .replace(/[^\p{L}\p{N}\p{M}\s_-]/gu, '')
        .replace(/\s/g, '-')
}

// A fence may be indented by at most three spaces (CommonMark). A line of four or more spaces that
// holds fence markers is an indented code block, not a fence, and the text after it is prose: with
// "any indentation" accepted, two such lines paired up and blanked the prose between them, so a
// broken link written there was never reported -- green here, 404 on the site, which is the worse
// of the two ways this check can be wrong.
const FENCE = /^ {0,3}(```|~~~)[^\n]*\n[\s\S]*?^ {0,3}\1[^\n]*$/gm

// A run of N backticks opens a span that only a run of exactly N closes; a longer run closes
// nothing. Reading a span as `` `[^`\n]*` `` paired the two backticks of `` `` `` as an empty span
// and left the text between them to be read as Markdown, so a link written inside such a span was
// reported as a link the site never renders.
//
// The pairing stays inside one line. A span may cross a line ending in CommonMark, but a stray
// backtick then pairs across lines and swallows text further down the page: one page of the tree has
// an unpaired backtick, and with cross-line pairing the `[void](...)` in a code span far below it
// came back as a link. Nothing in the tree writes a code span across a line.
function blankInlineCode(text) {
    return text
        .split('\n')
        .map((line) => {
            if (!line.includes('`')) return line
            let out = ''
            let index = 0
            while (index < line.length) {
                if (line[index] !== '`') {
                    const next = line.indexOf('`', index)
                    const stop = next === -1 ? line.length : next
                    out += line.slice(index, stop)
                    index = stop
                    continue
                }
                let run = 0
                while (line[index + run] === '`') run += 1
                const opener = '`'.repeat(run)
                const closers = new RegExp('(?<!`)' + opener + '(?!`)', 'g')
                closers.lastIndex = index + run
                const found = closers.exec(line)
                if (found === null) {
                    out += opener
                    index += run
                    continue
                }
                const end = found.index + run
                out += line.slice(index, end).replace(/[^\n]/g, ' ')
                index = end
            }
            return out
        })
        .join('\n')
}

// HTML comments render as nothing, so a heading written inside one is not a heading the site has:
// the anchor pass used to register them and a link to such an anchor passed while the site 404s.
function withoutComments(text) {
    return text.replace(/<!--[\s\S]*?-->/g, (m) => m.replace(/[^\n]/g, ' '))
}

function blankFences(text) {
    return text.replace(FENCE, (m) => m.replace(/[^\n]/g, ' '))
}

function withoutCode(text) {
    // Blank out fenced blocks and inline code, keeping line numbers.
    return blankInlineCode(blankFences(text))
}

// A heading's text keeps its inline code: the site shows the code's words in the anchor, so
// `## 6.8.6 \`loop\` 循环` has the anchor 686-loop-循环. Blanking the span there renamed the anchor
// and every link to it went red, which is why the anchor pass blanks fences and comments only.
function withoutFencesAndComments(text) {
    return withoutComments(blankFences(text))
}

// What the reader sees as text: no code, no comments. Both blankings keep the line and the offset.
function proseOf(text) {
    return withoutComments(withoutCode(text))
}

const anchorCache = new Map()
function anchorsOf(file) {
    if (anchorCache.has(file)) return anchorCache.get(file)
    // Headings and explicit anchors are read from prose without fences or comments: a `<a name>`
    // written inside a code sample is documentation about anchors, not an anchor.
    const text = withoutFencesAndComments(fs.readFileSync(file, 'utf8'))
    const seen = new Map()
    const anchors = new Set()
    for (const m of text.matchAll(/^#{1,6}\s+(.+?)\s*#*\s*$/gm)) {
        const base = slug(m[1])
        const n = seen.get(base) ?? 0
        seen.set(base, n + 1)
        anchors.add(n === 0 ? base : `${base}-${n}`)
    }
    for (const m of text.matchAll(/<a\s+(?:name|id)="([^"]+)"/g)) anchors.add(m[1])
    anchorCache.set(file, anchors)
    return anchors
}

function check(file) {
    const problems = []
    const text = proseOf(fs.readFileSync(file, 'utf8'))
    // A backslash before the bracket escapes it: the site shows no link there and neither does this
    // check. (A link behind an escaped backslash is skipped too; no page writes one.)
    const links = [...text.matchAll(/(?<!\\)!?\[[^\]]*\]\(\s*<?([^)\s>]+)>?(?:\s+"[^"]*")?\s*\)/g)]
    for (const m of links) {
        const target = m[1]
        if (/^[a-z][a-z0-9+.-]*:/i.test(target)) continue
        const line = text.slice(0, m.index).split('\n').length
        const [rawPath, fragment] = target.split('#')
        const dest = rawPath === '' ? file : path.resolve(path.dirname(file), decodeURIComponent(rawPath))
        if (!fs.existsSync(dest)) {
            problems.push(`${path.relative(root, file)}:${line}: '${target}': no such file`)
            continue
        }
        if (fragment !== undefined && fragment !== '' && dest.endsWith('.md') && fs.statSync(dest).isFile()) {
            const wanted = decodeURIComponent(fragment).toLowerCase()
            if (!anchorsOf(dest).has(wanted)) {
                problems.push(`${path.relative(root, file)}:${line}: '${target}': no heading with this anchor`)
            }
        }
    }
    return problems
}

// The technical index is a table of links, and a link can only be broken when a row exists:
// a page that was added without a row, or whose row was lost in a merge, is silent to the link
// check above. This mode derives the page list from the tree, so the index cannot quietly fall
// behind it. The pages of a subdirectory (jit/) are pages too; the top-level README is the index.
const TECHNICAL = path.join(root, 'docs', 'technical')
const TECHNICAL_INDEX = path.join(TECHNICAL, 'README.md')

function technicalPages(directory = TECHNICAL) {
    if (!fs.existsSync(directory)) return []
    const pages = []
    for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
        const full = path.join(directory, entry.name)
        if (entry.isDirectory()) {
            if (SKIP_DIRS.has(entry.name)) continue
            pages.push(...technicalPages(full))
        } else if (entry.name.endsWith('.md') && full !== TECHNICAL_INDEX) {
            pages.push(full)
        }
    }
    return pages.sort()
}

function checkTechnicalIndex() {
    if (!fs.existsSync(TECHNICAL_INDEX)) {
        console.log('docs/technical/README.md: no such file')
        return 2
    }
    const pages = technicalPages()
    if (pages.length === 0) {
        console.log('no page under docs/technical: nothing was checked')
        return 2
    }
    const text = withoutCode(fs.readFileSync(TECHNICAL_INDEX, 'utf8'))
    const listed = new Set()
    for (const m of text.matchAll(/!?\[[^\]]*\]\(\s*<?([^)\s>]+)>?(?:\s+"[^"]*")?\s*\)/g)) {
        const target = m[1]
        if (/^[a-z][a-z0-9+.-]*:/i.test(target)) continue
        const [rawPath] = target.split('#')
        if (rawPath === '' || !rawPath.endsWith('.md')) continue
        listed.add(path.resolve(path.dirname(TECHNICAL_INDEX), decodeURIComponent(rawPath)))
    }
    const missing = pages.filter((page) => !listed.has(page))
    if (missing.length > 0) {
        for (const page of missing) {
            const name = path.relative(TECHNICAL, page).replace(/\\/g, '/')
            console.log(`docs/technical/README.md: no row for ${name}`)
        }
        console.log(`${missing.length} page(s) under docs/technical are not listed in its index`)
        return 1
    }
    console.log(
        `every page under docs/technical is listed in docs/technical/README.md (${pages.length} page(s))`,
    )
    return 0
}

// A link check reads Markdown links and nothing else, which is how a deleted page could stay
// cited in code comments, .cml comments, plan descriptions and README prose. This mode reads every
// page, every plan and every code comment in the tree, so a cited file that does not exist is a
// defect rather than a style issue.
//
// A source citation names a file and a symbol, never a line:
//
//     `src/compile/src/gir/builder_control.cpp#Builder::buildArm`
//
// A line number moves with every edit, so a citation that carries one is reported as a defect, not
// verified: the check used to compare the cited line's text and that only moved the maintenance
// into an allowlist of citations that no longer matched. What the check can know is that the file
// exists and that it names the symbol. It cannot know that the symbol still supports what the
// sentence says about it; no check can, because the sentence is prose. A bare line shorthand is a
// line citation too and fails the same way.
//
// A symbol may be written qualified (`Builder::buildArm`), and the qualification is part of the
// claim: a member is written inside its class without it, so the file is asked for the qualified
// name as written, and then for the last component inside the declaration of the class, struct,
// union or enum the qualifier names (a Python class's body is its indented lines). Asking for the
// last component anywhere in the file was enough to keep five deleted members of one class cited:
// each name still existed as another class's member in the same header, so every citation passed
// while the sentence named something the class no longer had.
//
// A path with a quoted anchor (`path # "text"`) belongs to the old mechanism and is not special:
// the anchor is ordinary prose to this check.
//
// Not every `*.md` string is a citation: a script that writes its report names a run output. Only
// the files listed above are read, and in code only a comment line is (a string literal that names
// an output is not a citation). The records (internal, docs/reviews, changes.log) are history
// and are not scanned. EXTERNAL_CITATIONS names files of other repositories: TSE2027 is the paper
// repository, ECOOP2027 is that same repository under the name its rules file now lives in, and
// docs/debugger-migration.md is in OpenCML-Ext.
const RECORD_DIRS = new Set(['internal', 'docs/reviews'])
const C_LIKE = new Set(['.c', '.cc', '.cpp', '.h', '.hpp', '.cml', '.js', '.mjs', '.ts'])
const HASH_COMMENT = new Set(['.py', '.sh', '.ps1'])
const SCANNED = new Set(['.md', '.toml', ...C_LIKE, ...HASH_COMMENT])
const CITATION_EXT = 'c|cc|cpp|cxx|h|hpp|inl|cml|mjs|js|ts|py|sh|ps1|cmake|toml|json|yml|yaml'

const EXTERNAL_CITATIONS = ['TSE2027/', 'ECOOP2027/', 'docs/debugger-migration.md']
// Names the measurement harness writes at run time; they are outputs, not files of the tree.
const RUN_OUTPUTS = new Set([
    'CLASSIFIER-RULES.md', 'HARNESS-CHANGES.md', 'HARNESS-CHANGES-2.md', 'RESULTS.md', 'perf-baseline.md',
    'latency.md', 'memory.md', 'export.md',
])

function allFiles(directory = root) {
    const out = []
    for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
        const full = path.join(directory, entry.name)
        if (entry.isDirectory()) {
            if (SKIP_DIRS.has(entry.name) || isRunnerOutput(full, root)) continue
            for (const file of allFiles(full)) out.push(file)
        } else if (entry.isFile()) {
            out.push(full)
        }
    }
    return out
}

function scannedFiles(directory = root) {
    const out = []
    for (const entry of fs.readdirSync(directory, { withFileTypes: true })) {
        const full = path.join(directory, entry.name)
        const rel = path.relative(root, full).replace(/\\/g, '/')
        if (entry.isDirectory()) {
            if (SKIP_DIRS.has(entry.name) || RECORD_DIRS.has(rel) || isRunnerOutput(full, root)) continue
            for (const file of scannedFiles(full)) out.push(file)
        } else if (entry.isFile() && rel !== 'changes.log' && SCANNED.has(path.extname(entry.name).toLowerCase())) {
            out.push(full)
        }
    }
    return out
}

function isComment(file, text, index) {
    const extension = path.extname(file).toLowerCase()
    const lineStart = text.lastIndexOf('\n', index - 1) + 1
    const prefix = text.slice(lineStart, index)
    if (C_LIKE.has(extension)) return prefix.includes('//') || /^\s*\*/.test(prefix) || prefix.includes('/*')
    // A plan's strings are test data (`expect_output_contains = ["file.cml"]`), not citations;
    // a plan cites a file in a comment, like code does.
    if (HASH_COMMENT.has(extension) || extension === '.toml') return prefix.includes('#')
    return true
}

// A fenced block shows an example, often of a file that a plan *will* create; it is not a citation.
// A fence may be indented, as it is inside a list item.
//
// This function and `lineAt` below both read the whole prefix of a document, which looks quadratic
// and was twice mistaken for the reason this check is slow: it is not, and the numbers are here so
// that nobody pays for them again. `lineAt` is called *only when a problem is
// reported*, so on a tree whose citations all resolve it is called zero times. `inFence` is called
// only for a match inside a markdown document, which is a small part of the walk. Neither is on the
// main path: a run over this tree is 1.43 s on the build host and about 3 s locally, of which
// roughly half is reading the 33.7 MB of the 6027 scanned files and the rest is the regexes. An
// index of line starts and of fence ends, asked by binary search, was written and measured: the
// report was byte-identical, the wall clock did not move (2.94 s before, 3.04 s after, with 240 ms
// of the "after" being the index build itself), so it was dropped. What that index did buy is the
// red tree -- 487 KB holding 4000 unresolvable citations went from 1.00 s to 0.41 s -- and a red
// tree is a report, not a check. If this ever does need to be fast, the walk is the thing to
// measure, not this.
function inFence(text, index) {
    const fences = (text.slice(0, index).match(/^\s*(?:```|~~~)/gm) || []).length
    return fences % 2 === 1
}

function checkCitations() {
    const files = scannedFiles()
    const byName = new Map()
    for (const file of allFiles()) {
        const name = path.basename(file)
        if (!byName.has(name)) byName.set(name, [])
        byName.get(name).push(file)
    }
    const symbolCitation = new RegExp(
        `(?<![\\w./*-])((?:\.{1,2}\\/|[\\w@-]+\\/)*[\\w-][\\w.-]*\\.(?:${CITATION_EXT}))#([A-Za-z_][\\w.]*(?:::[A-Za-z_][\\w]*)*)`,
        'g',
    )
    const lineCitation = new RegExp(
        `(?<![\\w./*-])((?:\.{1,2}\\/|[\\w@-]+\\/)*[\\w-][\\w.-]*\\.(?:${CITATION_EXT}))\\b:(\\d+)(?:[-–](\\d+))?(?![\\d:])`,
        'g',
    )
    const pathCitation = /(?<![\w./*-])((?:\.{1,2}\/|[\w@-]+\/)*[\w-][\w.-]*\.md)\b/g
    const shorthand = /`:\d+(?:[-–]\d+)?`/g
    const problems = []
    let symbolCitations = 0
    let symbolVerified = 0
    let pathCitations = 0
    const relative = (file) => path.relative(root, file).replace(/\\/g, '/')
    const problem = (file, line, cite, message) => problems.push(`${relative(file)}:${line}: '${cite}': ${message}`)
    const escapeRe = (text) => text.replace(/[.*+?^${}()|[\]\\]/g, '\\$&')
    const textCache = new Map()
    const textOf = (file) => {
        if (!textCache.has(file)) textCache.set(file, fs.readFileSync(file, 'utf8'))
        return textCache.get(file)
    }
    // The declaration's body: the braces a C-like language puts around its members, and the indented
    // lines a Python class has instead -- a first version looked for braces in every language and
    // reported a Python class as one whose body it could not read, which is a red on a symbol that
    // is there. `null` when the declaration has no body here (a forward declaration, `class
    // LoopView;`), which is not evidence either way.
    const braceBlock = (text, from) => {
        const open = text.indexOf('{', from)
        if (open < 0) return null
        let depth = 0
        for (let j = open; j < text.length; j++) {
            if (text[j] === '{') depth++
            else if (text[j] === '}' && --depth === 0) return text.slice(open, j + 1)
        }
        return text.slice(open)
    }
    const pythonBlock = (text, index, matched) => {
        const lineStart = index + (matched.startsWith('\n') ? 1 : 0)
        const lines = text.slice(lineStart).split('\n')
        const indentOf = (line) => line.length - line.trimStart().length
        const base = indentOf(lines[0])
        const body = [lines[0]]
        for (const line of lines.slice(1)) {
            if (line.trim() === '') {
                body.push(line)
                continue
            }
            if (indentOf(line) <= base) break
            body.push(line)
        }
        return body.join('\n')
    }
    // A citation names a symbol the file must still name. The bare last component of a qualified
    // name is not that evidence on its own: `LoopView::stateValueIndex` passed as long as any other
    // struct in the file had a member of that name, which is how a deleted accessor stayed cited.
    // So a qualified name is found when the file writes it as written, or when the last component
    // appears inside the declaration of the class, struct, union or enum its qualifier names.
    const names = (file, symbol) => {
        const text = textOf(file)
        const present = (haystack, name) =>
            new RegExp(`(?<![A-Za-z0-9_])${escapeRe(name)}(?![A-Za-z0-9_])`).test(haystack)
        if (present(text, symbol)) return true
        const parts = symbol.split('::')
        if (parts.length === 1) return false
        const last = parts[parts.length - 1]
        const owner = parts[parts.length - 2]
        const python = path.extname(file).toLowerCase() === '.py'
        const declaration = new RegExp(
            `(?:^|\\n)[ \\t]*(?:template\\s*<[^>\\n]*>[ \\t]*)?(?:class|struct|union|enum(?:\\s+class)?)[ \\t]+${escapeRe(owner)}\\b`,
            'g',
        )
        for (const m of text.matchAll(declaration)) {
            const body = python ? pythonBlock(text, m.index, m[0]) : braceBlock(text, m.index + m[0].length)
            if (body !== null && present(body, last)) return true
        }
        return false
    }
    const decodedOf = (target) => {
        try {
            return decodeURIComponent(target)
        } catch {
            return target
        }
    }
    // A citation that writes a directory which exists, does not hold the file, and is answered by
    // the basename fallback below, is a file that moved out of that directory: the reader who
    // follows it gets nothing. The fallback itself is not narrowed -- a citation written as a bare
    // file name is a style the tree uses everywhere, and 400-odd citations are written that way --
    // so this is the one shape it may not hide: the directory in the citation is real, and the
    // file is somewhere else.
    const misplacedIn = (file, decoded) => {
        const slash = decoded.lastIndexOf('/')
        if (slash <= 0) return null
        const directory = decoded.slice(0, slash)
        const isFile = (candidate) => fs.existsSync(candidate) && fs.statSync(candidate).isFile()
        const exact = [path.resolve(path.dirname(file), decoded), path.resolve(root, decoded)]
        if (exact.some(isFile)) return null
        const isDirectory = (candidate) => fs.existsSync(candidate) && fs.statSync(candidate).isDirectory()
        return [path.resolve(path.dirname(file), directory), path.resolve(root, directory)].some(isDirectory)
    }
    // The exact path first, then a unique basename; a symbol can break a tie between two files that
    // share a basename, which is the one thing a line number used to do.
    const targetOf = (file, decoded, symbol) => {
        const local = path.resolve(path.dirname(file), decoded)
        const fromRoot = path.resolve(root, decoded)
        const isFile = (candidate) => fs.existsSync(candidate) && fs.statSync(candidate).isFile()
        if (isFile(local)) return { target: local }
        if (isFile(fromRoot)) return { target: fromRoot }
        const candidates = byName.get(path.basename(decoded)) ?? []
        if (candidates.length === 1) return { target: candidates[0] }
        // A definition is stronger evidence than a mention: the test file calls `footprintOf`, the
        // runtime file defines it.
        const defines = (candidate, name) => {
            const last = name.split('::').pop()
            const escaped = escapeRe(last)
            return new RegExp(
                `(?:^|\\n)\\s*(?:class|struct|enum(?:\\s+class)?|union)\\s+${escaped}\\b` +
                    `|(?:^|\\n)\\s*[\\w:<>,*&]+\\s+${escaped}\\s*\\(` +
                    `|\\b${escaped}::${escaped}\\s*\\(`,
            ).test(textOf(candidate))
        }
        if (candidates.length > 1 && symbol) {
            const defs = candidates.filter((candidate) => defines(candidate, symbol))
            if (defs.length === 1) return { target: defs[0] }
            const hits = candidates.filter((candidate) => names(candidate, symbol))
            if (hits.length === 1) return { target: hits[0] }
            return { target: null, ambiguous: candidates }
        }
        return { target: null, ambiguous: candidates.length > 1 ? candidates : null }
    }

    for (const file of files) {
        const text = fs.readFileSync(file, 'utf8')
        const markdown = path.extname(file).toLowerCase() === '.md'
        const isProseExample = (index) => {
            let start = index
            // A path inside a URL is not a citation of a file of this repository.
            while (start > 0 && /[\w:/?=&%#+.-]/.test(text[start - 1])) start--
            return /^[a-z][a-z0-9+.-]*:\/\//i.test(text.slice(start, index)) ||
                (markdown && inFence(text, index))
        }
        const lineAt = (index) => text.slice(0, index).split('\n').length

        for (const m of text.matchAll(symbolCitation)) {
            if (isProseExample(m.index) || !isComment(file, text, m.index)) continue
            if (EXTERNAL_CITATIONS.some((prefix) => m[1].startsWith(prefix))) continue
            const decoded = decodedOf(m[1])
            if (decoded.startsWith('tmp/') || RUN_OUTPUTS.has(path.basename(decoded))) continue
            symbolCitations++
            const symbol = m[2]
            const { target, ambiguous } = targetOf(file, decoded, symbol)
            if (!target) {
                problem(
                    file,
                    lineAt(m.index),
                    `${m[1]}#${symbol}`,
                    ambiguous
                        ? `no such file; ${ambiguous.length} files are named '${path.basename(decoded)}' and none names '${symbol}'`
                        : 'no such file',
                )
                continue
            }
            if (names(target, symbol)) {
                symbolVerified++
                if (misplacedIn(file, decoded)) {
                    problem(
                        file,
                        lineAt(m.index),
                        `${m[1]}#${symbol}`,
                        `the file is not in that directory; it is at '${relative(target)}'`,
                    )
                }
                continue
            }
            problem(
                file,
                lineAt(m.index),
                `${m[1]}#${symbol}`,
                `the file exists but does not name '${symbol}'`,
            )
        }

        for (const m of text.matchAll(lineCitation)) {
            if (isProseExample(m.index) || !isComment(file, text, m.index)) continue
            // A bare name that exists nowhere is an example in prose (a diagnostic's example
            // file), not a citation of the tree; a path with a directory, or a missing .md page,
            // is a citation.
            const decoded = decodedOf(m[1])
            if (!decoded.includes('/') && !byName.has(path.basename(decoded))) continue
            problem(
                file,
                lineAt(m.index),
                `${m[1]}:${m[2]}${m[3] === undefined ? '' : `-${m[3]}`}`,
                `names a line; cite '${m[1]}#Symbol' instead`,
            )
        }

        // `path 12–20` and `path 12-20` are line ranges too, and the colon is not what makes them
        // misleading: the numbers move with the edit just the same.
        const bareRange = new RegExp('\\.(?:' + CITATION_EXT + ')`?\\s+(\\d+)\\s*[–-]\\s*(\\d+)', 'g')
        for (const m of text.matchAll(bareRange)) {
            if (isProseExample(m.index) || !isComment(file, text, m.index)) continue
            problem(file, lineAt(m.index), m[0], 'names a line range; cite a symbol instead')
        }

        for (const m of text.matchAll(shorthand)) {
            if (isProseExample(m.index) || !isComment(file, text, m.index)) continue
            problem(file, lineAt(m.index), m[0], 'is a line shorthand; cite a symbol instead')
        }

        for (const m of text.matchAll(pathCitation)) {
            const target = m[1]
            if (EXTERNAL_CITATIONS.some((prefix) => target.startsWith(prefix))) continue
            if (isProseExample(m.index)) continue
            if (!isComment(file, text, m.index)) continue
            const decoded = decodedOf(target)
            if (decoded.startsWith('tmp/') || RUN_OUTPUTS.has(path.basename(decoded))) continue
            const { target: resolved } = targetOf(file, decoded, null)
            if (!resolved) {
                problem(file, lineAt(m.index), target, 'no such file')
                continue
            }
            pathCitations++
            if (misplacedIn(file, decoded)) {
                problem(file, lineAt(m.index), target, `the file is not in that directory; it is at '${relative(resolved)}'`)
            }
        }
    }

    for (const item of problems) console.log(item)
    if (problems.length > 0) {
        console.log(`${problems.length} unverified citation(s)`)
        return 1
    }
    if (symbolCitations + pathCitations === 0) {
        console.log(`no citation in ${files.length} file(s): nothing was checked`)
        return 2
    }
    if (symbolCitations === 0) {
        console.log('no symbol citation: nothing was verified')
        return 2
    }
    console.log(
        `no unverified citation: ${symbolVerified} of ${symbolCitations} symbol citation(s) verified, ` +
            `${pathCitations} path citation(s) across ${files.length} file(s)`,
    )
    return 0
}
if (args.includes('--citations')) {
    process.exit(checkCitations())
}
// The trees `SKIP_DIRS` names are the reason a `--citations` run on a developer's checkout was
// reported as a hang, so "a name in that set is not walked into" is checked here rather than
// promised by the set. This mode writes a tree that is a checkout in miniature -- one page, the
// source file it cites by symbol, another page cited by path -- and one directory per name that
// must not be read, each holding a file whose comment cites a file that does not exist. The run it
// then starts is this script over that tree: a name that leaves `SKIP_DIRS` is a reported citation
// of the missing file (exit 1), and a walk that stops reading real files shows up in the same
// reading, because the count says which files were scanned. Both halves matter: the guard must not
// read a cache, and it must still read the checkout.
//
// The citation in that file is joined from parts, because this script is itself scanned: a literal
// `path#Symbol` on a line that also carries a `//` is a citation of this repository, and the first
// version of this case failed exactly that way -- the guard reported its own test data as an
// unpaid citation, naming the absent source file twice in this file. For the same reason this
// paragraph names no such literal either. One ghost file per name below, and the names are written
// down here rather than read from `SKIP_DIRS`: a list the case derives from the set it tests cannot
// report a name that left that set, which is the one failure it exists for (measured: a first
// version of it built the tree out of `[...SKIP_DIRS]` and stayed green with the set emptied).
const ghostCitation = (marker) =>
    `${marker} cites ${['src/absent', 'c'].join('.')}#Absent and ${['gone/missing', 'md'].join('.')}\n`

const MUST_SKIP = [
    '.git',
    'node_modules',
    'third_party',
    'out',
    'build',
    'tmp',
    'dist',
    'sdks',
    'fixture',
    '.venv',
    'venv',
    '.cache',
    '.ccache',
    '__pycache__',
    'vendor'
]

function selfTestSkipTrees() {
    return MUST_SKIP.map((tree) => [tree, path.join('lib', 'ghost.ts'), ghostCitation('//')])
}

function selfTestSkipDirs() {
    const directory = tempDir('camel-doc-links-skip-')
    const failing = tempDirExitProbe({ fail: 'throw' })
    const failurePathOk = failing.status === 1 && failing.removed
    const write = (relative, text) => {
        const file = path.join(directory, relative)
        fs.mkdirSync(path.dirname(file), { recursive: true })
        fs.writeFileSync(file, text)
    }
    try {
        write('notes.md', '# notes\n\nThe walk reads `src/thing.c#Thing`, and `docs/page.md` is a page.\n')
        write('src/thing.c', 'int Thing(void) { return 0; }\n')
        write('docs/page.md', '# page\n')
        const trees = selfTestSkipTrees()
        for (const [tree, relative, text] of trees) write(path.join(tree, relative), text)

        const run = spawnSync(process.execPath, [fileURLToPath(import.meta.url), '--citations', '--root', directory], {
            encoding: 'utf8'
        })
        const reading = (run.stdout ?? '').trim().split('\n').filter((line) => line !== '')
        const expected =
            'no unverified citation: 1 of 1 symbol citation(s) verified, 1 path citation(s) across 3 file(s)'
        // One line and one count: a problem line means a skipped tree was walked, and a different
        // file count means the three files of the miniature checkout were not all read.
        if (run.status === 0 && reading.length === 1 && reading[0] === expected && failurePathOk) {
            console.log(
                `the ${trees.length} tree(s) a checkout carries and SKIP_DIRS must name were not scanned: ${reading[0]}`
            )
            console.log('a failing child removes its temporary directory: true')
            return 0
        }
        for (const line of reading) console.log(`  ${line}`)
        console.log(
            `the walk read a tree SKIP_DIRS names, or stopped reading a real file: ${run.status}; ` +
                `a failing child removes its temporary directory: ${failurePathOk}`
        )
        return 1
    } finally {
        fs.rmSync(directory, { recursive: true, force: true })
    }
}
if (args.includes('--self-test')) {
    process.exit(selfTestSkipDirs())
}
// The rule the handover index states: a citation names a file and a symbol (`file#Symbol`), never a
// line, because a line moves with every edit. Inside internal/ the line numbers are that day's
// reading and stay; outside it, a line number on a repository source is a citation that will rot.
// The match is deliberately narrow: a path that starts at one of the source roots and ends in a
// position. A `.cml` name with a position is excluded: it is a tool's output or an example program's
// line, and rewriting one would falsify the transcript it is quoted in. Two transcripts made this
// narrow -- a debugger session stepping through `test/cases/tools/debugger/fixtures/folded.cml` and printing its
// own positions, and a timing line from docs/cli.md that names a case file of
// `test/cases/modules/autodiff` with a position after it. (Written this way because the citation check reads
// comments too: a comment that spells either out with a line number is itself an unpaid citation.)
const SOURCE_LINE_CITATION = /(?<![\w/])(?:src|include|modules|stdlib|scripts|test)\/[A-Za-z0-9_./-]*\.(?:cpp|h|hpp|cc|ts|mjs|js|toml|py):\d+/
function checkSourceLineCitations() {
    const files = markdownFiles('docs').filter((f) => !f.includes(`${path.sep}handover${path.sep}`))
    let found = 0
    for (const file of files) {
        const lines = fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n').split('\n')
        lines.forEach((line, index) => {
            const hit = SOURCE_LINE_CITATION.exec(line)
            if (hit === null) return
            found += 1
            console.log(`${path.relative(root, file).split(path.sep).join('/')}:${index + 1}: \`${hit[0]}\` cites a source by line; name the symbol instead (file#Symbol)`)
        })
    }
    if (found > 0) {
        console.log(`${found} source citation(s) outside internal give a line number, which moves with every edit`)
        return 1
    }
    console.log(`no source citation outside internal gives a line number: ${files.length} page(s) checked`)
    return 0
}
if (args.includes('--source-line-citations')) {
    process.exit(checkSourceLineCitations())
}
if (args.includes('--technical-index')) {
    process.exit(checkTechnicalIndex())
}
const explicit = args.filter((a) => !a.startsWith('--'))
const entries = args.includes('--all')
    ? ['.']
    : args.includes('--default-roots') || explicit.length === 0
      ? SCOPE
      : explicit
// A scope entry that does not exist is a stale list, not a clean tree: it used to be dropped
// silently, which is how the guard once reported "no broken links in 0 document(s)".
const missing = entries.filter((entry) => !fs.existsSync(path.resolve(root, entry)))
if (missing.length > 0) {
    for (const entry of missing) console.log(`${entry}: no such file or directory`)
    console.log(`${missing.length} scope entr${missing.length === 1 ? 'y does' : 'ies do'} not exist; refusing to check a smaller tree`)
    process.exit(2)
}
const files = [...new Set(entries.flatMap(markdownFiles))].sort()
// A pass over no document proves nothing, whichever way the scope came out empty.
if (files.length === 0) {
    console.log('no Markdown document in the given scope: nothing was checked')
    process.exit(2)
}
const problems = files.flatMap(check)
for (const p of problems) console.log(p.replace(/\\/g, '/'))
if (problems.length > 0) {
    console.log(`${problems.length} broken link(s) in ${files.length} document(s)`)
    process.exit(1)
}
console.log(`no broken links in ${files.length} document(s)`)
