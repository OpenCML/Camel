// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The whole-layer GC switch's pure half: which entries it may rewrite, how the switch is written into
// one case's arguments, and how the collector's own count report is read back. Keeping these rules
// here makes the selection, the rewrite and the report format testable without starting a case or
// building a compiler.

export const GC_MODES = Object.freeze(['counts', 'count'])

// An information subcommand answers from the compiler's own text and starts no graph, so it is not a
// case this switch may put a collector setting in front of.
export const INFORMATION_SUBCOMMANDS = new Set(['docs', 'about', 'zen', 'explain', 'check', 'check-module', 'inspect'])

export const GC_KINDS = new Set(['behavior', 'negative', 'positive', 'snapshot'])

// The words the collector setting owns. `kind` and `counts` are the two this switch decides; the
// rest of a setting's words are kept as the plan wrote them.
const GC_KIND_WORD = /^kind(?:=|$)/
const COUNTS_WORD = 'counts'

// Options that take a value and may stand before the case. A scanner that does not skip the value
// can read a value that happens to be `--gc` as the setting. The table names only options the plans
// use with a separate value; an option written as `option=value` is one token and needs no entry.
const VALUE_OPTIONS = new Set([
    '--apply-camel-pass',
    '--arg',
    '--camel-pass',
    '--coll',
    '--color',
    '--commit-check',
    '--devices',
    '--diag-format',
    '--error-format',
    '--fact',
    '--facts',
    '--gc-stress',
    '--graph-gc-mb',
    '--graph-space-limit-mb',
    '--include',
    '--instances',
    '--log-include',
    '--log-level',
    '--max-errors',
    '--max-macro-depth',
    '--max-recursion-depth',
    '--max-static-rounds',
    '--max-warning',
    '--max-warnings',
    '--meta-space-limit-mb',
    '--native-stack-guard',
    '--ops',
    '--output-format',
    '--passes',
    '--perm-space-limit-mb',
    '--quote-prefer',
    '--resources',
    '--reuse',
    '--space-segment-kb',
    '--spaces',
    '--tab-size',
    '--tags',
    '--tensor-isa',
    '--threads',
    '--time-phases',
    '--timeit',
    '--trace',
    '-E',
    '-I',
    '-N',
    '-O',
    '-T',
    '-n',
    '-o',
    '-s',
    '-t',
])

const SITE_LINE = /^\[camel\] GC counts (premature|leak): site=(.+?) directory=(.+?) kind=(\d+) type=(\S+) object=(\S+) thread=(\d+)$/
const SUMMARY_LINE = /^\[camel\] GC counts: premature=(\d+) leak=(\d+)(?: \((first mismatches listed)\))?$/
const DIRECTORY_LINE = /^\[camel\] GC counts directory (.+?): premature=(\d+) leak=(\d+)$/

export const GC_REASONS = Object.freeze([
    'kind-count',
    'counts-check',
    'tool',
    'kind',
    'sweep=false',
    'known_fail',
    'build',
    'not-run',
    'gc-refusal',
    'unparsed',
])

export function gcModeWord(mode) {
    if (!GC_MODES.includes(mode)) {
        throw new Error(`unknown GC mode '${mode}'; expected counts or count`)
    }
    return mode
}

// A refusal for the flags that answer a question or write the tree instead of running the selected
// cases. `--selection-cases` and `--selection-empty` are the wrapper's own transport for a
// `--changed` narrowing; they are accepted when that wrapper supplied them and refused when a caller
// writes them directly, so a rerun of one recorded selection is not mistaken for a whole-layer one.
export function gcModeRefusal({
    compileOnly = false,
    updateGolden = false,
    listKnown = false,
    listCases = false,
    printTimeSensitive = false,
    selectionCases = false,
    selectionEmpty = false,
    changedNarrowing = false,
} = {}) {
    const flags = []
    if (listKnown) flags.push('--list-known')
    if (printTimeSensitive) flags.push('--print-time-sensitive')
    if (selectionCases && !changedNarrowing) flags.push('--selection-cases')
    if (selectionEmpty && !changedNarrowing) flags.push('--selection-empty')
    if (listCases) flags.push('--list-cases')
    if (compileOnly) flags.push('--compile-only')
    if (updateGolden) flags.push('--update-golden')
    if (flags.length === 0) return null
    return `--gc-mode runs the selected cases and reads their GC output; it cannot be combined with ${flags.join(', ')}.`
}

