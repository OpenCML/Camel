#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// One two-line header for every hand-written source file (docs/design/public-repo/README.cn.md,
// section 4.5): the copyright line, the SPDX identifier, one blank line, then the file's own
// responsibility note, exactly as it was written. The root LICENSE carries the licence text, so the
// header does not restate it; git records the author and the date, so the header carries neither,
// and no year, which would have to be edited every January.
//
//   node scripts/headers.mjs --check            report every member file whose header is not the
//                                               canonical two lines; write nothing
//   node scripts/headers.mjs --check --root DIR check the files under DIR (the test fixture);
//                                               membership is decided on paths relative to DIR
//   node scripts/headers.mjs --check --paths - --from REV
//                                               read the listed paths out of commit REV instead of
//                                               the working tree: the push hook judges the files the
//                                               push adds, and the checkout it runs in need not hold
//                                               them -- a seat pushes a batch whose range adds a file
//                                               the tip it stands on does not have yet
//   node scripts/headers.mjs --fix              rewrite an old form into the canonical one; a file
//                                               that is already canonical is not touched, so a
//                                               second run reports that there is nothing to do
//   node scripts/headers.mjs --fix --dry-run    list the files --fix would rewrite, write nothing
//
// What makes the guard red, with the line it prints for each:
//
//   missing      no header at all, and no copyright line anywhere in the first 40 lines;
//   legacy       the old comment block is still there: the MIT text restated, Author, Created,
//                Updated, Supported by, a year;
//   wrong line   line 1 or line 2 is not the canonical text (a year in the copyright line is named
//                separately, because it is the most common way the old form comes back);
//   no blank     the header is not followed by exactly one blank line;
//   came back    an element of the old header sits between the header and the first code line:
//                the MIT restatement, Author, Created, Updated, Supported by, a second SPDX line;
//   undecided    the file has an extension that no rule covers, so the policy has not said whether
//                it is hand-written source; the guard reports it instead of skipping it.
//
// Membership is a path allow/deny list, not a guess: every rule below says why it is on its side.
// The two rules that name a directory read it from the tree being checked (`BLOCK_DIRECTORIES`,
// `LIBRARY_DIRECTORIES`), so the list says which blocks of the layout are product source and not
// where a block happened to stand before or after a move. A file no rule matches is not silently
// skipped; if its extension is not one of the data or document formats in NOT_SOURCE, it is
// reported as undecided.
//
// Exit status: 0 when every member file is canonical, 1 when one is not, 2 when the scope is empty
// or a flag is wrong. A check of nothing is refused, never reported as a pass.

