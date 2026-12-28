#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Every file this tree regenerates, compared byte for byte with what its generator produces now.
//
// A declaration is written once and read by several files that are generated from it. Editing the
// declaration moves the copy under the editor's hands; the others keep the shape of the declarations
// as they were, and nothing about them looks wrong. So this check re-runs the generators and
// compares the file each one would write with the copy in the tree.
//
// Nothing under the tree is opened for writing. The generators run against a throwaway copy of the
// inputs they read (SHADOW_DIRS, SHADOW_FILES below) in the system temporary directory, so a
// generator cannot reach the tree even by writing blindly, and a comparison cannot be mistaken for
// an edit. The copy is deleted at the end; `--keep` leaves it, which is what a run whose result needs
// looking at wants.
//
// Every artifact carries the command that regenerates it, and the line this check prints for it
// carries that command, because a red line that does not say how to fix itself is a line somebody
// deletes.
//
// An artifact belongs to one gate. The AST golden is not regenerated here: recording it runs a
// build, and `scripts/check-ast-hashes.mjs` is the gate that reads it. This check lists it and prints
// who owns it and what that gate reported in the same run, rather than reading it a second time. Two
// gates reading one file look like two pieces of evidence and are one, and the second reading costs a
// whole corpus to agree with the first. So the summary says "4 compared, 1 owned by gate 8": the
// artifact is accounted for, and the gate that can go red about it is the one that does. A gate that
// never goes green because it took on work it cannot do is a gate people learn to skip.
//
// The pointer carries a state, not an exit number. `check-ast-hashes` exits 2 when it could not take a
// reading (no `camel-parsecheck`, no `python3`), and a summary saying "4 of 5 ... the tree agrees"
// beside "gate 8 exits 2 in this run" reads as coverage of five files when the fifth was opened by
// nobody. So the owner's report is read as one of: read and agrees, read and stale, could not read,
// did not run -- and the summary says in words which, naming the artifact as NOT READ rather than
// leaving a reader to infer it from a number. The exit code is unchanged: the artifact's own gate is
// the one that goes red about it.
//
// The two generators are not independent, and the order they run in is not free: the signatures
// catalogue is generated from the standard library page, so the page is regenerated first and the
// catalogue in the copy reads the fresh one. One edited declaration therefore moves the page and the
// catalogue built from it, and a run names both -- one cause with two consequences, not one finding
// reported twice. Suppressing either would leave a stale file unnamed.
//
// Exit status: 0 when every artifact that belongs to this gate agrees with its generator (the ones it
// names but does not own are printed as such and are not part of that count); 1 when one or more are
// stale, with the summary naming the commands in the order they must run; 2 when nothing was compared
// or a comparison could not be made, with what stopped it. A run that compared nothing is not a pass.
//
// Two ways of comparing nothing are said in different words on purpose. A generator that failed is a
// run that did not produce a comparison. A copy that is short a file the generator needs is this check
// being unable to run at all, and its words are `cannot run: missing <path>`, naming the piece: a
// reader told "a run that did not produce a comparison has no stale count to report" goes looking for
// a generator bug, and the thing that is broken is the gauge.
//
//   node scripts/check-generated.mjs            # compare every artifact this machine can regenerate
//   node scripts/check-generated.mjs --keep     # the same, leaving the temporary copy behind
//   node scripts/check-generated.mjs --list     # the list and the commands, and nothing run

import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from './lib/child-process.mjs'
import { tempDir } from './lib/temp-dir.mjs'
import { tempDirExitProbe } from './lib/temp-dir-probe.mjs'
import { fileURLToPath } from 'node:url'

const NAME = 'check-generated'
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

// A source root in either layout: `src/` after the move, the tree's own top level before it. The
// generators read wherever the tree kept the thing, so the copy carries whichever exists. Naming
// both and filtering is what keeps this file honest through a move: a list that named only one
// layout would find nothing, and a copy of nothing compares equal to nothing.
const SOURCE_ROOTS = ['src', '.'].filter((dir) => fs.existsSync(path.join(ROOT, dir, 'stdlib')))
const SOURCE_ROOT = SOURCE_ROOTS[0]