// `counts` reads the allocation site each report names, and only a Debug build records that site.
// The build is the one the binary answers with, not the label the caller wrote.
export function gcModeBuildRefusal(mode, buildWord) {
    if (mode !== 'counts') return null
    if (buildWord === 'Debug') return null
    const actual = formatBuildWord(buildWord)
    return `--gc-mode counts reads allocation sites, which only the Debug build records; this binary answers ${actual} (build it with --build debug).`
}

function specWords(specs) {
    const words = []
    for (const spec of specs) {
        for (const word of String(spec).split(',')) {
            if (word !== '') words.push(word)
        }
    }
    return words
}

function settingSpec(words) {
    return words.join(',')
}

function effectiveKind(gcSpecs) {
    let kind = 'mark-sweep'
    for (const spec of gcSpecs) {
        for (const word of String(spec).split(',')) {
            if (word.startsWith('kind=')) kind = word.slice('kind='.length)
        }
    }
    return kind
}

function hasCountsCheck(checkSpecs) {
    for (const spec of checkSpecs) {
        for (const word of String(spec).split(',')) {
            if (word === COUNTS_WORD) return true
        }
    }
    return false
}

// Reads the words before the case and keeps the rest of the prefix as it was. `gc` and `check` are
// the setting tokens; `kept` is every other token, with the values of value-taking options kept
// beside their option rather than inspected for GC words.
export function scanGcArgs(args, casePath) {
    const caseIndex = args.indexOf(casePath)
    if (caseIndex < 0) return { caseIndex, malformed: false, gc: [], check: [], kept: [] }
    const gc = []
    const check = []
    const kept = []
    let malformed = false
    for (let index = 0; index < caseIndex; index += 1) {
        const word = String(args[index])
        if (word === '--gc') {
            if (index + 1 >= caseIndex) {
                malformed = true
                continue
            }
            gc.push(String(args[index + 1]))
            index += 1
            continue
        }
        if (word.startsWith('--gc=')) {
            gc.push(word.slice('--gc='.length))
            continue
        }
        if (word === '--gc-check') {
            if (index + 1 >= caseIndex) {
                malformed = true
                continue
            }
            check.push(String(args[index + 1]))
            index += 1
            continue
        }
        if (word.startsWith('--gc-check=')) {
            check.push(word.slice('--gc-check='.length))
            continue
        }
        kept.push(args[index])
        if (VALUE_OPTIONS.has(word) && index + 1 < caseIndex) {
            index += 1
            kept.push(args[index])
        }
    }
    return { caseIndex, malformed, gc, check, kept }
}

function hasGcAfterCase(args, caseIndex) {
    const casePath = args[caseIndex]
    for (let index = caseIndex + 1; index < args.length; index += 1) {
        const word = String(args[index])
        if (word === casePath) continue
        if (word === '--gc' || word === '--gc-check' || word.startsWith('--gc=') || word.startsWith('--gc-check=')) {
            return true
        }
    }
    return false
}