import fs from 'node:fs'
import path from 'node:path'
import { execFileSync } from './lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { isRunnerOutput } from '../test/tools/runner-output.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const SCRIPT_DIR = path.dirname(fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(SCRIPT_DIR, '..')

const COPYRIGHT = 'Copyright (c) the OpenCML Organization'
const SPDX = 'SPDX-License-Identifier: MIT'

// C/C++, Camel and the JavaScript tools share `//`; Python and CMake use `#`; CSS has only block
// comments, so its two lines are each a `/* ... */`.
const CPP_EXT = /\.(?:c|cc|cpp|h|hpp|inl)$/
// `.ts` is the VS Code extension's source. It is hand-written source of the same kind as the .mjs
// scripts, so it is named here rather than left undecided; the policy's four script languages did
// not mention it because the extension was the only place it appears. `.cjs` is named for the same
// reason: it is a CommonJS script a test fixture loads with `--require`, hand-written source of the
// same kind as the `.mjs` fixtures beside it, and leaving it undecided fails the guard on a file
// whose header is canonical. `.tsx` is TypeScript with JSX, named with `.ts`: the promo film's
// Motion Canvas scenes (promo/motion/) are written in it. `.css` is named for the same project: its
// font-face sheet is hand-written source beside those scenes, and it takes the header in CSS's one
// comment form.
const SCRIPT_EXT = /\.(?:js|mjs|cjs|ts|tsx|css|py|cmake)$/

function commentPrefix(ext) {
    if (ext === '.py' || ext === '.cmake') return '#'
    if (ext === '.css') return '/*'
    return '//'
}

// Whether a language has `/* ... */` blocks, so that an old header or a note may be one.
function hasBlocks(c) {
    return c === '//' || c === '/*'
}

function canonicalLines(ext) {
    const c = commentPrefix(ext)
    if (c === '/*') return [`/* ${COPYRIGHT} */`, `/* ${SPDX} */`]
    return [`${c} ${COPYRIGHT}`, `${c} ${SPDX}`]
}

// ---- membership ------------------------------------------------------------------------------

// Which directories hold the product's C/C++ and where the standard library's declarations lie is
// a layout, not a path (docs/design/architecture/layout-map.cn.md): the map gives the product five
// blocks -- `kernel`, `parse`, `compile`, `stdlib/<module>`, `tools` -- and, before the 2026-11-22
// move, the same code stood under the four container directories `src/`, `include/`, `modules/` and
// `stdlib/`. After it every block is under `src/`, so `src` is the one root that covers all five; the
// older spellings stay listed, because a tree of either layout is a tree this check reads. The two
// rules below therefore name no directory: they read the layout the tree being checked has, and the
// tree's answer decides. A move of a block is then a line of the two lists here and not a rewrite of
// a rule. `src/stdlib` is the library root, and it must be named: `src` alone would call every `.cml`
// under the library source, and the 52 declarations would stop being checked while the run stayed
// green (the count said 1640 member files instead of 1692).
const BLOCK_DIRECTORIES = ['src', 'kernel', 'parse', 'compile', 'lib', 'tools', 'bindings', 'include', 'modules']
// `src/stdlib/` after the move, `lib/<module>/` after the layout move, the flat `stdlib/`
// before it. A C/C++ module's native half was `stdlib/<module>/native/` and is `src/stdlib/<module>/`
// now, so the same roots cover it.
const LIBRARY_DIRECTORIES = ['src/stdlib', 'lib', 'stdlib']

/** The directories of `names` the tree at rootDir has, as one alternation; null when it has none. */
function rootsOf(rootDir, names) {
    const present = names.filter((name) => fs.existsSync(path.join(rootDir, name)))
    if (present.length === 0) return null
    return new RegExp(`^(?:${present.join('|')})/`)
}

// A root a tree does not have matches nothing. It is not an error for the library one (a corpus need
// not hold a library, and the `\.cml$` deny rule is then the whole truth about its Camel files).
const NEVER = /^(?!)/
// Set once from the tree being checked, before the first `classify`, and read by the two rules that
// cannot name a directory: a rule is built when this module is loaded, the layout is known later.
let blockRoot = NEVER
let libraryRoot = NEVER
// A rule's `path` is asked `test(rel)`, so a regex and this adapter are the same thing to `classify`.
const AT_BLOCK_ROOT = { test: (rel) => blockRoot.test(rel) }
const AT_LIBRARY_ROOT = { test: (rel) => libraryRoot.test(rel) }

// Ordered: the first matching rule decides. The deny list comes first, because a denied directory
// must win over an extension rule that covers everything (`.py` anywhere is a script, except a test
// case, an example program or a shell helper).
const RULES = [
    // Deny: not ours, not source, or source whose line numbers are part of what it pins.
    {
        path: /^third_party\//,
        member: false,
        reason: 'vendored third-party code; its own authors and licence stay as they are',
    },
    {
        // External code kept for comparison: the classic suites' C++ column is a port of programs
        // that are somebody else's work, and their own comment header carries what it must. The
        // extension is part of the rule so that the suite's `.cml` files keep falling under the
        // Camel rule below, which is the truth about them.
        path: /^benchmarks\/classic\//,
        ext: CPP_EXT,
        member: false,
        reason: 'external code, a ported reference program: its own authors and licence stay as they are, and no SPDX header is added',
    },
    {
        path: /^benchmarks\/rq1\/crosslang\//,
        member: false,
        reason: 'ported reference programs from are-we-fast-yet and The Computer Language Benchmarks Game: their own authors and licences stay as they are',
    },
    {
        path: /^docs\//,
        member: false,
        reason: 'documentation, including the source snippets quoted inside it',
    },
    {
        path: /^examples\//,
        member: false,
        reason: 'a tutorial program a reader is meant to copy; a header is noise there',
    },
    {
        path: /^showcase\//,
        member: false,
        reason: 'the flagship models, which become examples/models/; same reason as examples/',
    },
    {
        path: /^test\/cases\//,
        member: false,
        reason: 'test cases and expected outputs: a header would move the diagnostic line numbers they pin',
    },
    {
        path: /^test\/plans\//,
        member: false,
        reason: 'test plans, plan helpers, golden files and this check own fixture: same reason as test/cases/',
    },
    {
        // A fixture is what a case reads, not source of the product. Its bytes are the input, so a
        // header added here would be a change to the thing under test -- and a case that reads a
        // fixture's first lines would be reading this header instead of its own data. The whole
        // directory is denied rather than the file that needed it, because which fixtures exist is a
        // future case's business and not this list's.
        path: /^test\/fixtures\//,
        member: false,
        reason: "a fixture's bytes are the input under test",
    },
    {
        path: /^hello\.cml$/,
        member: false,
        reason: 'the root program, which moves to examples/',
    },
    {
        path: /\.sh$/,
        member: false,
        reason: 'a shell helper; the policy names four script languages, and this is not one of them',
    },    {
        path: /\.ps1(?:\.example)?$/,
        member: false,
        reason: 'a PowerShell helper of the internal tooling; like the shell helpers, it is not one of the script languages the policy names',
    },
    {
        path: /\.files$/,
        member: false,
        reason: 'a plan-selection fixture: a list of paths the selection reads as data, and a header would change what it reads',
    },
    {
        path: /\.(?:onnx|err|load|pid)$/,
        member: false,
        reason: 'a run artifact (an exported model, a training chain log, its load history or its pid file): read as data, and a header would change what it reads',
    },

    // Allow: C/C++ that ships in the product. One rule, because the blocks are what the layout names
    // and the four container directories of an unmoved tree are the same files: `AT_BLOCK_ROOT` is
    // whichever of the two the tree being checked has, asked once per file.
    {
        path: AT_BLOCK_ROOT,
        ext: CPP_EXT,
        member: true,
        kind: 'C/C++',
        reason: 'the kernel, the parser, the compiler, a standard library module, a tool or the host binding: the product itself',
    },
    {
        path: /^test\/tools\//,
        ext: CPP_EXT,
        member: true,
        kind: 'C/C++',
        reason: 'a C helper of the test tooling (the allocator shim), not a test case',
    },
    {
        path: /^benchmarks\/rq1\/peers\//,
        ext: CPP_EXT,
        member: true,
        reason: 'a peer implementation this repository wrote to time Camel against C or C++: source, and no line number of it is pinned',
    },
    {
        path: /^test\/probe\//,
        ext: CPP_EXT,
        member: true,
        reason: 'a probe program kept to reproduce one reading: source, and no line number of it is pinned',
    },

    // Deny: programs ported from public repositories, kept beside our own harness. Each is somebody
    // else's code and its docstring says where it came from and under what licence; our two lines
    // would claim a file we did not write. The ports are named one by one, not by directory: the
    // harness files in the same directories are ours and do carry the header.
    {
        path: /^benchmarks\/rq3\/capture\/fairseq_beam\.py$/,
        member: false,
        reason: 'ported from facebookresearch/fairseq (commit 3d262bb25690e4eb2e7d3c1309b1e9c406ca4b99), MIT; the docstring carries the source and licence',
    },
    {
        path: /^benchmarks\/rq3\/capture\/mingpt_generate\.py$/,
        member: false,
        reason: 'ported from karpathy/minGPT (commit 37baab71b9abea1b76ab957409a1cc2fbfba8a26), MIT; the docstring carries the source and licence',
    },
    {
        path: /^benchmarks\/rq3\/capture\/odeint_adaptive\.py$/,
        member: false,
        reason: 'ported from rtqichen/torchdiffeq (commit 657943acefa826ef04c025ebeb1ff5e9d60dc268), MIT; the docstring carries the source and licence',
    },
    {
        path: /^benchmarks\/rq3\/capture\/reinforce_loop\.py$/,
        member: false,
        reason: 'ported from pytorch/examples (commit acc295dc7b90714f1bf47f06004fc19a7fe235c4), BSD-3-Clause; the docstring carries the source and licence',
    },

    // Allow: the test-side modules under `test/passes/` -- the pass tests and every module a test
    // imports. They are C++ this repository wrote, so the two lines apply the way they do to the
    // product; nothing pins their line numbers, which is why the cases under `test/cases/` and
    // `test/plans/` are denied above and these are not.
    {
        path: /^test\/passes\//,
        ext: CPP_EXT,
        member: true,
        kind: 'C/C++',
        reason: 'the test-side modules: C++ this repository wrote, and no line number of it is pinned',
    },

    // Allow: the standard library's declarations, in whichever root the tree keeps its library in:
    // `src/stdlib/<module>/` after the move, the flat `stdlib/` before it.
    {
        path: AT_LIBRARY_ROOT,
        ext: /\.cml$/,
        member: true,
        kind: 'Camel',
        reason: 'the standard library: the one place its operators and values are declared',
    },

    // Allow: scripts, in the comment syntax of their language.
    {
        path: /./,
        ext: SCRIPT_EXT,
        member: true,
        kind: 'script',
        reason: 'a hand-written script (.js/.mjs/.cjs/.ts/.tsx/.css/.py/.cmake): build, test, editor, package or promo tooling',
    },

    // Deny: Camel outside the standard library is a program, not the library.
    {
        path: /\.cml$/,
        member: false,
        reason: 'a Camel program (test case, example, benchmark, exemplar, tutorial), not the standard library',
    },
]

// Formats that are data or documents, never hand-written source in a language this policy names.
// A file with one of these extensions that no rule matched is decided: not a member.
const NOT_SOURCE = new Set([
    // An archived patch or diff is evidence of a change, not a file to be edited: a header
    // inside it would stop it applying, and would become part of the thing it records.
    '.patch',
    '.diff',
    '',
    '.md',
    '.txt',
    '.toml',
    // The diagnostic registry is a table edited through the generator that owns its layout; like
    // a plan file it is data in the repository, not source in a language this policy names.
    '.tsv',
    '.json',
    '.jsonl',
    '.yml',
    '.yaml',
    '.npy',
    '.npz',
    '.dot',
    '.scopes',
    '.log',
    // A portable bitmap is the benchmark's reference picture: `.gitattributes` declares `*.pbm`
    // binary, and the file is data in an image format like the `.png` beside it, not source in a
    // language this policy names.
    '.pbm',
    '.png',
    '.jpg',
    '.jpeg',
    '.gif',
    '.svg',
    // A page shell: the promo's renderer page (promo/poc/index.html) is markup that loads the
    // script, a document format like .svg rather than source in a language this policy names.
    '.html',
    '.ico',
    // Brand assets in a moving-image format: a video is not source in any language this policy
    // names, and it is the one such file the repository carries.
    '.mp4',
    // The recorded narration the promo film is cut to (promo/steps/voice.mp3): sound, not source.
    '.mp3',
    // A font is binary data no comment can enter, like the video above: the promo film bundles a
    // derived font beside its scenes (promo/motion/src/fonts/, with its licence in OFL.txt).
    '.ttf',
    '.def',
    '.in',
    '.cmo',
    '.pdf',
    '.bib',
    '.tex',
    '.csv',
    // A captured program output: a run's stdout kept as the evidence a report quotes, not source in a
    // language this policy names, and a comment cannot go into it without changing what it is evidence
    // of. The rule is the suffix and not a directory: a `.out` anywhere is data, wherever it stands.
    '.out',
])

/** Decide one path, relative to the root and separated by forward slashes. */
function classify(rel) {
    for (const rule of RULES) {
        if (!rule.path.test(rel)) continue
        if (rule.ext && !rule.ext.test(rel)) continue
        return { member: rule.member, kind: rule.kind, reason: rule.reason }
    }
    const ext = path.extname(rel).toLowerCase()
    if (NOT_SOURCE.has(ext)) {
        return { member: false, reason: 'a data or document format, not source' }
    }
    return {
        member: false,
        undecided: true,
        reason: `${ext || 'a file with no extension'} is not a language the header rules cover`,
    }
}

// ---- which lines are header, which are note --------------------------------------------------

// The old header after its licence prose begins. A line that matches belongs to the header the
// two-line form replaces; the note never starts with one of these. The guard and the fixer read the
// same list, so "the guard is red" and "the fixer rewrites" cannot disagree.
const TRAILER = [
    /^Copyright \(c\)/i,
    /^SPDX-License-Identifier:/i,
    /^Camel is licensed/i,
    /^This software is licensed/i,
    /^You (?:can|may) use this software/i,
    /^you may not use this software/i,
    /^You may obtain (?:a )?copy/i,
    /^MIT license/i,
    /^\[?https?:\/\/(?:www\.)?opensource\.org\/license\/mit\]?$/i,
    /^THIS SOFTWARE IS PROVIDED/i,
    /^WARRANTIES OF ANY/i,
    /^KIND, EITHER EXPRESS/i,
    /^NON-INFRINGEMENT/i,
    /^MERCHANTABILITY/i,
    /^See the (?:the )?MIT license/i,
    /^See the License for/i,
    /^Author:/i,
    /^Created:/i,
    /^Updated:/i,
    /^Supported by:/i,
    /^Permission is hereby granted/i,
    /^The above copyright notice/i,
    /^copies of the Software/i,
    /^THE SOFTWARE IS PROVIDED/i,
    /^FIT FOR A PARTICULAR PURPOSE/i,
    /^IN NO EVENT SHALL/i,
    /^AUTHORS OR COPYRIGHT/i,
]

function isTrailerMarker(text) {
    return TRAILER.some((re) => re.test(text.trim()))
}

function isHeaderLine(text) {
    return text.trim() === '' || isTrailerMarker(text)
}

// A ` * ...` line without its decoration.
function undecorate(line) {
    return line.replace(/^\s*\*+ ?/, '')
}

// ---- text handling ---------------------------------------------------------------------------

function splitText(text) {
    const bom = text.startsWith('\uFEFF') ? '\uFEFF' : ''
    const body = bom ? text.slice(1) : text
    // The dominant ending, not "contains a CRLF": one stray CRLF used to flip a whole file to CRLF
    // on the way out (a single `\r` in `src/stdlib/transforms/vmap.cpp` rewrote all 857 of its lines),
    // and `.gitattributes` says the tree is LF because the tests compare bytes. A file that is
    // mostly CRLF is still written as CRLF.
    const crlfCount = (body.match(/\r\n/g) || []).length
    const lfCount = (body.match(/\n/g) || []).length - crlfCount
    const crlf = crlfCount > lfCount
    const normalized = body.replace(/\r\n/g, '\n')
    const finalNewline = normalized.endsWith('\n')
    const lines = normalized.split('\n')
    if (finalNewline) lines.pop()
    return { bom, crlf, finalNewline, lines }
}

function joinText({ bom, crlf, finalNewline, lines }) {
    let out = lines.join('\n')
    if (finalNewline) out += '\n'
    if (crlf) out = out.replace(/\n/g, '\r\n')
    return bom + out
}

function stripLeadingBlanks(lines) {
    let k = 0
    while (k < lines.length && lines[k].trim() === '') k++
    return lines.slice(k)
}

// Remove the elements of the old header that came back into the space before the first code line.
// Comment blocks and line comments are read; the first code line ends the sweep. Blank lines stay
// (a note may separate paragraphs); only the markers go, and a block that held nothing else goes
// with them.
function sweepLeadingStale(lines, ext) {
    const c = commentPrefix(ext)
    const out = []
    let i = 0
    while (i < lines.length) {
        const t = lines[i].trim()
        if (t === '') {
            out.push(lines[i])
            i++
            continue
        }
        if (hasBlocks(c) && t.startsWith('/*')) {
            let end = i
            while (end < lines.length && !lines[end].includes('*/')) end++
            if (end >= lines.length) break
            if (end === i) {
                // A comment that opens and closes on one line; its content is the whole line.
                const inner = t.replace(/^\/\*+/, '').replace(/\*+\/$/, '').trim()
                if (!isTrailerMarker(inner)) out.push(lines[i])
                i++
                continue
            }
            // A block with text on the opener or the closer line is a note, never the header: it
            // is kept whole rather than read line by line (its content is not ` * `-prefixed).
            const openerText = lines[i].replace(/^\/\*+/, '').trim()
            const closerText = lines[end].slice(0, lines[end].indexOf('*/')).trim()
            if (openerText !== '' || closerText !== '') {
                out.push(...lines.slice(i, end + 1))
                i = end + 1
                continue
            }
            const kept = lines.slice(i + 1, end)
            // The header ends at the last line that matches a marker: a licence sentence wrapped
            // over several lines continues on lines that match nothing, and only the last marker
            // (Author, Supported by, the warranty clause) tells the header from the note below it.
            let last = -1
            for (let k = 0; k < kept.length; k++) {
                if (isTrailerMarker(undecorate(kept[k]))) last = k
            }
            if (last < 0) {
                out.push(...lines.slice(i, end + 1))
                i = end + 1
                continue
            }
            const note = kept.slice(last + 1)
            while (note.length && undecorate(note[0]).trim() === '') note.shift()
            while (note.length && undecorate(note[note.length - 1]).trim() === '') note.pop()
            if (note.length) out.push(lines[i], ...note, lines[end])
            i = end + 1
            continue
        }
        if (t.startsWith(c)) {
            // A run of line comments is read the same way: a run that starts with a header line is
            // header up to its last marker, and a note that happens to contain one keeps its text.
            let end = i
            while (end < lines.length && lines[end].trim().startsWith(c)) end++
            const run = lines.slice(i, end)
            const content = run.map((line) => line.trim().slice(c.length))
            const first = content.findIndex((line) => isTrailerMarker(line))
            if (first === 0) {
                let last = 0
                for (let k = 0; k < content.length; k++) if (isTrailerMarker(content[k])) last = k
                out.push(...run.slice(last + 1))
            } else {
                for (let k = 0; k < run.length; k++) {
                    if (!isTrailerMarker(content[k])) out.push(run[k])
                }
            }
            i = end
            continue
        }
        break
    }
    out.push(...lines.slice(i))
    return stripLeadingBlanks(out)
}

// Split a file's head into what goes and what stays. `lines` starts at line 1, or at line 2 when
// the file has a shebang (a script keeps its `#!` as line 1). The result is the prelude (code that
// stood above an old header), the note (kept verbatim), and the body below them.
function splitHead(lines, ext) {
    const header = canonicalLines(ext)
    const c = commentPrefix(ext)

    // Already canonical: consume the two lines and the blank line; what follows is read for
    // elements that came back.
    if (lines[0] === header[0] && lines[1] === header[1]) {
        const at = lines[2] === '' ? 3 : 2
        return { prelude: [], note: [], body: sweepLeadingStale(lines.slice(at), ext) }
    }

    const copyrightAt = lines.findIndex((line, index) => index < 40 && /Copyright \(c\)/.test(line))
    if (copyrightAt < 0) {
        return { prelude: [], note: [], body: sweepLeadingStale(lines, ext) }
    }

    // The block that holds the old header: the nearest `/*` above the copyright line, provided that
    // only comment decoration stands between the two.
    let open = -1
    for (let k = copyrightAt - 1; k >= 0; k--) {
        const t = lines[k].trim()
        if (t.startsWith('/*')) {
            open = k
            break
        }
        if (t === '' || t.startsWith('*')) continue
        break
    }

    if (open < 0) {
        // A header that is not a block comment (a `//` line, say): drop the contiguous run of
        // header lines from the copyright line and keep everything else.
        let last = copyrightAt
        for (let k = copyrightAt + 1; k < lines.length && isHeaderLine(lines[k]); k++) {
            if (lines[k].trim() !== '') last = k
        }
        return {
            prelude: lines.slice(0, copyrightAt).filter((line) => line.trim() !== ''),
            note: [],
            body: stripLeadingBlanks(lines.slice(last + 1)),
        }
    }

    let close = -1
    for (let k = copyrightAt + 1; k < lines.length; k++) {
        if (lines[k].includes('*/')) {
            close = k
            break
        }
    }
    if (close < 0) close = lines.length - 1

    // The note may be the tail of the header block: everything after the last licence line. The
    // last marker, not the first non-marker, ends the header, because a wrapped licence sentence
    // continues on lines that match nothing (see sweepLeadingStale).
    const inside = lines.slice(open + 1, close)
    let last = -1
    for (let k = 0; k < inside.length; k++) {
        if (isTrailerMarker(undecorate(inside[k]))) last = k
    }
    const noteInside = last >= 0 ? inside.slice(last + 1) : inside
    while (noteInside.length && undecorate(noteInside[noteInside.length - 1]).trim() === '') {
        noteInside.pop()
    }

    const prelude = lines.slice(0, open).filter((line) => line.trim() !== '')
    let after = lines.slice(close + 1)

    // The note may also be the block below the header: a comment block or a run of line comments,
    // taken verbatim.
    let noteOutside = []
    let s = 0
    while (s < after.length && after[s].trim() === '') s++
    if (s < after.length) {
        const first = after[s].trim()
        if (hasBlocks(c) && first.startsWith('/*')) {
            let end = s
            while (end < after.length && !after[end].includes('*/')) end++
            if (end < after.length) {
                noteOutside = after.slice(s, end + 1)
                after = after.slice(end + 1)
            }
        } else if (first.startsWith(c)) {
            let end = s
            while (end < after.length && after[end].trim().startsWith(c)) end++
            noteOutside = after.slice(s, end)
            after = after.slice(end)
        }
    }

    const note = []
    if (noteInside.length) note.push(lines[open], ...noteInside, lines[close])
    if (noteOutside.length) {
        const swept = sweepLeadingStale(noteOutside, ext)
        if (swept.length) note.push(...swept)
    }

    return { prelude, note, body: stripLeadingBlanks(after) }
}

/**
 * The canonical form of one file. A canonical file comes back unchanged, byte for byte.
 * @param {string} text
 * @param {string} ext
 * @returns {string}
 */
function canonicalText(text, ext) {
    const file = splitText(text)
    let lines = file.lines
    let shebang = null
    if (lines[0]?.startsWith('#!')) {
        shebang = lines[0]
        lines = lines.slice(1)
    }

    const head = splitHead(lines, ext)
    const out = []
    if (shebang) out.push(shebang)
    out.push(...canonicalLines(ext), '')
    if (head.note.length) out.push(...head.note, '')
    if (head.prelude.length) out.push(...head.prelude, '')
    out.push(...head.body)
    if (!head.note.length && !head.prelude.length && !head.body.length) out.pop()

    return joinText({ ...file, lines: out })
}

// ---- what is wrong, in words -----------------------------------------------------------------

// The old-header elements that stand between the canonical header and the first code line.
function staleElements(lines, ext) {
    const c = commentPrefix(ext)
    const found = []
    let i = 0
    while (i < lines.length) {
        const t = lines[i].trim()
        if (t === '') {
            i++
            continue
        }
        if (hasBlocks(c) && t.startsWith('/*')) {
            let end = i
            while (end < lines.length && !lines[end].includes('*/')) end++
            if (end >= lines.length) break
            if (end === i) {
                const inner = t.replace(/^\/\*+/, '').replace(/\*+\/$/, '').trim()
                if (isTrailerMarker(inner)) found.push({ index: i, text: inner })
                i++
                continue
            }
            for (let k = i + 1; k < end; k++) {
                const content = undecorate(lines[k]).trim()
                if (isTrailerMarker(content)) found.push({ index: k, text: content })
            }
            i = end + 1
            continue
        }
        if (t.startsWith(c)) {
            const content = t.slice(c.length).trim()
            if (isTrailerMarker(content)) found.push({ index: i, text: content })
            i++
            continue
        }
        break
    }
    return found
}

const YEAR = /(?:^|\D)(?:19|20)\d{2}(?:\D|$)/

function describe(text, ext) {
    const file = splitText(text)
    const lines = file.lines
    const at = lines[0]?.startsWith('#!') ? 1 : 0
    const header = canonicalLines(ext)
    const copyrightAt = lines.findIndex((line, index) => index < 40 && /Copyright \(c\)/.test(line))
    if (copyrightAt < 0) return ['missing the two-line header (there is no copyright line)']

    const problems = []
    const first = lines[at] ?? ''
    if (first !== header[0]) {
        if (first.trim().startsWith('/*') || first.trim().startsWith('*')) {
            problems.push(
                `legacy header: an old comment block starts at line ${at + 1}, and the copyright line is line ${copyrightAt + 1}`
            )
        } else {
            problems.push(
                `header line ${at + 1} is "${first}" (expected "${header[0]}")` +
                    (YEAR.test(first) ? '; a header line carries a year' : '')
            )
        }
    }
    if (lines[at + 1] !== header[1]) {
        problems.push(`header line ${at + 2} is "${lines[at + 1] ?? ''}" (expected "${header[1]}")`)
    }
    if (lines[at] === header[0] && lines[at + 1] === header[1]) {
        if (lines[at + 2] !== '') {
            problems.push(
                `the header is not followed by a blank line (line ${at + 3} is "${lines[at + 2] ?? ''}")`
            )
        } else if (lines[at + 3] === '') {
            problems.push(`the header is followed by more than one blank line (line ${at + 4})`)
        }
        for (const element of staleElements(lines.slice(at + 3), ext)) {
            problems.push(
                `line ${at + 4 + element.index} "${element.text}" is an element of the old header that came back`
            )
        }
    }
    return problems.length ? problems : ['the two-line header is not in the canonical form']
}

// ---- listing the files -----------------------------------------------------------------------

function fail(code, message) {
    console.error(`headers: ${message}`)
    process.exit(code)
}

// The tracked files of a checkout: what the repository is, without build output or scratch files.
function collectTracked(root) {
    let raw
    try {
        raw = execFileSync('git', ['ls-files', '-z'], {
            cwd: root,
            encoding: 'utf8',
            maxBuffer: 512 * 1024 * 1024,
        })
    } catch (error) {
        fail(2, `cannot list the tracked files of ${root} (is it a git checkout?): ${error.message.split('\n')[0]}`)
    }
    return raw.split('\u0000').filter(Boolean).sort()
}

// `--root` walks the tree, so a fixture that was never added to an index can be checked too. It
// never walks a tree a run writes: those are not part of a checkout, and with `--root .` on a used
// worktree they are hundreds of thousands of files (test/tools/runner-output.mjs is the one
// definition of which trees those are).
function collectWalked(root) {
    const files = []
    const skipped = new Set(['.git', 'node_modules', 'out', 'build'])
    const visit = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            const full = path.join(dir, entry.name)
            if (entry.isDirectory()) {
                if (skipped.has(entry.name) || isRunnerOutput(full, root)) continue
                visit(full)
            } else if (entry.isFile()) {
                files.push(path.relative(root, full).split(path.sep).join('/'))
            }
        }
    }
    visit(root)
    return files.sort()
}

