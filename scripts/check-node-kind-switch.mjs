#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Every switch over a stored node kind, read from the compiler's own AST.
 *
 * The question is "which places enumerate the kinds of a node", and a text pattern cannot answer
 * it. It sees `case GCNodeKind::X:` and misses `case camel::runtime::GCNodeKind::X:` and
 * `case rt::GCNodeKind::X:` (ninety-nine arms in eleven files), it misses an arm written through an
 * alias or through `using enum`, and it counts a fenced code block in a markdown page as arms of a
 * switch. A spelling is not the property being asked about.
 *
 * So the census reads the AST the compiler builds, where aliases and namespaces are already
 * resolved:
 *
 *   switch   a `switch` whose condition's type, desugared, is the stored-kind enum
 *   arm      a `case` whose constant is an enumerator of that enum
 *   default  a `default` inside such a switch
 *
 * The dump is `-Xclang -ast-dump=json` from the compiler the unit is built with, so "however it was
 * spelled" is the compiler's own answer: a bare name, a qualified name, an alias and `using enum`
 * all reach the same canonical type. One reader, not two: a matcher and a dump would be two grammars
 * for one invariant, and the reader this replaced answered from the part of an AST it had built
 * after a diagnostic -- a smaller number wearing the census's name. The old text guard and its
 * baseline are deleted rather than kept beside this one, for the same reason.
 *
 * --- input -----------------------------------------------------------------
 *   `compile_commands.json`, written by the build (`CMakeLists.txt` sets
 *   `CMAKE_EXPORT_COMPILE_COMMANDS ON`). A unit's own flags are what decide that `GCNodeKind` is
 *   the enum in that file, so a reading is only as right as the flags. A json written by another
 *   checkout (the build host) is re-rooted onto this tree, and a flag this compiler refuses is
 *   dropped and the unit retried.
 *
 *   `scripts/home-ownership.json`, through `scripts/lib/home-ownership.mjs`: the units a reading
 *   covers (`scannedRoots`, `extensions`) and the home each file belongs to (`splits`,
 *   `directoryHomes`, `enumHomes`). A split file's fragments share the home of the file they came
 *   from, so a reader inside a fragment is inside the home, not a crossing invented by a filename.
 *
 * --- output ----------------------------------------------------------------
 *   one line per file that holds a switch over the stored kind:
 *     `<path>: <switches> switch(es), <arms> arm(s), default <yes|no|mixed>, home <yes|no>`
 *   then the totals and a `guard-count:` line, the shape `scripts/guards-baseline.json` reads.
 *   A reading taken with `--changed-since` prints `changed-since <ref>: N unit(s) touched by the
 *   change, M read` after the rows and reports its arm count as `guard-count-changed:`, a number
 *   about the units the change reaches; `guard-count:` is the whole tree's and a reading of a
 *   part of the tree does not print it.
 *
 * --- the reading a batch takes -----------------------------------------------------------------
 * One unit's dump is a clang run of tens of seconds, and the tree holds thousands of units, so the
 * whole-tree reading is a manual one. The gate reads what each batch can have changed:
 * `--changed-since <ref>` takes `git diff --name-only <ref>...HEAD` and reads a unit only when the
 * unit itself, or a repository header in its include closure (`repoIncludes` over the unit's own
 * include flags, the closure the cache key is made of), is in that list. A change with no C++ file
 * in it reaches no unit and the reading ends at once with zero units. Without a ref the base is the
 * one `scripts/test.js --changed` reads (`CAMEL_TEST_BASE`, else the merge base with
 * `origin/integration`); a base that is the commit itself reads the change against `HEAD^1`.
 *
 * --- what a unit is worth when the reader stumbled ----------------------------------------------
 * A unit is counted only when three things hold: the compiler exited zero, its stderr carries no
 * `error:` line, and the JSON it printed parses whole. Any of the three failing makes the unit
 * *unreadable*: it is named with the reader's own first few `error:` lines, it is left out of every
 * count, `guard-count:` is not printed at all, and the exit is 2 (a reading that could not be taken,
 * never a green). `N unit(s): X read, Y without GCNodeKind, Z unreadable` says which of the three
 * states each unit reached, so a run that read nothing cannot look like a run that found nothing.
 * The third one is not decoration: a dump cut off mid-write is not valid JSON, and a reader that
 * answered from the prefix would be the guard that is quiet because it is blind.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-node-kind-switch.mjs --compile-commands <compile_commands.json> --changed-since [<git ref>]
 *   node scripts/check-node-kind-switch.mjs --compile-commands <compile_commands.json>
 *   node scripts/check-node-kind-switch.mjs --compile-commands <...> --enforce
 *   node scripts/check-node-kind-switch.mjs --compile-commands <...> --all-units
 *   node scripts/check-node-kind-switch.mjs --sample <file.cpp>
 *
 * `--changed-since` is the mode the build host's gate runs; the form without it reads every unit and is
 * run by hand. `--enforce` exits 1 when a switch sits outside its home. Exit 2 is a reading that could not be
 * taken -- no table, no compile commands, no clang, a unit that will not parse -- never a green.
 * `--all-units` reads every unit the build names instead of only those whose text mentions the enum;
 * the mention filter is a time saver, and a reading taken with it says so.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { createHash } from 'node:crypto'
