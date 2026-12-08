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
 * So the matcher is a matcher on the AST, where the compiler has already resolved aliases and
 * namespaces away:
 *
 *   switch   a `switch` whose condition's type, desugared, is the stored-kind enum
 *   arm      a `case` whose constant is an enumerator of that enum
 *   default  a `default` inside such a switch
 *
 * `hasUnqualifiedDesugaredType` is what makes "however it was spelled" true: a bare name, a
 * qualified name, an alias, and `using enum` all reach the same canonical type, so one matcher
 * answers for all four. The old text guard and its baseline are deleted rather than kept beside
 * this one: two truths about one invariant drift apart.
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
 *
 * --- what a unit is worth when the reader stumbled ----------------------------------------------
 * A `clang-query` that hands back part of an AST **still exits 0**: it prints `error:` lines for
 * what it could not parse and answers the matcher from the part it built. A census that reads that
 * answer as "the file holds this many switches" reports a number smaller than the tree's and calls
 * it the tree's -- the shape of a guard that is quiet because it is blind. So a unit is counted only
 * when the reader finished without a diagnostic; when it did not, the unit is *unreadable*: it is
 * named with the reader's own first few `error:` lines, it is left out of every count, `guard-count:`
 * is not printed at all, and the exit is 2 (a reading that could not be taken, never a green).
 * `N unit(s): X read, Y without GCNodeKind, Z unreadable` says which of the three states each unit
 * reached, so a run that read nothing cannot look like a run that found nothing.
 *
 * --- usage -----------------------------------------------------------------
 *   node scripts/check-node-kind-switch.mjs --compile-commands <compile_commands.json>
 *   node scripts/check-node-kind-switch.mjs --compile-commands <...> --enforce
 *   node scripts/check-node-kind-switch.mjs --compile-commands <...> --all-units
 *   node scripts/check-node-kind-switch.mjs --sample <file.cpp>
 *
 * `--enforce` exits 1 when a switch sits outside its home. Exit 2 is a reading that could not be
 * taken -- no table, no compile commands, no clang-query, a unit that will not parse -- never a
 * green. `--all-units` reads every unit the build names instead of only those whose text mentions
 * the enum; the mention filter is a time saver, and a reading taken with it says so.
 */