// ---- command line ----------------------------------------------------------------------------

const USAGE = `usage: node scripts/headers.mjs --check|--fix [--root DIR] [--dry-run] [--paths -|FILE] [--from REV]

  --check     report every member file whose header is not canonical; write nothing; exit 1
  --fix       rewrite an old header into the canonical two lines; idempotent
  --root DIR  check the files under DIR instead of the tracked files of this checkout
  --paths -|FILE
              check only the paths listed in FILE, or on stdin when "-", one a line: the push
              hook asks about the files one push adds, and the rules below stay the same ones
  --from REV  with --check: read those paths out of commit REV instead of the working tree, in one
              \`git cat-file --batch\`. A path REV does not hold is refused: an answer that was not
              read is not a pass. Without it the working tree is read, which is what --fix writes
  --dry-run   with --fix: list the rewrites, write nothing
  --help      this text

A member file is a hand-written source file: C/C++ in the product's blocks -- src/kernel/, src/parse/,
src/compile/, src/stdlib/, tools/ and src/bindings/python/ in the layout docs/design/architecture/layout-map.cn.md gives
(kernel, parse, compile, src/stdlib/<module>, tools, plus the host binding), or src/, include/, modules/ and
tools/ in the tree before that move -- and the standard library's .cml in whichever root the tree
keeps it (src/stdlib/, or the flat stdlib/), plus .js/.mjs/.cjs/.ts/.tsx/.css/.py/.cmake scripts everywhere
except the denied trees (third_party/, docs/, examples/, showcase/, test/cases/, test/plans/). Which
of those directories a tree has is read from the tree; a tree with none of them is refused.

The guard is red for a missing header, a header line that is not the canonical text, a year in a
header line, a header that is not followed by one blank line, an element of the old header that
came back (MIT restatement, Author, Created, Updated, Supported by, a second SPDX line), and a
source file whose extension no rule covers (undecided).`