import { execFileSync, spawn } from './lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { loadOwnership, TABLE_PATH } from './lib/home-ownership.mjs'
import { includeDirsOf, mayHoldSwitch, repoIncludes, unitTouchedBy } from './lib/kind-prefilter.mjs'
import { resolveChangedBase } from './lib/changed-base.mjs'
import { printGuardCount } from './lib/guard-count.mjs'

const NAME = 'check-node-kind-switch'
const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const STORED_KIND_ENUM = 'GCNodeKind'

const die = (message) => {
    console.error(`${NAME}: ${message}`)
    process.exit(2)
}

const argv = process.argv.slice(2)
let enforce = false
let asJson = false
let allUnits = false
let noCache = false
let jobs = null
let compileCommands = null
let sample = null
let changedSince = null
for (let index = 0; index < argv.length; index += 1) {
    const arg = argv[index]
    if (arg === '--enforce') enforce = true
    else if (arg === '--json') asJson = true
    else if (arg === '--all-units') allUnits = true
    else if (arg === '--no-cache') noCache = true
    else if (arg === '--jobs') {
        const value = argv[index + 1]
        if (!value || !/^[1-9][0-9]*$/.test(value)) die('--jobs needs a positive whole number')
        jobs = Number(value)
        index += 1
    } else if (arg === '--changed-since') {
        const value = argv[index + 1]
        if (value !== undefined && !value.startsWith('--')) {
            changedSince = value
            index += 1
        } else {
            const base = resolveChangedBase({ cwd: ROOT })
            if (base.refused) die(base.refused)
            changedSince = base.ref
        }
    } else if (arg === '--sample') {
        const value = argv[index + 1]
        if (!value) die('--sample needs a file')
        sample = path.resolve(value)
        index += 1
    } else if (arg === '--compile-commands') {
        const value = argv[index + 1]
        if (!value) die('--compile-commands needs a path')
        compileCommands = path.resolve(value)
        index += 1
    } else die(`unknown argument '${arg}'`)
}
if (sample === null && compileCommands === null)
    die('--compile-commands is required: the flags decide what the AST says (or --sample for one file)')
if (sample !== null && changedSince !== null) die('--changed-since reads the units of a build; a --sample is one file')

const ownership = (() => {
    try {
        return loadOwnership(ROOT)
    } catch (error) {
        die(error.message)
    }
})()

const STORED_KIND_TYPE = new RegExp(`\\b${STORED_KIND_ENUM}\\b`)

/**
 * The compiler whose AST is read: the build's own. `-Xclang -ast-dump=json` turns one unit into the
 * tree this census counts, with the flags `compile_commands.json` holds for that unit, so what is
 * read is what is compiled. One reader: a second one would be a second grammar for the same
 * question, and the reader this replaced answered from the part of an AST it had built after a
 * diagnostic -- a smaller number that looked like the tree's.
 */
function compilerDriver() {
    const candidates = [process.env.CML_CLANG, 'clang-23', 'clang', 'clang++'].filter(
        (name) => typeof name === 'string' && name !== '',
    )
    for (const candidate of candidates) {
        try {
            const version = execFileSync(candidate, ['--version'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] })
            const line = version.split('\n').find((entry) => /\bversion\b/.test(entry)) ?? version.split('\n')[0]
            return { driver: candidate, version: line.trim() }
        } catch {
            continue
        }
    }
    die(
        'no clang found (tried CML_CLANG, clang-23, clang, clang++): the AST is read with the build\'s own ' +
            'compiler, and none is here -- this is not "no switches", it is no reading',
    )
}

/**
 * The flags of one entry, moved onto this tree when the compile commands were written for another
 * checkout: a path inside that checkout is re-rooted here when its local counterpart exists, one
 * outside is dropped, and `-o`/`-c` and the dependency-file options describe a build this is not.
 */
function localFlagsOf(entry, hostRoot) {
    const words = Array.isArray(entry.arguments) ? entry.arguments.slice() : (entry.command ?? '').split(/\s+/)
    const output = []
    const reRoot = (value) => {
        if (hostRoot === null) return value
        if (!value.startsWith(hostRoot)) return null
        const local = ROOT + value.slice(hostRoot.length)
        return fs.existsSync(local) ? local : null
    }
    for (let index = 1; index < words.length; index += 1) {
        const word = words[index]
        if (word === '-o' || word === '-c' || word === '-MF' || word === '-MT' || word === '-MQ') {
            index += 1
            continue
        }
        if (word.startsWith('-DCMAKE_INTDIR')) continue
        if (word === '-I' || word === '-isystem' || word === '-iquote') {
            const value = words[index + 1] ?? ''
            index += 1
            const local = reRoot(value)
            if (local !== null) output.push(word, local)
            continue
        }
        const joined = ['-I', '-isystem', '-iquote'].find((prefix) => word.startsWith(prefix) && word.length > prefix.length)
        if (joined !== undefined) {
            const local = reRoot(word.slice(joined.length))
            if (local !== null) output.push(joined + local)
            continue
        }
        output.push(word)
    }
    return output
}

/**
 * A path the reader reported for one node, as this tree names it; null when the node is not in this
 * tree at all. A path inside the tree is taken as it is -- absolute, or relative to the tree, which is
 * how a unit named on the command line appears in its own `loc` -- and a path from another checkout
 * is cut at its first scanned root. What is left is a standard-library or compiler header: not this
 * tree's code, and not a row in its census.
 */