// `null` means the entry is in scope; otherwise the reason it was left out. The caller supplies the
// facts it already knows (the tool and kind, a build skip, the effective GC words) and this function
// applies only the rules about what the switch may rewrite.
export function classifyGcTest({
    mode,
    tool,
    kind,
    knownFail = false,
    sweep = undefined,
    buildSkipped = false,
    gcRefusal = false,
    args = [],
    casePath,
}) {
    gcModeWord(mode)
    if ((tool || 'camel') !== 'camel') return 'tool'
    if (!GC_KINDS.has(kind || 'behavior')) return 'kind'
    if (knownFail) return 'known_fail'
    if (sweep === false) return 'sweep=false'
    if (buildSkipped) return 'build'
    if (gcRefusal) return 'gc-refusal'
    const caseIndex = args.indexOf(casePath)
    if (caseIndex < 0) return 'not-run'
    if (INFORMATION_SUBCOMMANDS.has(String(args[0])) || args[0] === '--version' || args[0] === '--help') {
        return 'not-run'
    }
    const scanned = scanGcArgs(args, casePath)
    if (scanned.malformed || hasGcAfterCase(args, caseIndex)) return 'unparsed'
    if (mode === 'counts' && effectiveKind(scanned.gc) === 'count') return 'kind-count'
    if (mode === 'count' && hasCountsCheck(scanned.check)) return 'counts-check'
    return null
}

// Rewrites one selected entry's expanded arguments. The GC settings are removed from wherever they
// were written before the case, merged into at most one `--gc` and one `--gc-check`, and put at the
// front; the case, its pass words and every other option keep their order. The mode word is written
// last and any earlier spelling of that word is dropped, so applying this function twice gives the
// same arguments as applying it once.
export function rewriteGcArgs(args, casePath, mode) {
    gcModeWord(mode)
    const scanned = scanGcArgs(args, casePath)
    if (scanned.caseIndex < 0 || scanned.malformed) return null
    if (hasGcAfterCase(args, scanned.caseIndex)) return null
    if (INFORMATION_SUBCOMMANDS.has(String(args[0])) || args[0] === '--version' || args[0] === '--help') {
        return null
    }
    if (mode === 'counts' && effectiveKind(scanned.gc) === 'count') return null

    const gcWords = specWords(scanned.gc)
    let gcSpec
    if (mode === 'count') {
        gcSpec = settingSpec([...gcWords.filter((word) => !GC_KIND_WORD.test(word)), 'kind=count'])
    } else {
        gcSpec = settingSpec(gcWords)
    }

    const checkWords = specWords(scanned.check)
    let checkSpec
    if (mode === 'counts') {
        const seen = new Set()
        const words = []
        for (const word of checkWords) {
            if (word !== COUNTS_WORD) {
                words.push(word)
                continue
            }
            if (seen.has(COUNTS_WORD)) continue
            seen.add(COUNTS_WORD)
            words.push(word)
        }
        if (!seen.has(COUNTS_WORD)) words.push(COUNTS_WORD)
        checkSpec = settingSpec(words)
    } else {
        checkSpec = settingSpec(checkWords)
    }

    const prefix = []
    if (mode === 'count' || gcSpec !== '') prefix.push('--gc', gcSpec)
    if (checkSpec !== '') prefix.push('--gc-check', checkSpec)
    return [...prefix, ...scanned.kept, ...args.slice(scanned.caseIndex)]
}

// Reads the collector's count report out of a case's stderr or combined output. A report starts at
// its summary line; the site lines listed before that summary belong to it, and the directory totals
// after it do too. A case may print more than one report (a stress re-run, a second major
// collection), so every report is returned rather than only the last.
export function parseGcCountsReports(text) {
    const reports = []
    let pendingSites = []
    let current = null
    for (const raw of String(text ?? '').split(/\r?\n/)) {
        const line = raw.trimEnd()
        let match = SITE_LINE.exec(line)
        if (match) {
            pendingSites.push({
                kind: match[1],
                site: match[2],
                directory: match[3],
                kindId: Number(match[4]),
                typeName: match[5],
                object: match[6],
                thread: Number(match[7]),
            })
            current = null
            continue
        }
        match = SUMMARY_LINE.exec(line)
        if (match) {
            current = {
                premature: Number(match[1]),
                leak: Number(match[2]),
                truncated: match[3] !== undefined,
                sites: pendingSites,
                directories: [],
            }
            reports.push(current)
            pendingSites = []
            continue
        }
        match = DIRECTORY_LINE.exec(line)
        if (match && current) {
            current.directories.push({
                directory: match[1],
                premature: Number(match[2]),
                leak: Number(match[3]),
            })
        }
    }
    return reports
}