function summary(counts) {
    return `C/C++ ${counts['C/C++']}, Camel ${counts.Camel}, scripts ${counts.script}`
}

/**
 * The paths a `--paths -|FILE` run checks, in the one spelling the rules are asked in: repository
 * relative, forward slashes, as `git diff --name-only` writes them.
 *
 * A push can add more files than a command line carries on Windows, so the list arrives on stdin or
 * in a file, one path a line. A path naming something outside the tree is refused rather than
 * dropped: a subset check that quietly checked nothing would read like a pass.
 */
function readPaths(source) {
    let text
    if (source === '-') {
        text = fs.readFileSync(0, 'utf8')
    } else {
        if (!fs.existsSync(source)) fail(2, `--paths ${source} is not a file`)
        text = fs.readFileSync(source, 'utf8')
    }
    const seen = new Set()
    const list = []
    for (const line of text.split(/\r?\n/)) {
        const rel = line.trim().replace(/\\/g, '/').replace(/^\.\//, '')
        if (!rel) continue
        if (rel.startsWith('/') || rel.split('/').includes('..')) {
            fail(2, `--paths names "${rel}", which is not a path under the root`)
        }
        if (seen.has(rel)) continue
        seen.add(rel)
        list.push(rel)
    }
    return list
}

/**
 * The text of every path, read out of one commit rather than off the disk: the files a push adds
 * are in the commit being pushed, and the checkout the hook runs in need not hold them.
 *
 * One `git cat-file --batch` answers the whole list: a push can add more files than makes one
 * process a file reasonable, and the batch form is the one that reads a list. A path the commit does
 * not hold, or holds as something other than a file, is left out of the map; the caller refuses that
 * rather than passing it, because a read that found nothing is not a file that carries its header.
 */
function readCommitted(rootDir, rev, rels) {
    const keys = rels.map((rel) => `${rev}:${rel}`)
    if (keys.length === 0) return new Map()
    const out = execFileSync('git', ['-C', rootDir, 'cat-file', '--batch'], {
        input: keys.map((key) => `${key}\n`).join(''),
        maxBuffer: 256 * 1024 * 1024,
    })
    const texts = new Map()
    let at = 0
    for (let i = 0; i < rels.length; i++) {
        const end = out.indexOf(0x0a, at)
        if (end === -1) fail(2, `--from ${rev}: the answer for "${rels[i]}" ended before its header`)
        const head = out.subarray(at, end).toString('utf8')
        at = end + 1
        if (/(?: missing| ambiguous)$/.test(head)) continue
        const [, type, size] = head.split(' ')
        const length = Number(size)
        if (type !== 'blob' || !Number.isFinite(length)) continue
        texts.set(rels[i], out.subarray(at, at + length).toString('utf8'))
        at += length + 1
    }
    return texts
}

function resolveCommit(rootDir, rev) {
    try {
        return execFileSync('git', ['-C', rootDir, 'rev-parse', '--verify', '--quiet', `${rev}^{commit}`], {
            encoding: 'utf8',
        }).trim()
    } catch (error) {
        fail(2, `--from ${rev} is not a commit of ${rootDir}; the content to read has to be there`)
    }
}

function main(argv) {
    const args = argv.slice(2)
    let mode = null
    let root = null
    let dryRun = false
    let paths = null
    let from = null
    for (let i = 0; i < args.length; i++) {
        const arg = args[i]
        if (arg === '--check' || arg === '--fix') {
            if (mode) fail(2, 'give exactly one of --check and --fix')
            mode = arg.slice(2)
        } else if (arg === '--root') {
            root = args[++i]
            if (!root) fail(2, '--root needs a directory')
        } else if (arg === '--paths') {
            paths = args[++i]
            if (!paths) fail(2, '--paths needs "-" or a file')
        } else if (arg === '--from') {
            from = args[++i]
            if (!from) fail(2, '--from needs a commit')
        } else if (arg === '--dry-run') {
            dryRun = true
        } else if (arg === '--help' || arg === '-h') {
            console.log(USAGE)
            return
        } else {
            fail(2, `unknown argument "${arg}" (see --help)`)
        }
    }
    if (!mode) fail(2, 'give --check or --fix (see --help)')
    if (dryRun && mode !== 'fix') fail(2, '--dry-run only means something with --fix')
    if (from && mode !== 'check') {
        fail(2, '--from names a commit to read; --fix writes the working tree, so the two ask different trees')
    }

    const rootDir = root ? path.resolve(root) : REPO_ROOT
    if (!fs.existsSync(rootDir) || !fs.statSync(rootDir).isDirectory()) {
        fail(2, `"${root}" is not a directory`)
    }
    const relPaths = paths ? readPaths(paths) : root ? collectWalked(rootDir) : collectTracked(rootDir)

    // The layout of the tree being checked, read once and before the first `classify`. A tree with
    // none of the block directories is neither layout, and reading it as one with no member files
    // would be a pass over nothing.
    const blocks = rootsOf(rootDir, BLOCK_DIRECTORIES)
    if (!blocks) {
        fail(
            2,
            `${rootDir} has none of ${BLOCK_DIRECTORIES.join(', ')}: it is neither the layout the layout map ` +
                'describes nor the one before it, so which files are product source is not a question it answers'
        )
    }
    blockRoot = blocks
    libraryRoot = rootsOf(rootDir, LIBRARY_DIRECTORIES) ?? NEVER

    const members = []
    const undecided = []
    for (const rel of relPaths) {
        const decision = classify(rel)
        if (decision.undecided) undecided.push({ rel, reason: decision.reason })
        else if (decision.member) members.push({ rel, kind: decision.kind })
    }
    if (members.length === 0) {
        // A subset that matched no member file is a pass over the list it was given: the files a
        // push adds are allowed to be all test cases, all documents or all fixtures. The whole-tree
        // run keeps the refusal, where an empty answer means the rules and the tree disagree.
        if (paths) {
            console.log(`headers: nothing to check: none of the ${relPaths.length} path(s) given is a member file`)
            return
        }
        fail(2, `no member file under ${rootDir}; refusing to report an empty check as a pass`)
    }

    const byKind = { 'C/C++': 0, Camel: 0, script: 0 }
    for (const member of members) byKind[member.kind]++

    if (mode === 'fix') {
        const rewritten = { 'C/C++': 0, Camel: 0, script: 0 }
        for (const member of members) {
            const abs = path.join(rootDir, member.rel)
            const before = fs.readFileSync(abs, 'utf8')
            const after = canonicalText(before, path.extname(member.rel).toLowerCase())
            if (after === before) continue
            if (dryRun) console.log(`would fix  ${member.rel}  (${member.kind})`)
            else {
                fs.writeFileSync(abs, after, 'utf8')
                console.log(`fixed  ${member.rel}  (${member.kind})`)
            }
            rewritten[member.kind]++
        }
        const total = rewritten['C/C++'] + rewritten.Camel + rewritten.script
        if (total === 0) {
            console.log(`headers: nothing to do: ${members.length} member files already carry the two-line header`)
        } else if (dryRun) {
            console.log(`headers: ${total} files would be rewritten (${summary(rewritten)})`)
        } else {
            console.log(`headers: ${total} files rewritten (${summary(rewritten)})`)
        }
        return
    }

    const wrong = []
    // The tree the files are read from: the commit this run was told to judge, or the working tree.
    // The push hook judges what its range adds, and the seat that pushes stands on the tip that range
    // is measured from, so a file added by the push is in the commit and not on the seat's disk.
    const committed = from ? readCommitted(rootDir, resolveCommit(rootDir, from), members.map((member) => member.rel)) : null
    if (committed) {
        const missing = members.filter((member) => !committed.has(member.rel)).map((member) => member.rel)
        if (missing.length > 0) {
            fail(
                2,
                `--from ${from} does not hold ${missing.join(', ')}; the paths given have to be in the commit ` +
                    'this run reads, and an answer that was not read is not a pass'
            )
        }
    }
    for (const member of members) {
        const text = committed ? committed.get(member.rel) : fs.readFileSync(path.join(rootDir, member.rel), 'utf8')
        const ext = path.extname(member.rel).toLowerCase()
        if (canonicalText(text, ext) === text) continue
        wrong.push({ rel: member.rel, problems: describe(text, ext) })
    }

    for (const file of wrong) for (const problem of file.problems) console.log(`${file.rel}: ${problem}`)
    for (const entry of undecided) console.log(`${entry.rel}: undecided: ${entry.reason}`)

    if (wrong.length === 0 && undecided.length === 0) {
        console.log(
            `headers: every one of ${members.length} member files carries the two-line header (${summary(byKind)})`
        )
        printGuardCount('headers', 0)
        return
    }
    if (wrong.length) {
        console.log(
            `headers: ${wrong.length} of ${members.length} member files have a header that is not canonical (${summary(byKind)})`
        )
    }
    if (undecided.length) {
        console.log(`headers: ${undecided.length} files are undecided; name the language in the rules or deny it`)
    }
    // The two lists are one debt: a header that is not canonical and a file whose language nobody
    // named are both a file the rule cannot pass. The sentence states the total, and the line below
    // carries it in the shape the gate and `scripts/guards.mjs` parse.
    const debt = wrong.length + undecided.length
    console.log(`headers: ${debt} file(s) the rule cannot pass (${wrong.length} not canonical, ${undecided.length} undecided)`)
    printGuardCount('headers', debt)
    process.exit(1)
}

main(process.argv)