function relOfNode(reported, hostRoot) {
    const raw = String(reported).split('\\').join('/')
    const local = path.isAbsolute(raw) ? raw : path.resolve(ROOT, raw)
    const rel = path.relative(ROOT, local).split(path.sep).join('/')
    // On Windows a path on another drive has no relative form and comes back absolute; that is not a
    // path inside this tree either.
    if (!rel.startsWith('..') && !path.isAbsolute(rel)) return rel
    return relOfReported(raw, hostRoot)
}

/** A path from another checkout, cut at its first scanned root; null when there is none. */
function relOfReported(reported, hostRoot) {
    const raw = String(reported).split('\\').join('/')
    for (const scanned of ownership.scannedRoots) {
        const at = raw.indexOf(`/${scanned}/`)
        if (at > 0) return raw.slice(at + 1)
        if (raw.startsWith(`${scanned}/`)) return raw
    }
    if (hostRoot !== null && raw.startsWith(hostRoot)) return raw.slice(hostRoot.length + 1)
    return null
}

/** The path a unit has in this tree; a path from another checkout is cut at its first scanned root. */
function relOf(entry) {
    const raw = String(entry.file).split('\\').join('/')
    for (const scanned of ownership.scannedRoots) {
        const at = raw.indexOf(`/${scanned}/`)
        if (at > 0) return { rel: raw.slice(at + 1), hostRoot: raw.slice(0, at) }
    }
    return {
        rel: path.relative(ROOT, path.resolve(entry.directory ?? ROOT, entry.file)).split(path.sep).join('/'),
        hostRoot: null,
    }
}

/**
 * The lines of the reader's stderr that say the parse did not finish. `warning:` is not one of them:
 * a warning is a reading that happened and a complaint about it. The two shapes clang prints are
 * `<file>:<line>:<col>: error: ...` and a bare `fatal error: ...`; both start at a line's own text,
 * so a diagnostic quoted inside a note is not counted twice.
 */