// The library in either layout: `lib/` after the move, `stdlib/` before it. The generator reads
// whichever the tree has, so the copy carries whichever exists.
const LIBRARY_DIRS = ['lib', 'stdlib']
    .map((dir) => path.join(SOURCE_ROOT, dir))
    .filter((dir) => fs.existsSync(path.join(ROOT, dir)))

// What the node generators read. A directory is copied whole, so a module or a source file added
// to it is read by the next run without this list naming it; a file is named where copying the
// directory around it would carry the rest of the tree for nothing. A generator that grows an input
// outside these entries fails as this check being unable to run, and the line names the file
// (`cannot run: missing <path>`) instead of reporting a comparison it never made.
const SHADOW_DIRS = [
    ...LIBRARY_DIRS,
    path.join(SOURCE_ROOT, 'parse'),
    // The generators live here, with the helpers they import and the scripts they spawn:
    // `stdlib-reference.mjs` imports `./lib/child-process.mjs` and `./install-stamp.mjs`, and that one
    // runs `build-info.js`, which needs `common.js` beside it. Copied whole rather than named a file at
    // a time, because a list of files goes stale the next time a generator grows an import -- and the
    // run then stops on a copy it cannot complete instead of reporting the tree's state.
    'scripts',
    // The pass kernel tables are collected from every `.cpp` and `.h` under the kernel and the
    // standard library. The library's whole tree is what LIBRARY_DIRS copies (`stdlib/`, the `.cml`
    // sources and the C++ beside them); the kernel's is not, and a source file the copy left out
    // would be a table with fewer kernels in it -- a comparison that looks like a stale file and is
    // a short copy. The copy is also where the generator writes the tables.
    path.join(SOURCE_ROOT, 'kernel'),
    // The generators' own shared modules. A generator script is copied as one file
    // (`SHADOW_FILES`), and today all three generators import `./lib/child-process.mjs` from beside
    // themselves: without this entry the copy holds the scripts and not the module they load, and
    // every one of them stops at its first import instead of generating anything. Copied as the
    // directory rather than file by file, so a helper added under `scripts/lib` is read by the next
    // run without this list naming it.
    'scripts/lib',
]
const SHADOW_FILES = [
    'docs/stdlib-reference.md',
    'docs/reference/camel-for-ai.md',
    'docs/reference/camel-for-ai-diagnostics.md',
    'docs/reference/camel-for-ai-stdlib-signatures.md',
    'docs/reference/lexical.cn.md',
    'test/tools/camel-arg.mjs',
]

// The generators and the artifacts compared come from scripts/generated-files.json, the one record of
// what this tree generates. An entry with a `from` field is compared here, in the order the list
// gives (the signatures catalogue reads the page the stdlib generator has just written, so the page
// comes first). A command that appears on several entries is one generator, run once, producing all
// of them. A record that cannot be read, or that names a command this gate cannot run, stops the
// check; it does not fall back to a shorter list.
const COUNTERS = {
    entries: (text) => `${(text.match(/^#### /gm) || []).length} entries`,
    names: (text) =>
        `${[...text.matchAll(/— (\d+) name\(s\)/g)].reduce((total, found) => total + Number(found[1]), 0)} names`,
}

function readRecord() {
    const stop = (why) => {
        console.log(`[${NAME}] scripts/generated-files.json: ${why}`)
        process.exit(2)
    }
    let list
    try {
        list = JSON.parse(fs.readFileSync(path.join(ROOT, 'scripts', 'generated-files.json'), 'utf8')).generated
    } catch (error) {
        return stop(`cannot be read: ${error.message}`)
    }
    const compared = (Array.isArray(list) ? list : []).filter((one) => one && typeof one.from === 'string')
    if (compared.length === 0) stop('no entry has a `from` field, so there is nothing to compare')
    const regenerations = []
    const artifacts = []
    for (const one of compared) {
        if (typeof one.file !== 'string' || typeof one.regenerate !== 'string') {
            stop('an entry with `from` needs `file` and `regenerate`')
        }
        const words = one.regenerate.split(/\s+/)
        if (words[0] !== 'node' || words.length < 2) stop(`${one.file}: \`${one.regenerate}\` is not a \`node <script> ...\` command`)
        if (one.count !== undefined && !COUNTERS[one.count]) stop(`${one.file}: unknown count '${one.count}'`)
        let regeneration = regenerations.find((each) => each.command === one.regenerate)
        if (!regeneration) {
            regeneration = { script: words[1], argv: words.slice(2), command: one.regenerate, produces: [] }
            regenerations.push(regeneration)
        }
        regeneration.produces.push(one.file)
        artifacts.push({ rel: one.file, command: one.regenerate, from: one.from, count: COUNTERS[one.count] })
    }
    return { regenerations, artifacts }
}