function sortedEntries(map) {
    return [...map.entries()].sort((left, right) => {
        const a = left[0]
        const b = right[0]
        return a < b ? -1 : a > b ? 1 : 0
    })
}

function bump(bucket, test, premature, leak) {
    bucket.tests.add(test)
    bucket.reports += 1
    bucket.maxPremature = Math.max(bucket.maxPremature, premature)
    bucket.maxLeak = Math.max(bucket.maxLeak, leak)
}

function siteLine(bucket) {
    return (
        `[gc-attribution] site ${bucket.site} directory=${bucket.directory} kind=${bucket.kindId}: ` +
        `tests=${bucket.tests.size} reports=${bucket.reports} ` +
        `max_premature=${bucket.maxPremature} max_leak=${bucket.maxLeak}`
    )
}

function directoryLine(directory, bucket) {
    return (
        `[gc-attribution] directory ${directory}: tests=${bucket.tests.size} reports=${bucket.reports} ` +
        `max_premature=${bucket.maxPremature} max_leak=${bucket.maxLeak}`
    )
}

// Aggregates the reports by directory and by allocation site. A test that reported twice is counted
// once in `tests` and twice in `reports`; the counts are the largest report, not a sum, because a
// re-run reports the same live sites again. `tests` without a report are left for the caller's
// injection list: an absent report is not a zero report and is never counted as one.
export function aggregateGcReports(records, selected) {
    const directories = new Map()
    const sites = new Map()
    const unknownDirectory = { tests: new Set(), reports: 0, maxPremature: 0, maxLeak: 0 }
    const unknownSite = { tests: new Set(), reports: 0, maxPremature: 0, maxLeak: 0 }
    const testsWithReport = new Set()
    let reportCount = 0
    let cleanReports = 0
    let nonzeroReports = 0
    let truncatedReports = 0

    for (const record of records) {
        const test = record.test
        if (record.reports.length > 0) testsWithReport.add(test)
        for (const report of record.reports) {
            reportCount += 1
            if (report.premature === 0 && report.leak === 0) cleanReports += 1
            else nonzeroReports += 1
            if (report.truncated) truncatedReports += 1

            const seenDirectories = new Set()
            for (const row of report.directories) {
                if (row.directory === 'unknown') {
                    if (!seenDirectories.has(`unknown:${row.directory}`)) {
                        bump(unknownDirectory, test, row.premature, row.leak)
                        seenDirectories.add(`unknown:${row.directory}`)
                    }
                    continue
                }
                if (!directories.has(row.directory)) {
                    directories.set(row.directory, { tests: new Set(), reports: 0, maxPremature: 0, maxLeak: 0 })
                }
                if (!seenDirectories.has(`directory:${row.directory}`)) {
                    bump(directories.get(row.directory), test, row.premature, row.leak)
                    seenDirectories.add(`directory:${row.directory}`)
                }
            }

            const perSite = new Map()
            let unknownSitePremature = 0
            let unknownSiteLeak = 0
            let sawUnknownSite = false
            for (const row of report.sites) {
                if (row.site === 'unknown') {
                    // A site row carries its kind and no numbers; the count of rows of each kind is
                    // this report's unknown-site total. Reading a number off the row made the
                    // aggregate's maximum NaN, which a reader cannot compare with zero.
                    sawUnknownSite = true
                    if (row.kind === 'premature') unknownSitePremature += 1
                    else if (row.kind === 'leak') unknownSiteLeak += 1
                    continue
                }
                const key = `${row.site}\u0000${row.directory}\u0000${row.kindId}`
                if (!perSite.has(key)) {
                    perSite.set(key, { ...row, premature: 0, leak: 0 })
                }
                perSite.get(key)[row.kind] += 1
            }
            if (sawUnknownSite) bump(unknownSite, test, unknownSitePremature, unknownSiteLeak)
            for (const row of perSite.values()) {
                const key = `${row.site}\u0000${row.directory}\u0000${row.kindId}`
                if (!sites.has(key)) {
                    sites.set(key, {
                        site: row.site,
                        directory: row.directory,
                        kindId: row.kindId,
                        tests: new Set(),
                        reports: 0,
                        maxPremature: 0,
                        maxLeak: 0,
                    })
                }
                bump(sites.get(key), test, row.premature, row.leak)
            }
        }
    }

    return {
        selected,
        injected: null,
        testsWithReport: testsWithReport.size,
        testsWithoutReport: null,
        reports: reportCount,
        cleanReports,
        nonzeroReports,
        truncatedReports,
        directories,
        sites,
        unknownDirectory,
        unknownSite,
    }
}