function parseErrorsIn(stderrText) {
    return String(stderrText ?? '')
        // A diagnostic's `error:` is not at the start of a line when the compiler coloured it, and a
        // colour code in front of the word made this miss exactly the diagostics it exists to find:
        // measured, `\u001b[0m\u001b[0;1;31mfatal error: ...` matched nothing at all.
        .split('\n')
        .map((line) => line.replace(/\u001b\[[0-9;]*m/g, '').trimEnd())
        .filter((line) => /^(?:.*?:\d+:\d+: )?(?:fatal )?error:/.test(line))
        .slice(0, 3)
}

/**
 * One unit's switches, read from the compiler's own JSON AST.
 *
 * The unit is compiled with the flags `compile_commands.json` holds for it -- the same flags the
 * build uses, with `-c`, `-o` and the dependency-file words taken out so nothing is written -- plus
 * `-fsyntax-only -Xclang -ast-dump=json`. Three things decide whether that dump is the unit's:
 *
 *   exit    a parse error leaves the compiler exiting non-zero, unlike a matcher that answered from
 *           the part of an AST it had built;
 *   stderr  `error:` and `fatal error:` say what stopped it, and a `warning:` does not;
 *   closure every object the document opened has to close, with no string left open. That is the
 *           structural half of "it parses": a dump cut off mid-write leaves an object open, and a
 *           reader that answered from the prefix would be a smaller number wearing the census's
 *           name.
 *
 * The document is counted as it arrives rather than held whole: one unit of this tree dumps more than
 * a gigabyte of JSON, and reading that into one string fails in this runtime
 * (`ERR_STRING_TOO_LONG`) before anything can parse it. The scan is the parser here -- a `switch`
 * counts when a type printed inside it names the enum, and its arms are the `case`/`default`
 * statements whose nearest enclosing switch it is.
 *
 * Switches are reported under the file their own `loc` names, the way the reader does: a switch
 * written in a header is the header's, so the row for a unit is the code written in it and the
 * headers get rows of their own. A path outside the scanned roots (the standard library, the
 * compiler's own headers) is not this tree's code and is not counted.
 */
function runReaderOnce(driver, file, flags, unitRel, hostRoot, switchAt) {
    return new Promise((resolve) => {
        const run = spawn(driver, [file, ...flags, '-fsyntax-only', '-fno-color-diagnostics', '-Xclang', '-ast-dump=json'], {
            stdio: ['ignore', 'pipe', 'pipe'],
        })
        const switches = new Map()
        const frames = []
        let complaint = ''
        let ordinal = 0
        // clang prints `loc.file` only where the file changes, so the file in force is carried from
        // node to node and a node without one inherits it.
        let currentFile = null
        let sawObject = false
        let inString = false
        let escaped = false
        let token = ''
        let lastString = null
        let pendingKey = null
        let digits = ''

        // Which object a frame is: the key that introduced it. A node's location is `"loc": {...}` when
        // the node is in a macro and `"range": {"begin": {...}}` otherwise (measured on clang 22: every
        // `loc` in a plain unit is empty and every line lives under `range.begin`), and its type is
        // `"type": {...}`. Without knowing which object a key belongs to, a `file` seen anywhere
        // inside a switch was taken for the switch's own file.
        const takeValue = (key, value) => {
            const top = frames[frames.length - 1]
            if (key === 'kind') {
                if (top !== undefined) top.kind = value
                return
            }
            if (key === 'file' || key === 'line' || key === 'col') {
                if (top === undefined) return
                const owner = top.owner
                const node =
                    owner === 'loc'
                        ? frames[frames.length - 2]
                        : owner === 'begin' || owner === 'end'
                          ? frames[frames.length - 3]
                          : undefined
                if (node === undefined) return
                if (key === 'file') {
                    currentFile = value
                    node.where = value
                } else if (key === 'line') {
                    if (node.line === null) node.line = Number(value)
                } else if (node.column === null) {
                    node.column = Number(value)
                }
                return
            }
            // The condition's type, however the matrix wrote it: `qualType` for the spelling, the
            // desugared one for what it means when an alias stood in the way. Exactly two values are
            // taken, because they are the two keys of the condition's own `"type"` object; without
            // that cap a switch over something else collected a `GCNodeKind` seen anywhere in its
            // body and counted itself as a switch over the enum (measured: eleven where six are).
            if (key === 'qualType' || key === 'desugaredQualType') {
                if (top === undefined || top.owner !== 'type') return
                for (let at = frames.length - 2; at >= 0; at -= 1) {
                    const frame = frames[at]
                    if (frame.kind !== 'SwitchStmt') continue
                    if (frame.condition.length < 2) frame.condition.push(value)
                    return
                }
            }
        }
        const countArm = (isDefault) => {
            for (let at = frames.length - 1; at >= 0; at -= 1) {
                if (frames[at].kind !== 'SwitchStmt') continue
                if (isDefault) frames[at].hasDefault = true
                else frames[at].arms += 1
                return
            }
        }

        run.stdout.setEncoding('utf8')
        run.stdout.on('data', (chunk) => {
            const text = String(chunk)
            for (let index = 0; index < text.length; index += 1) {
                const character = text[index]
                if (inString) {
                    if (escaped) {
                        token += character
                        escaped = false
                        continue
                    }
                    if (character === '\\') {
                        escaped = true
                        continue
                    }
                    if (character !== '"') {
                        token += character
                        continue
                    }
                    inString = false
                    if (pendingKey !== null) {
                        takeValue(pendingKey, token)
                        pendingKey = null
                    } else {
                        lastString = token
                    }
                    token = ''
                    continue
                }
                if (character === '"') {
                    inString = true
                    token = ''
                    continue
                }
                // Whitespace is not content: stepping over it here is what keeps the key of a value
                // pending across the space in `"kind": "SwitchStmt"`.
                if (character === ' ' || character === '\n' || character === '\r' || character === '\t') continue
                // A number is a value too: without this, `"offset": 1` leaves its key pending and
                // the next string is read as that key's value, so `"file"` never becomes the key of
                // its own path and no switch has a file of its own.
                if (character >= '0' && character <= '9' && pendingKey !== null) {
                    digits += character
                    continue
                }
                if (digits !== '') {
                    takeValue(pendingKey, digits)
                    pendingKey = null
                    digits = ''
                }
                // `true`, `false` and `null` are values too, and a key left pending by one of them
                // makes the next string look like that key's value: `"isImplicit": true` followed by
                // `"loc": { ... }` then reads `loc` as the value of `isImplicit`, and no object is
                // known to be a location any more. A delimiter with the key still pending is the only
                // trace such a literal leaves.
                if (pendingKey !== null && (character === ',' || character === '}' || character === ']')) {
                    pendingKey = null
                }
                if (character === '{' || character === '[') {
                    // The key that named this object or array is finished; what follows is its
                    // contents, whose first string is a key -- not the value of the key that opened
                    // it. Without this, `"type": { "qualType": ... }` reads `qualType` as the value
                    // of `type` and the condition's type is never seen. The key is kept on the frame
                    // so a `file` inside `"loc"` is known to be a location's, not a node's.
                    const openedBy = pendingKey
                    pendingKey = null
                    lastString = null
                    if (character === '[') continue
                    sawObject = true
                    frames.push({
                        owner: openedBy,
                        kind: null,
                        line: null,
                        column: null,
                        where: null,
                        inherited: currentFile,
                        condition: [],
                        arms: 0,
                        hasDefault: false,
                    })
                    continue
                }
                if (character === '}') {
                    const frame = frames.pop()
                    if (frame === undefined) {
                        resolve({
                            failure: 'the reader did not hand back a whole document',
                            diagnostics: ['the JSON closes an object that never opened'],
                        })
                        return
                    }
                    if (frame.kind === 'SwitchStmt') {
                        if (frame.condition.some((name) => STORED_KIND_TYPE.test(name))) {
                            // The switch's own location names the file when the file changed;
                            // otherwise the file in force when the switch opened is the one it is
                            // written in.
                            const reported = frame.where ?? frame.inherited
                            // A path outside this tree is the standard library or the compiler's own
                            // headers: not this tree's code, and not a row in its census -- unless the
                            // unit's own source has a `switch` on the line the switch names, which is
                            // what a switch written in the unit looks like when the dump reaches it
                            // straight from a header.
                            let where = reported === null ? unitRel : relOfNode(reported, hostRoot)
                            if (where === null && switchAt(frame.line ?? 0)) where = unitRel
                            if (where !== null) {
                                const perFile = switches.get(where) ?? new Map()
                                // One key per source site: a switch inside an instantiated template
                                // reaches the dump once per instantiation, and the census asks how
                                // many places enumerate the kinds, not how often they were compiled.
                                const key =
                                    frame.line === null ? `site-${ordinal}` : `${frame.line}:${frame.column}`
                                perFile.set(key, {
                                    line: frame.line ?? 0,
                                    arms: frame.arms,
                                    hasDefault: frame.hasDefault,
                                })
                                switches.set(where, perFile)
                            }
                            ordinal += 1
                        }
                    } else if (frame.kind === 'CaseStmt') countArm(false)
                    else if (frame.kind === 'DefaultStmt') countArm(true)
                    continue
                }
                if (character === ':') {
                    pendingKey = lastString
                    lastString = null
                }
            }
        })
        run.stderr.setEncoding('utf8')
        run.stderr.on('data', (chunk) => {
            complaint += String(chunk)
        })
        run.on('error', (error) => {
            resolve({ failure: `the compiler could not be started (${error.message})`, diagnostics: [] })
        })
        run.on('close', (code) => {
            const errors = parseErrorsIn(complaint)
            const rejected = complaint.match(/(?:unknown argument|unsupported option)[: ]+'([^']+)'/)
            // A flag this compiler refuses is dropped and the unit retried: the flags come from a
            // database another compiler wrote.
            if (rejected !== null && code !== 0) {
                resolve({ rejectedFlag: rejected[1] })
                return
            }
            if (!sawObject || frames.length !== 0 || inString) {
                resolve({ failure: 'the reader did not hand back a whole document', diagnostics: errors })
                return
            }
            if (code !== 0 || errors.length > 0) {
                resolve({
                    failure:
                        `the reader exited ${code}; the document it printed describes the part of the ` +
                        'AST it built, not the unit',
                    diagnostics: errors,
                })
                return
            }
            resolve({ switches })
        })
    })
}