const { regenerations: REGENERATIONS, artifacts: ARTIFACTS } = readRecord()

// The generated artifacts this gate does not read, with the gate that does. They are listed rather
// than left out: a list that holds only what this run reads reads as a cover of everything.
const OWNED = [
    {
        rel: 'test/plans/feat/parse/golden/ast_hashes.txt',
        gate: 8,
        owner: 'node scripts/check-ast-hashes.mjs',
        needs: 'a build of this tree, for `camel-parsecheck`',
        re_record:
            'internal/tools/camel-remote.ps1 -Path <this tree> -Plan test/plans/feat/parse -UpdateAstHashes',
    },
]

// The exit a gate that ran earlier reported, when `scripts/gates.mjs` started this run: it hands each
// gate the exits of the gates before it, so the pointer below can carry a reading instead of a guess.
// A direct run has no such reading and says so; it does not borrow one. A value that is set but
// does not parse is a broken environment, and stops the run with the value it held.
function gateExit(number) {
    const handed = process.env.CAMEL_GATES_EXITS
    if (!handed) return undefined
    let exits
    try {
        exits = JSON.parse(handed)
    } catch (error) {
        console.error(`[${NAME}] CAMEL_GATES_EXITS does not parse as JSON (${error.message}): ${JSON.stringify(handed)}`)
        process.exit(2)
    }
    if (!Array.isArray(exits)) {
        console.error(`[${NAME}] CAMEL_GATES_EXITS is not a JSON array: ${JSON.stringify(handed)}`)
        process.exit(2)
    }
    const found = exits.find((entry) => entry && entry.number === number)
    return found ? found.code : undefined
}

/**
 * How the gate that owns an artifact closed in this run, split into the half that matters: did it take
 * a reading of the artifact, and what did it say about it?
 *
 * `check-ast-hashes` closes 0 when every line it read is the line the record holds, 1 when some line
 * is stale (a reading, and a red), and 2 when it could not take a reading at all -- no
 * `camel-parsecheck`, no `python3`, a golden it cannot open. A number alone ("gate 8 exits 2 in this
 * run") is a fact about a process, and a reader had to know, from another file, that 2 means "nothing
 * was read". The summary below said "the tree agrees" beside it, so on a machine where gate 8 cannot
 * start the pointer line and the green summary composed into a coverage sentence about a file neither
 * gate had opened (measured: no `python3` on the machine, gate 8 exit 2, gate 10 exit 0,
 * and its summary read "4 of 5 ... the tree agrees"). `read` is that half, and the words say which of
 * the four closes this was.
 */
function ownerState(number) {
    const code = gateExit(number)
    if (code === undefined) {
        return { read: false, words: `gate ${number} did not run in this run, so nothing read it` }
    }
    if (code === null) {
        return { read: false, words: `gate ${number} was killed by a signal in this run, so it did not read it` }
    }
    if (code === 0) return { read: true, words: `gate ${number} read it and reports it agrees (exit 0 in this run)` }
    if (code === 1) return { read: true, words: `gate ${number} read it and reports it stale (exit 1 in this run)` }
    // 2 is this project's "a run that could not take a reading" for every checker that has one, and
    // any other code is not a reading either: neither may be counted as coverage.
    return {
        read: false,
        words: `gate ${number} could not take a reading (exit ${code} in this run), so nothing read it`,
    }
}

function usage(message) {
    if (message) console.log(`[${NAME}] ${message}`)
    console.log(
        'usage: node scripts/check-generated.mjs [--keep] [--list]\n' +
            '  --keep   leave the temporary copy of the generators\' inputs behind, and say where\n' +
            '  --list   the artifacts, the command for each, and nothing run',
    )
    process.exit(2)
}