export function formatBuildWord(buildWord) {
    if (buildWord === 'Debug') return 'debug'
    if (buildWord === 'Build') return 'release'
    if (buildWord) return String(buildWord).toLowerCase()
    return 'unknown'
}

export function gcModeSummaryLine({ mode, selected, injected, excluded, byReason = {}, buildWord = null }) {
    const parts = GC_REASONS.filter((reason) => (byReason[reason] || 0) > 0).map(
        (reason) => `${reason}=${byReason[reason]}`,
    )
    return (
        `[gc-mode] ${mode} | selected=${selected} | injected=${injected} | excluded=${excluded}` +
        (parts.length > 0 ? ` (${parts.join(', ')})` : '') +
        ` | build=${formatBuildWord(buildWord)}`
    )
}

// The closing block a whole-layer counts reading carries. It says how many selected entries the
// switch rewrote and which of them produced a report; the number that did not is a separate count,
// not a zero, and the directory and site rows are read only from reports that were printed. An
// explicit not-observed line names the size of the unobserved set so a clean summary cannot stand in
// for a covered one.
export function formatGcAttribution({
    mode,
    selected,
    injected,
    buildSkipped = 0,
    records = [],
}) {
    const aggregate = aggregateGcReports(records, selected)
    aggregate.injected = injected
    aggregate.testsWithoutReport = Math.max(0, injected - aggregate.testsWithReport)
    const lines = [
        `[gc-attribution] mode=${mode} tests=${selected} injected=${injected} ` +
            `tests_with_report=${aggregate.testsWithReport} tests_without_report=${aggregate.testsWithoutReport} ` +
            `reports=${aggregate.reports} clean_reports=${aggregate.cleanReports} ` +
            `nonzero_reports=${aggregate.nonzeroReports} build_skipped=${buildSkipped}`,
    ]
    for (const [directory, bucket] of sortedEntries(aggregate.directories)) {
        lines.push(directoryLine(directory, bucket))
    }
    for (const [, bucket] of sortedEntries(aggregate.sites)) {
        lines.push(siteLine(bucket))
    }
    lines.push(
        `[gc-attribution] unknown-directory: tests=${aggregate.unknownDirectory.tests.size} ` +
            `reports=${aggregate.unknownDirectory.reports} max_premature=${aggregate.unknownDirectory.maxPremature} ` +
            `max_leak=${aggregate.unknownDirectory.maxLeak}`,
    )
    lines.push(
        `[gc-attribution] unknown-site: tests=${aggregate.unknownSite.tests.size} ` +
            `reports=${aggregate.unknownSite.reports} max_premature=${aggregate.unknownSite.maxPremature} ` +
            `max_leak=${aggregate.unknownSite.maxLeak}`,
    )
    lines.push(`[gc-attribution] site-truncated-reports=${aggregate.truncatedReports}`)
    if (aggregate.reports === 0) {
        lines.push(
            `[gc-attribution] not-observed: no counts report in this run; no site or directory is ` +
                `claimed clean (${injected} injected test(s))`,
        )
    } else if (aggregate.testsWithoutReport > 0) {
        lines.push(
            `[gc-attribution] not-observed: ${aggregate.testsWithoutReport} injected test(s) printed no ` +
                'counts report; they are not a zero and no site or directory is claimed clean for them',
        )
    }
    return lines
}