// The cache lives under the checkout's ignored `tmp/` by default; `CML_NODE_KIND_SWITCH_CACHE` names
// another directory, which is how a test starts from nothing and how a run can keep its cache off a
// checkout other runs share.
const CACHE_DIR = process.env.CML_NODE_KIND_SWITCH_CACHE
    ? path.resolve(process.env.CML_NODE_KIND_SWITCH_CACHE)
    : path.join(ROOT, 'tmp', 'check-node-kind-switch')
const CACHE_SCHEME = 1

/**
 * The version every cached reading is bound to: this tool's own text and the two modules its
 * judgement comes through. A cache key that did not carry it would answer for a tool that no longer
 * exists -- a change to the reader would hit the previous reader's rows and the reading would look
 * unchanged because nothing was read.
 */
const SCRIPT_VERSION = (() => {
    const hash = createHash('sha256')
    for (const one of [
        'scripts/check-node-kind-switch.mjs',
        'scripts/lib/home-ownership.mjs',
        'scripts/lib/kind-prefilter.mjs',
        'scripts/lib/child-process.mjs',
    ]) {
        try {
            hash.update(fs.readFileSync(path.join(ROOT, one)))
        } catch {
            hash.update(`missing ${one}`)
        }
    }
    return hash.digest('hex')
})()

/**
 * One unit's cache key: the tool's version, the compiler's, the unit, the flags it is read with,
 * and every file whose text could change the answer -- the unit and the repository headers it
 * includes, by content. A header edited in place changes the key of every unit that reads it, which
 * is the difference between a cache and a guess.
 *
 * The runner's own switches are not in it: `--jobs` says how many units are read at once and not
 * what one unit says, `--all-units` says which units are read, and `--no-cache` bypasses this cache
 * altogether. The compiler and the flags are in it because those two do change the AST a unit
 * produces, so two readings taken with different flags are two readings and must not share a key.
 */
function cacheKeyOf(rel, file, flags) {
    const hash = createHash('sha256')
    hash.update(JSON.stringify({ scheme: CACHE_SCHEME, version: SCRIPT_VERSION, driver: version, rel, flags }))
    const closure = repoIncludes(ROOT, file, includeDirsOf(flags))
    const deps = [file, ...closure.files].sort()
    for (const one of deps) {
        hash.update(`\n${path.relative(ROOT, one).split(path.sep).join('/')}\n`)
        try {
            hash.update(fs.readFileSync(one))
        } catch {
            hash.update('unreadable')
        }
    }
    if (closure.unknown) hash.update('\nunresolved include')
    return hash.digest('hex')
}

/** The switches a previous run stored for this key, or null. A cache is a reading or it is nothing. */
function loadCached(key) {
    let stored
    try {
        stored = JSON.parse(fs.readFileSync(path.join(CACHE_DIR, `${key}.json`), 'utf8'))
    } catch {
        return null
    }
    if (stored.scheme !== CACHE_SCHEME || stored.version !== SCRIPT_VERSION) return null
    if (!Array.isArray(stored.switches)) return null
    return new Map(stored.switches.map(([file, items]) => [file, new Map(items)]))
}

function storeCached(key, switches) {
    fs.mkdirSync(CACHE_DIR, { recursive: true })
    fs.writeFileSync(
        path.join(CACHE_DIR, `${key}.json`),
        JSON.stringify({ scheme: CACHE_SCHEME, version: SCRIPT_VERSION, switches: [...switches].map(([file, items]) => [file, [...items]]) }),
    )
}