function copyInto(shadow, rel) {
    const source = path.join(ROOT, rel)
    const target = path.join(shadow, rel)
    if (!fs.existsSync(source)) return { rel, problem: `${rel}: the tree does not have it` }
    fs.mkdirSync(path.dirname(target), { recursive: true })
    fs.cpSync(source, target, { recursive: true })
    return null
}

function makeShadow(keep) {
    const shadow = tempDir(`${NAME}-`, { keep })
    const missing = []
    for (const rel of SHADOW_DIRS.concat(SHADOW_FILES)) {
        const problem = copyInto(shadow, rel)
        if (problem) missing.push(problem)
    }
    return { shadow, missing }
}

/**
 * The piece of the copy a generator said it could not find, as a path inside the copy, or null when
 * its output names none. Node names a module it cannot resolve as a `file://` URL or as a path after
 * `Cannot find module`, and a generator that opens an input by hand names it after `ENOENT`; a path
 * the copy does have is not the missing piece (the loader names the importing file too), so it is
 * passed over. This is the difference between a comparison that was not made and a gauge that cannot
 * run: the copy being short a file is the second, however loudly the generator prints it.
 */
function missingFromCopy(output, shadow) {
    const candidates = []
    for (const found of output.matchAll(/file:\/\/[^\s'")]+/g)) {
        try {
            candidates.push(fileURLToPath(found[0]))
        } catch {
            /* a URL that is not a path this platform can open names nothing to look for */
        }
    }
    for (const found of output.matchAll(/(?:Cannot find module|no such file or directory, (?:open|stat|access)) '([^']+)'/g)) {
        candidates.push(path.isAbsolute(found[1]) ? found[1] : path.join(shadow, 'scripts', found[1]))
    }
    for (const candidate of candidates) {
        const rel = path.relative(shadow, candidate)
        if (!rel || rel.startsWith('..') || path.isAbsolute(rel)) continue
        if (fs.existsSync(candidate)) continue
        return rel.split(path.sep).join('/')
    }
    return null
}

function runGenerator(shadow, regeneration) {
    const script = path.join(shadow, regeneration.script)
    if (!fs.existsSync(script)) {
        return { ok: false, missing: regeneration.script, output: `${regeneration.script}: the copy does not have it` }
    }
    const result = spawnSync(process.execPath, [script, ...regeneration.argv], {
        cwd: shadow,
        encoding: 'utf8',
        timeout: 600000,
    })
    const output = `${result.stdout || ''}${result.stderr || ''}`.trimEnd()
    if (result.status === 0) return { ok: true, output }
    const reason = result.status === null ? `killed by ${result.signal || 'a signal'}` : `exit ${result.status}`
    return { ok: false, output, reason }
}

/**
 * The directory the copy lacks, when a generator stopped on an import it could not resolve.
 *
 * The copy holds what `SHADOW_DIRS` and `SHADOW_FILES` name, so a generator that reads a directory
 * neither names stops at its first `import`, with `ERR_MODULE_NOT_FOUND` and a URL inside the copy.
 * The stack alone names a module node could not load and leaves a reader to work out that the answer
 * is a directory to add above; the directory is named here instead, with the file that imports it and
 * the entry that would hold it. The failure above it stays the generator's own report.
 *
 * Only a path inside the copy is diagnosed: a module the copy lacks somewhere else in the tree, or a
 * package name, is the generator's business and is left to the six lines the caller prints.
 */
function missingImportOf(shadow, output) {
    for (const found of output.matchAll(/(?:url: '|Cannot find module ')(file:\/\/[^']+)'/g)) {
        let absolute
        try {
            absolute = fileURLToPath(found[1])
        } catch {
            continue
        }
        const rel = path.relative(shadow, absolute)
        if (!rel || rel.startsWith('..') || path.isAbsolute(rel)) continue
        if (fs.existsSync(path.join(shadow, rel))) continue
        const relUrl = rel.split(path.sep).join('/')
        const dir = path.posix.dirname(relUrl)
        if (dir === '.') {
            return (
                `the copy does not hold ${relUrl}, which a generator imports: it is a file, so ` +
                `SHADOW_FILES must name it`
            )
        }
        return (
            `the copy does not hold ${dir}: ${relUrl} is imported from there, and SHADOW_DIRS names no ` +
            `directory above it -- add '${dir}' to SHADOW_DIRS`
        )
    }
    return null
}

/** The first byte where two readings part, as a line number a reader can open. */
function firstDifference(want, got) {
    const shared = Math.min(want.length, got.length)
    let index = 0
    while (index < shared && want[index] === got[index]) index++
    let line = 1
    for (let position = 0; position < index; position++) if (want[position] === 0x0a) line++
    return line
}

function compare(shadow, artifact) {
    const treePath = path.join(ROOT, artifact.rel)
    const generatedPath = path.join(shadow, artifact.rel)
    if (!fs.existsSync(generatedPath)) {
        return {
            stale: true,
            said: `[${NAME}] NO OUTPUT ${artifact.rel}: \`${artifact.command}\` wrote no such file in the copy of the tree`,
        }
    }
    const generated = fs.readFileSync(generatedPath)
    const counted = artifact.count ? `, ${artifact.count(generated.toString('utf8'))}` : ''
    const described = (verdict) =>
        `[${NAME}] ${verdict} ${artifact.rel}: ${generated.length} bytes${counted} as \`${artifact.command}\`` +
        ` writes them from ${artifact.from}`
    if (!fs.existsSync(treePath)) {
        return { stale: true, said: `${described('MISSING')} -- the tree does not have this file yet` }
    }
    const tree = fs.readFileSync(treePath)
    if (tree.equals(generated)) return { stale: false, said: `${described('ok')}, the same bytes as the tree's copy` }
    const at = firstDifference(tree, generated)
    return {
        stale: true,
        said:
            `${described('STALE')} -- the tree's copy is not those bytes ` +
            `(${tree.length} bytes, first difference at line ${at})`,
    }
}

function main(argv) {
    let keep = false
    for (const argument of argv) {
        if (argument === '--keep') keep = true
        else if (argument === '--list') {
            for (const artifact of ARTIFACTS) console.log(`[${NAME}] ${artifact.rel}  <-  ${artifact.command}`)
            for (const entry of OWNED) {
                console.log(
                    `[${NAME}] ${entry.rel}  <-  owned by gate ${entry.gate} (${entry.owner}; ${entry.needs}); ` +
                        `re-recorded by ${entry.re_record}`,
                )
            }
            return 0
        } else if (argument === '-h' || argument === '--help') usage()
        else usage(`unknown argument '${argument}'`)
    }

    gateExit(0) // a broken CAMEL_GATES_EXITS stops the run here, before any generator runs

    const { shadow, missing } = makeShadow(keep)
    // Two endings, because two things went wrong. `finish` prints the detail and closes the copy;
    // what differs is the last line, which is the verdict a reader carries away.
    const finish = (verdicts, lines) => {
        for (const one of [].concat(lines)) console.log(`[${NAME}] ${one}`)
        if (keep) console.log(`[${NAME}] the copy is at ${shadow}`)
        else fs.rmSync(shadow, { recursive: true, force: true })
        for (const one of [].concat(verdicts)) console.log(`[${NAME}] ${one}`)
        return 2
    }
    const fail = (lines) =>
        finish('refusing: a run that did not produce a comparison has no stale count to report', lines)
    const cannotRun = (pieces, lines) =>
        finish([].concat(pieces).map((one) => `cannot run: missing ${one}`), lines)
    if (missing.length > 0) {
        return cannotRun(
            missing.map((one) => one.rel),
            [
                ...missing.map((one) => `an input of the generators is not in the tree: ${one.problem}`),
                `the copy is built from ${SHADOW_DIRS.concat(SHADOW_FILES).join(', ')}`,
            ],
        )
    }
    console.log(`[${NAME}] the generators are running in ${shadow}, a copy of what they read; the tree is read only`)

    const produced = []
    for (const regeneration of REGENERATIONS) {
        const run = runGenerator(shadow, regeneration)
        if (run.missing) {
            return cannotRun(run.missing, [
                `\`${regeneration.command}\` reads ${run.missing}, and the copy does not have it`,
                `the copy is built from ${SHADOW_DIRS.concat(SHADOW_FILES).join(', ')}`,
            ])
        }
        if (!run.ok) {
            const short = missingFromCopy(run.output, shadow)
            const lacking = missingImportOf(shadow, run.output)
            const said = [
                `\`${regeneration.command}\` could not produce ${regeneration.produces.join(', ')} (${run.reason})`,
                ...(lacking ? [lacking] : []),
                ...run.output.split('\n').slice(-6).map((one) => `  ${one}`),
            ]
            if (short || lacking) {
                return cannotRun(short ?? lacking, [
                    ...said,
                    `the copy is built from ${SHADOW_DIRS.concat(SHADOW_FILES).join(', ')}: a file a generator imports or reads belongs in that list, as a directory where one is copied whole`,
                ])
            }
            return fail(said)
        }
        for (const rel of regeneration.produces) produced.push(rel)
    }

    const stale = []
    const agreed = []
    for (const artifact of ARTIFACTS) {
        if (!produced.includes(artifact.rel)) {
            return fail([`${artifact.rel}: no generator in this run produced it, so it was not compared`])
        }
        const verdict = compare(shadow, artifact)
        console.log(verdict.said)
        if (verdict.stale) stale.push(artifact)
        else agreed.push(artifact)
    }

    for (const entry of OWNED) {
        const state = ownerState(entry.gate)
        console.log(
            `[${NAME}] owned by gate ${entry.gate} ${entry.rel}: \`${entry.owner}\` is the gate that compares ` +
                `it (${entry.needs}). ${state.words}. Nothing was compared here. This line is a pointer, ` +
                `not a verdict; it is re-recorded by \`${entry.re_record}\``,
        )
    }

    if (!keep) fs.rmSync(shadow, { recursive: true, force: true })
    else console.log(`[${NAME}] the copy is at ${shadow}`)

    const total = ARTIFACTS.length + OWNED.length
    if (stale.length > 0) {
        console.log(
            `[${NAME}] ${stale.length} of ${total} artifact(s) are stale: ${stale.map((one) => one.rel).join(', ')}`,
        )
        for (const artifact of stale) {
            console.log(`[${NAME}] regenerate ${artifact.rel}: ${artifact.command}`)
        }
        if (stale.some((one) => one.rel === 'docs/stdlib-reference.md')) {
            console.log(
                `[${NAME}] the order is not free: \`node scripts/stdlib-reference.mjs --write\` first, ` +
                    'then `node scripts/camel-for-ai.mjs --write`, because the second reads the page the first writes',
            )
        }
        return 1
    }
    if (OWNED.length > 0) {
        const owners = OWNED.map((entry) => ({ entry, state: ownerState(entry.gate) }))
        const unread = owners.filter((each) => !each.state.read)
        const described = owners.map((each) => `${each.entry.rel} -- ${each.state.words}`).join('; ')
        if (unread.length > 0) {
            // The summary is the one line a reader quotes, so it may not say "the tree agrees" about a
            // set it did not read: the artifact is named as NOT READ, in those words, and the same
            // sentence says what this run's own zero covers. The exit stays 0 for the same reason the
            // pointer is not a verdict -- the gate that can go red about the artifact is the one named
            // above, and a gate that went red because another gate could not build would report one
            // missing build twice. What changed is the sentence, which used to compose a green one
            // beside a pointer at an exit number.
            console.log(
                `[${NAME}] ${agreed.length} of ${total} artifact(s) are this gate's to compare and the tree ` +
                    `agrees: ${agreed.length} compared, ${unread.length} NOT READ in this run and not counted ` +
                    `as green (${described}); this run's verdict covers the ${agreed.length} it compared, and ` +
                    'the gate that can go red about the rest is named above',
            )
            return 0
        }
        console.log(
            `[${NAME}] all ${total} artifact(s) were accounted for: ${agreed.length} compared here and the ` +
                `tree agrees, ${OWNED.length} read by ${owners.map((each) => `gate ${each.entry.gate}`).join(', ')} ` +
                `(${described})`,
        )
        return 0
    }
    console.log(`[${NAME}] all ${total} artifact(s) were compared and the tree agrees`)
    return 0
}

if (process.argv.includes('--self-test')) {
    const probe = tempDirExitProbe({ fail: 'throw' })
    const ok = probe.status === 1 && probe.removed
    console.log(`check-generated self-test: a failing child removes its temporary directory: ${ok}`)
    process.exit(ok ? 0 : 1)
}

process.exitCode = main(process.argv.slice(2))