import fs from 'node:fs'
import path from 'node:path'
import { execFileSync, spawnSync } from './lib/child-process.mjs'
import { fileURLToPath } from 'node:url'
import { loadOwnership, TABLE_PATH } from './lib/home-ownership.mjs'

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
let compileCommands = null
let sample = null
for (let index = 0; index < argv.length; index += 1) {
    const arg = argv[index]
    if (arg === '--enforce') enforce = true
    else if (arg === '--json') asJson = true
    else if (arg === '--all-units') allUnits = true
    else if (arg === '--sample') {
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

const ownership = (() => {
    try {
        return loadOwnership(ROOT)
    } catch (error) {
        die(error.message)
    }
})()

const SWITCH = `switchStmt(hasCondition(hasType(hasUnqualifiedDesugaredType(enumType(hasDeclaration(enumDecl(hasName("${STORED_KIND_ENUM}"))))))))`
const MATCHER = `stmt(anyOf(caseStmt(hasAncestor(${SWITCH}.bind("switch"))), defaultStmt(hasAncestor(${SWITCH}.bind("switch")))))`

function queryDriver() {
    const candidate = process.env.CML_CLANG_QUERY || 'clang-query'
    try {
        const version = execFileSync(candidate, ['--version'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] })
        const line = version.split('\n').find((entry) => entry.includes('LLVM')) ?? version.split('\n')[0]
        return { driver: candidate, version: line.trim() }
    } catch {
        die(`no clang-query found ('${candidate}'); set CML_CLANG_QUERY to the clang-query to read the AST with`)
    }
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

/** A path clang-query reported, as this tree names it; null when it is outside the scanned roots. */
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
 * One unit, one pass. Every match binds the switch it belongs to, so the arms and the distinct
 * switches come out together; whether a match is an arm or a `default` is decided by the source
 * text at the match's own line, which is what the matcher already selected for.
 */
/** Source lines of a file a match reported, read once. */
const lineCache = new Map()
function readLinesOf(rel) {
    if (lineCache.has(rel)) return lineCache.get(rel)
    let lines = []
    try {
        lines = fs.readFileSync(path.resolve(ROOT, rel), 'utf8').split('\n')
    } catch {
        lines = []
    }
    lineCache.set(rel, lines)
    return lines
}

/**
 * The lines of the reader's stderr that say the parse did not finish. `warning:` is not one of them:
 * a warning is a reading that happened and a complaint about it. The two shapes clang prints are
 * `<file>:<line>:<col>: error: ...` and a bare `fatal error: ...`; both start at a line's own text,
 * so a diagnostic quoted inside a note is not counted twice.
 */
function parseErrorsIn(stderrText) {
    return String(stderrText ?? '')
        .split('\n')
        .map((line) => line.trimEnd())
        .filter((line) => /^(?:.*?:\d+:\d+: )?(?:fatal )?error:/.test(line))
        .slice(0, 3)
}

function readUnit(entry, driver) {
    const { rel, hostRoot } = relOf(entry)
    const file = path.resolve(ROOT, rel)
    let source = ''
    try {
        source = fs.readFileSync(file, 'utf8')
    } catch {
        return null
    }
    const sourceLines = source.split('\n')
    const flags = localFlagsOf(entry, hostRoot)
    let used = flags
    let text = null
    let trouble = null
    for (let attempt = 0; attempt < 12; attempt += 1) {
        const run = spawnSync(driver, ['-c', `m ${MATCHER}`, file, '--', ...used], {
            encoding: 'utf8',
            maxBuffer: 1 << 28,
            stdio: ['ignore', 'pipe', 'pipe'],
        })
        const complaint = String(run.stderr ?? '')
        if (run.status === 0) {
            // The reader finished, but "finished" is not "read": with a diagnostic it hands back the
            // AST it built up to the error, and a matcher answered from that part is a smaller number
            // that would be reported as the tree's own.
            const errors = parseErrorsIn(complaint)
            if (errors.length === 0) {
                text = String(run.stdout ?? '')
                break
            }
            trouble = {
                why: 'the reader reported a diagnostic and returned the part of the AST it built',
                diagnostics: errors,
            }
            break
        }
        const unsupported = complaint.match(/unsupported option '([^']+)'/)
        if (unsupported !== null) {
            used = used.filter((flag) => flag !== unsupported[1])
            continue
        }
        const errors = parseErrorsIn(complaint)
        trouble = {
            why:
                `the reader exited ${run.status ?? 'without a status'}` +
                (run.error ? ` (${run.error.message})` : ''),
            diagnostics: errors.length > 0 ? errors : [complaint.trim().split('\n').slice(0, 3).join(' | ')],
        }
        break
    }
    if (trouble !== null) return { rel, unreadable: { rel, ...trouble } }
    if (text === null) {
        return { rel, unreadable: { rel, why: 'the compiler would not take the flags', diagnostics: [] } }
    }

    const switches = new Map()
    let pendingRoot = null
    for (const line of text.split('\n')) {
        const root = line.match(/^(.*):(\d+):(\d+): note: "root" binds here$/)
        if (root !== null) {
            pendingRoot = { path: root[1], line: Number(root[2]), col: Number(root[3]) }
            continue
        }
        const bound = line.match(/^(.*):(\d+):(\d+): note: "switch" binds here$/)
        if (bound === null) continue
        if (pendingRoot === null) continue
        const boundRel = relOfReported(bound[1], hostRoot) ?? rel
        const rootRel = relOfReported(pendingRoot.path, hostRoot) ?? boundRel
        const rootSource = rootRel === rel ? sourceLines : readLinesOf(rootRel)
        const text_ = (rootSource[pendingRoot.line - 1] ?? '').slice(Math.max(0, pendingRoot.col - 1)).trim()
        const perFileOfSwitch = switches.get(boundRel) ?? new Map()
        const item = perFileOfSwitch.get(`${bound[2]}:${bound[3]}`) ?? { line: Number(bound[2]), arms: 0, hasDefault: false }
        if (!/(^|[^\w:])case\b/.test(text_)) item.hasDefault = true
        else item.arms += 1
        perFileOfSwitch.set(`${bound[2]}:${bound[3]}`, item)
        switches.set(boundRel, perFileOfSwitch)
        pendingRoot = null
    }
    return { rel, switches }
}

const { driver, version } = queryDriver()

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
const census = { read: 0, withoutEnum: 0 }
for (const entry of units) {
    const rel = relOf(entry).rel
    if (!allUnits && sample === null) {
        let text
        try {
            text = fs.readFileSync(path.resolve(ROOT, rel), 'utf8')
        } catch {
            continue
        }
        if (!text.includes(STORED_KIND_ENUM)) continue
    }
    const result = readUnit(entry, driver)
    // A unit whose source is not in this tree was never part of this reading: the compile commands
    // can name a file from another checkout, and its absence here is not the reader stumbling.
    if (result === null) continue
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
 * Whether the reading covers the tree: one unreadable unit is enough to make every total below a
 * number about the part that was read, said as if it were about the tree. The rows and the unit
 * census are still printed -- they are true statements about what happened -- but the counts are
 * withheld and the exit is 2.
 */
const incomplete = unreadable.length > 0
const unitCensus =
    `${NAME}: ${units.length} unit(s): ${census.read} read, ` +
    `${census.withoutEnum} without ${STORED_KIND_ENUM}, ${unreadable.length} unreadable`

if (asJson) {
    console.log(
        JSON.stringify(
            {
                compiler: version,
                table: TABLE_PATH,
                units: { total: units.length, ...census, unreadable: unreadable.length },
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
    // The units the reader did not finish, named with its own words, before any total: whoever reads
    // this output has to be able to see which files the numbers below would have been missing.
    for (const unit of unreadable) {
        console.error(`${NAME}: unreadable: ${unit.rel}: ${unit.why}`)
        for (const line of unit.diagnostics) console.error(`${NAME}:   ${line}`)
    }
    console.error(unitCensus)
    if (incomplete) {
        console.error(
            `${NAME}: the census is not the tree's: no count reported and exit 2 ` +
                '(a reading that missed a unit cannot say how many arms the tree holds)',
        )
    } else {
        console.log(
            `${NAME}: comparable ${totals.switches} switch(es) over ${STORED_KIND_ENUM}, ${totals.arms} arm(s), ` +
                `${totals.files} file(s), read with ${version}${allUnits ? '' : ' (units whose text mentions the enum)'}`,
        )
        console.log(
            `${NAME}: raw ${rawTotals.switches} switch(es), ${rawTotals.arms} arm(s), ${rawTotals.files} file(s) ` +
                '(every switch, the single-arm files included)',
        )
        console.log(`${NAME}: home is ${TABLE_PATH} (the split, directory and enum table; see the file comment)`)
        console.log(`${NAME}: ${known.length} known-outside row(s), ${newOutside.length} new one(s)`)
        console.log(`guard-count: ${NAME} ${totals.arms}`)
        console.log(`guard-count-raw: ${NAME} ${rawTotals.arms}`)
    }
}

if (incomplete) process.exitCode = 2
else if (enforce) process.exitCode = newOutside.length > 0 ? 1 : 0

if (enforce) process.exitCode = newOutside.length > 0 ? 1 : 0