/**
 * Runs `worker` over the items with at most `width` in flight. The units do not depend on each other,
 * so the width is the machine's cores and not a reading of the load: a reader that waits for a quiet
 * host is a reader that reports "could not measure" on the host it was asked to measure.
 */
async function mapConcurrent(items, width, worker) {
    const results = new Array(items.length)
    let next = 0
    const lane = async () => {
        for (;;) {
            const index = next
            next += 1
            if (index >= items.length) return
            results[index] = await worker(items[index], index)
        }
    }
    await Promise.all(Array.from({ length: Math.min(Math.max(1, width), items.length) }, lane))
    return results
}

async function readUnit(entry, driver) {
    const { rel, hostRoot } = relOf(entry)
    const file = path.resolve(ROOT, rel)
    let sourceLines = []
    try {
        sourceLines = fs.readFileSync(file, 'utf8').split('\n')
    } catch {
        // The compile commands name a file this tree does not hold: the build was configured from
        // another checkout. The unit was not read, so the reading is not this tree's.
        return { absent: rel }
    }
    // A switch the dump places in a system header while the unit's own line has a `switch` is the
    // unit's: a switch written in the unit's source sometimes arrives with the header as its
    // predecessor in the dump and no location of its own. Reading the line settles it.
    const switchAt = (line) => line > 0 && /\bswitch\s*\(/.test(sourceLines[line - 1] ?? '')
    let used = localFlagsOf(entry, hostRoot).filter((word) => word !== file && word !== rel)
    for (let attempt = 0; attempt < 12; attempt += 1) {
        const outcome = await runReaderOnce(driver, file, used, rel, hostRoot, switchAt)
        if (outcome.rejectedFlag !== undefined) {
            used = used.filter((flag) => flag !== outcome.rejectedFlag)
            continue
        }
        if (outcome.failure !== undefined) {
            return { rel, unreadable: { rel, why: outcome.failure, diagnostics: outcome.diagnostics ?? [] } }
        }
        return { rel, switches: outcome.switches }
    }
    return { rel, unreadable: { rel, why: 'the compiler would not take the flags', diagnostics: [] } }
}

const { driver, version } = compilerDriver()

const units = (() => {
    if (sample !== null) {
        return [
            {
                rel: path.relative(ROOT, sample).split(path.sep).join('/'),
                file: sample,
                directory: path.dirname(sample),
                arguments: [driver, '-std=c++20', sample],
            },
        ]
    }
    let commands
    try {
        commands = JSON.parse(fs.readFileSync(compileCommands, 'utf8'))
    } catch (error) {
        die(`cannot read the compile commands at ${compileCommands} (${error.message})`)
    }
    if (!Array.isArray(commands) || commands.length === 0) die(`${compileCommands} holds no translation unit`)
    const selected = commands.filter((entry) => ownership.matchesScan(relOf(entry).rel))
    if (selected.length === 0)
        die(
            `the compile commands hold no unit under ${ownership.scannedRoots.join(', ')} with ${ownership.extensions.join('/')}, so this reading matched nothing and proves nothing`,
        )
    return selected
})()

const perFile = new Map()
const unreadable = []
const census = { read: 0, withoutEnum: 0, prefiltered: 0 }
const absent = []
const cacheCount = { hits: 0, misses: 0 }

/** A unit's own file, its flags once the build's `-c`/`-o` are gone, and the name this tree gives it. */
function unitAt(entry) {
    const { rel, hostRoot } = relOf(entry)
    const file = path.resolve(ROOT, rel)
    return { entry, rel, file, flags: localFlagsOf(entry, hostRoot).filter((word) => word !== file && word !== rel) }
}

/**
 * The files `git diff --name-only <ref>...HEAD` names, as paths of this tree. A ref that does not
 * resolve, or a diff git cannot take, is no reading: the units a change touches cannot be told from
 * nothing, and "no unit" would be a green over a change nobody looked at. A ref that is this very
 * commit (the build host's base is the commit the run just pushed) has no change in it, so the
 * change is read against `HEAD^1`.
 */
function changedFilesSince(ref) {
    const git = (args) => execFileSync('git', ['-C', ROOT, ...args], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
    let from = ref
    try {
        if (git(['rev-parse', '--verify', '--quiet', `${ref}^{commit}`]).trim() === git(['rev-parse', 'HEAD']).trim()) {
            from = 'HEAD^1'
            git(['rev-parse', '--verify', '--quiet', 'HEAD^1^{commit}'])
        }
        return {
            ref: from === ref ? ref : `${ref} (this commit; read against HEAD^1)`,
            files: new Set(git(['diff', '--name-only', `${from}...HEAD`]).split('\n').map((line) => line.trim()).filter(Boolean)),
        }
    } catch (error) {
        die(`cannot read the change since ${ref}: ${String(error.stderr ?? error.message).trim().split('\n')[0]}`)
    }
}

const touched = changedSince === null ? null : changedFilesSince(changedSince)
const touchedUnits = []
if (touched !== null) {
    for (const entry of units) {
        const unit = unitAt(entry)
        if (unitTouchedBy(ROOT, unit.file, unit.flags, touched.files)) touchedUnits.push(entry)
    }
}
const readSet = touched === null ? units : touchedUnits

const work = []
for (const entry of readSet) {
    const unit = unitAt(entry)
    // The prefilter reads the unit and the repository headers it includes; a unit whose text names no
    // kind cannot hold a switch over the enum, so it is not dumped, and it is counted as a unit
    // without the enum rather than dropped from the census.
    if (!allUnits && sample === null && !mayHoldSwitch(ROOT, unit.file, unit.flags)) {
        census.prefiltered += 1
        census.withoutEnum += 1
        continue
    }
    work.push(unit)
}

// The units do not depend on each other: the width is the machine's cores, not a reading of the
// load. A `--jobs` override exists for a test that wants a fixed schedule, not as the default.
const width = sample !== null ? 1 : Math.max(1, jobs ?? os.availableParallelism())
// A run over many units can outlast the caller's patience, and a reader killed at its limit with
// nothing printed has measured nothing anyone can see. So the run says how much it has to read
// before it starts and how far it has come every half minute while it reads (on stderr, so `--json`
// stays one document); the units it read are
// stored as they finish, so a run that is stopped leaves them for the next one.
console.error(`${NAME}: ${work.length} unit(s) to read, ${width} at a time`)
let unitsDone = 0
let progressAt = Date.now()
const noteProgress = () => {
    unitsDone += 1
    if (Date.now() - progressAt >= 30000) {
        progressAt = Date.now()
        console.error(`${NAME}: read ${unitsDone} of ${work.length} unit(s) (${cacheCount.hits} from the cache)`)
    }
}
const outcomes = await mapConcurrent(work, width, async (unit) => {
    try {
        return await readOneUnit(unit)
    } finally {
        noteProgress()
    }
})
async function readOneUnit(unit) {
    const useCache = sample === null && !noCache
    if (!useCache) return readUnit(unit.entry, driver)
    const key = cacheKeyOf(unit.rel, unit.file, unit.flags)
    const cached = loadCached(key)
    if (cached !== null) {
        cacheCount.hits += 1
        return { rel: unit.rel, switches: cached }
    }
    cacheCount.misses += 1
    const result = await readUnit(unit.entry, driver)
    // A unit that could not be read is not stored: the next run has to try it again, not inherit a
    // reading that never happened.
    if (result !== null && result.unreadable === undefined && result.absent === undefined) storeCached(key, result.switches)
    return result
}

for (const result of outcomes) {
    if (result === null) continue
    // A unit whose source this tree does not hold was not read: a count that left it out would be
    // a number about part of the tree said as if it were about the whole.
    if (result.absent !== undefined) {
        absent.push(result.absent)
        continue
    }
    if (result.unreadable !== undefined) {
        unreadable.push(result.unreadable)
        continue
    }
    census.read += 1
    if (result.switches.size === 0) {
        census.withoutEnum += 1
        continue
    }
    for (const [fileRel, switchMap] of result.switches) {
        const merged = perFile.get(fileRel) ?? new Map()
        for (const [key, item] of switchMap) merged.set(key, item)
        perFile.set(fileRel, merged)
    }
}

const rows = [...perFile.entries()].sort((left, right) => left[0].localeCompare(right[0]))
const armsOf = (entry) => [...entry.values()].reduce((count, item) => count + item.arms, 0)

/**
 * The comparable group: the files the baseline's census counted. That census recorded a file's
 * switch class only when the file held two arms or more, so a file with a single arm was not part of
 * the population the baseline describes. This filter reproduces that population -- it does not
 * discard small switches as uninteresting; the raw group below still holds every one of them.
 */
const comparable = rows.filter(([, entry]) => armsOf(entry) >= 2)
const raw = rows

const summarise = (group) =>
    group.reduce(
        (sum, [, entry]) => ({
            switches: sum.switches + entry.size,
            arms: sum.arms + armsOf(entry),
            files: sum.files + 1,
            withDefault: sum.withDefault + [...entry.values()].filter((item) => item.hasDefault).length,
        }),
        { switches: 0, arms: 0, files: 0, withDefault: 0 },
    )
const totals = summarise(comparable)
const rawTotals = summarise(raw)

const outside = rows.filter(([file]) => !ownership.inEnumHome(file, STORED_KIND_ENUM))
const known = outside.filter(([file]) => ownership.knownOutsideOf(file) !== null)
const newOutside = outside.filter(([file]) => ownership.knownOutsideOf(file) === null)
/**
 * The arms the recorded exceptions account for, counted so that the reading says how big the debt
 * is instead of leaving it to a smaller total: a total that drops because a file was excused looks
 * exactly like a total that dropped because a file was fixed.
 */
const knownArms = known.reduce((sum, [, entry]) => sum + armsOf(entry), 0)
/**
 * Whether the reading covers the tree: one unreadable unit is enough to make every total below a
 * number about the part that was read, said as if it were about the tree. The rows and the unit
 * census are still printed -- they are true statements about what happened -- but the counts are
 * withheld and the exit is 2.
 */
const incomplete = unreadable.length > 0 || absent.length > 0
const unitCensus =
    `${NAME}: ${readSet.length} unit(s): ${census.read} read, ` +
    `${census.withoutEnum} without ${STORED_KIND_ENUM}, ${unreadable.length} unreadable, ` +
    `${absent.length} not in this tree`
// Two lines that say how the reading was taken, so that "faster" is a fact about the run and not a
// guess: which units were never dumped, and how many answers came out of the cache.
const prefilterLine =
    `${NAME}: prefilter: ${census.prefiltered} unit(s) not dumped (neither the unit nor the repository ` +
    'headers it includes name a kind)'
const cacheLine =
    sample !== null || noCache
        ? `${NAME}: cache off (${sample !== null ? 'a sample is one file' : '--no-cache'}): ${work.length} unit(s) read`
        : `${NAME}: cache ${cacheCount.hits} hit(s), ${cacheCount.misses} miss(es) in ` +
          `${path.relative(ROOT, CACHE_DIR).split(path.sep).join('/')}/ (${width} lane(s))`

if (asJson) {
    console.log(
        JSON.stringify(
            {
                compiler: version,
                table: TABLE_PATH,
                ...(touched === null ? {} : { changedSince: { ref: touched.ref, touched: touchedUnits.length, read: census.read } }),
                units: { total: readSet.length, ...census, unreadable: unreadable.length, absent: absent.length },
                cache: sample !== null || noCache ? { off: true } : { hits: cacheCount.hits, misses: cacheCount.misses },
                lanes: width,
                unreadable: unreadable.map((unit) => ({ unit: unit.rel, why: unit.why, diagnostics: unit.diagnostics })),
                files: rows.map(([file, entry]) => ({
                    file,
                    switches: entry.size,
                    arms: armsOf(entry),
                    default: `${[...entry.values()].filter((item) => item.hasDefault).length}/${entry.size}`,
                    home: ownership.inEnumHome(file, STORED_KIND_ENUM),
                    knownOutside: ownership.knownOutsideOf(file),
                })),
                ...(incomplete ? { incomplete: true } : { comparable: totals, raw: rawTotals }),
                newOutside: newOutside.map(([file]) => file),
            },
            null,
            2,
        ),
    )
} else {
    for (const [file, entry] of rows) {
        const withDefault = [...entry.values()].filter((item) => item.hasDefault).length
        const defaultState = withDefault === entry.size ? 'yes' : withDefault === 0 ? 'no' : 'mixed'
        const inHome = ownership.inEnumHome(file, STORED_KIND_ENUM)
        console.log(
            `${file}: ${entry.size} switch(es), ${armsOf(entry)} arm(s), default ${defaultState}, home ${inHome ? 'yes' : 'no'}`,
        )
    }
    for (const [file] of known) {
        const row = ownership.knownOutsideOf(file)
        console.log(`${file}: known outside the home (${row.migration}): ${row.reason}`)
    }
    for (const [file] of newOutside) console.log(`${file}: outside the home and not recorded as known`)
    if (touched !== null)
        console.log(`changed-since ${touched.ref}: ${touchedUnits.length} unit(s) touched by the change, ${census.read} read`)
    // The units the reader did not finish, named with its own words, before any total: whoever reads
    // this output has to be able to see which files the numbers below would have been missing.
    for (const unit of unreadable) {
        console.error(`${NAME}: unreadable: ${unit.rel}: ${unit.why}`)
        for (const line of unit.diagnostics) console.error(`${NAME}:   ${line}`)
    }
    if (absent.length > 0) {
        console.error(
            `${NAME}: ${absent.length} unit(s) the compile commands name are not in this tree (${ROOT}); ` +
                `the build was configured from another checkout. First: ${absent.slice(0, 5).join(', ')}`,
        )
    }
    console.error(unitCensus)
    if (incomplete) {
        console.error(
            `${NAME}: the census is not the tree's: no count reported and exit 2 ` +
                '(a reading that missed a unit cannot say how many arms the tree holds)',
        )
    } else {
        // How the reading was taken, beside the reading itself: a run that skipped units and a run
        // that read them all print the same totals otherwise, and a cached answer is not a second
        // reading of the tree.
        console.log(prefilterLine)
        console.log(cacheLine)
        console.log(
            `${NAME}: comparable ${totals.switches} switch(es) over ${STORED_KIND_ENUM}, ${totals.arms} arm(s), ` +
                `${totals.files} file(s), read with ${version}${allUnits ? '' : ' (units whose text, or a header they include, mentions the enum)'}`,
        )
        console.log(
            `${NAME}: raw ${rawTotals.switches} switch(es), ${rawTotals.arms} arm(s), ${rawTotals.files} file(s) ` +
                '(every switch, the single-arm files included)',
        )
        console.log(`${NAME}: home is ${TABLE_PATH} (the split, directory and enum table; see the file comment)`)
        console.log(`${NAME}: ${known.length} known-outside row(s), ${newOutside.length} new one(s)`)
        console.log(`${NAME}: home exceptions: ${known.length} files / ${knownArms} places`)
        // A reading of the units a change touches is a number about those units, under a name of its
        // own: the baseline's `guard-count:` is the whole tree's, and a changed reading prints no
        // `guard-count:` line at all -- a caller that read one would take it for the tree's number.
        if (touched === null) {
            printGuardCount(NAME, totals.arms)
            printGuardCount(NAME, rawTotals.arms, 'guard-count-raw')
        } else {
            printGuardCount(NAME, totals.arms, 'guard-count-changed')
            printGuardCount(NAME, rawTotals.arms, 'guard-count-changed-raw')
        }
    }
}

if (incomplete) process.exitCode = 2
else if (enforce) process.exitCode = newOutside.length > 0 ? 1 : 0

if (enforce) process.exitCode = newOutside.length > 0 ? 1 : 0
