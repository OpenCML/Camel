// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The whole-layer GC switch's own cases: what it selects, how it merges the existing GC words, what
// it refuses, and how the collector's count report is read into an attribution block. The pure
// module carries every rule; the two child-process checks pin the runner and the wrapper refusal
// before either one reaches a build.

import { test } from 'node:test'
import assert from 'node:assert/strict'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import {
    aggregateGcReports,
    classifyGcTest,
    formatGcAttribution,
    gcModeBuildRefusal,
    gcModeRefusal,
    gcModeSummaryLine,
    parseGcCountsReports,
    rewriteGcArgs,
    scanGcArgs,
} from './gc-mode.mjs'

const here = path.dirname(fileURLToPath(import.meta.url))
const repo = path.resolve(here, '..', '..')
const casePath = path.join(repo, 'test', 'cases', 'tools', 'gc_probe.cml')

function nodeCli(script, args) {
    return spawnSync(process.execPath, [path.join(repo, script), ...args], {
        cwd: repo,
        encoding: 'utf8',
        env: { ...process.env, CAMEL_READING_BASE: '' },
    })
}

test('counts adds the count check and leaves the case and pass words alone', () => {
    assert.deepEqual(rewriteGcArgs(['--gc', 'kind=mark-sweep', casePath, 'std::fvm'], casePath, 'counts'), [
        '--gc',
        'kind=mark-sweep',
        '--gc-check',
        'counts',
        casePath,
        'std::fvm',
    ])
    assert.deepEqual(rewriteGcArgs([casePath, 'std::nvm'], casePath, 'counts'), [
        '--gc-check',
        'counts',
        casePath,
        'std::nvm',
    ])
    assert.deepEqual(rewriteGcArgs(['--gc', 'large_budget_mb=4', casePath], casePath, 'counts'), [
        '--gc',
        'large_budget_mb=4',
        '--gc-check',
        'counts',
        casePath,
    ])
    assert.deepEqual(rewriteGcArgs(['--gc-stress', 'alloc=3,safepoint=1', casePath, 'std::fvm'], casePath, 'counts'), [
        '--gc-check',
        'counts',
        '--gc-stress',
        'alloc=3,safepoint=1',
        casePath,
        'std::fvm',
    ])
})

test('count replaces kind and does not invent a count check', () => {
    assert.deepEqual(rewriteGcArgs(['--gc', 'kind=mark-sweep', casePath, 'std::jit'], casePath, 'count'), [
        '--gc',
        'kind=count',
        casePath,
        'std::jit',
    ])
    assert.deepEqual(rewriteGcArgs([casePath, 'std::nvm'], casePath, 'count'), [
        '--gc',
        'kind=count',
        casePath,
        'std::nvm',
    ])
    assert.deepEqual(rewriteGcArgs(['--gc', 'kind=count', casePath, 'std::nvm'], casePath, 'count'), [
        '--gc',
        'kind=count',
        casePath,
        'std::nvm',
    ])
    assert.deepEqual(rewriteGcArgs(['--gc-check', 'foreign', casePath, 'std::nvm'], casePath, 'count'), [
        '--gc',
        'kind=count',
        '--gc-check',
        'foreign',
        casePath,
        'std::nvm',
    ])
})

test('duplicate GC options merge and the mode word is the effective one', () => {
    assert.deepEqual(
        rewriteGcArgs(['--gc', 'large_budget_mb=4', '--gc', 'kind=mark-sweep', casePath], casePath, 'count'),
        ['--gc', 'large_budget_mb=4,kind=count', casePath],
    )
    assert.deepEqual(
        rewriteGcArgs(['--gc', 'kind=mark-sweep', '--gc', 'kind=count', casePath], casePath, 'count'),
        ['--gc', 'kind=count', casePath],
    )
    assert.deepEqual(
        rewriteGcArgs(['--gc-check', 'counts', '--gc-check', 'verify=both', casePath], casePath, 'counts'),
        ['--gc-check', 'counts,verify=both', casePath],
    )
    assert.deepEqual(
        rewriteGcArgs(['--gc-check', 'foreign', '--gc-check', 'verify=both', casePath], casePath, 'counts'),
        ['--gc-check', 'foreign,verify=both,counts', casePath],
    )
    assert.deepEqual(
        rewriteGcArgs(['--gc', 'kind=count,kind=mark-sweep', casePath], casePath, 'counts'),
        ['--gc', 'kind=count,kind=mark-sweep', '--gc-check', 'counts', casePath],
    )
    assert.deepEqual(
        rewriteGcArgs(['--gc=large_budget_mb=4', '--gc-check=foreign', casePath], casePath, 'counts'),
        ['--gc', 'large_budget_mb=4', '--gc-check', 'foreign,counts', casePath],
    )
})

test('a value of another option is never read as a GC setting', () => {
    assert.deepEqual(
        rewriteGcArgs(['--arg', '--gc', '--gc-check', 'counts', casePath], casePath, 'counts'),
        ['--gc-check', 'counts', '--arg', '--gc', casePath],
    )
    assert.deepEqual(
        rewriteGcArgs(['--timeit', '2', '--gc', 'kind=mark-sweep', casePath, 'std::fvm'], casePath, 'count'),
        ['--gc', 'kind=count', '--timeit', '2', casePath, 'std::fvm'],
    )
})

test('GC words after the case are a pass, not a setting', () => {
    const args = [casePath, 'std::fvm', '--gc-check', 'counts']
    assert.equal(rewriteGcArgs(args, casePath, 'counts'), null)
    assert.equal(classifyGcTest({ mode: 'counts', kind: 'behavior', args, casePath }), 'unparsed')
})

test('rewriting is idempotent for every covered shape', () => {
    const shapes = [
        [casePath, 'std::nvm'],
        ['--gc', 'kind=mark-sweep', casePath, 'std::fvm'],
        ['--gc', 'large_budget_mb=4', '--gc', 'kind=mark-sweep', casePath],
        ['--gc-check', 'counts', '--gc-check', 'verify=both', casePath],
        ['--gc-check', 'foreign', casePath, 'std::fvm'],
        ['--gc-stress', 'alloc=3,safepoint=1', casePath, 'std::nvm'],
        ['--arg', '--gc', casePath, 'std::nvm'],
    ]
    for (const mode of ['counts', 'count']) {
        for (const args of shapes) {
            const once = rewriteGcArgs(args, casePath, mode)
            assert.ok(once, `${mode} should rewrite ${JSON.stringify(args)}`)
            assert.deepEqual(rewriteGcArgs(once, casePath, mode), once, `${mode} twice: ${JSON.stringify(args)}`)
            const scanned = scanGcArgs(once, casePath)
            assert.ok(scanned.gc.length <= 1)
            assert.ok(scanned.check.length <= 1)
        }
    }
})

test('the selection names each excluded entry by its reason', () => {
    const common = { mode: 'counts', kind: 'behavior', args: [casePath], casePath }
    assert.equal(classifyGcTest({ ...common, tool: 'node' }), 'tool')
    assert.equal(classifyGcTest({ ...common, kind: 'benchmark' }), 'kind')
    assert.equal(classifyGcTest({ ...common, kind: 'differential' }), 'kind')
    assert.equal(classifyGcTest({ ...common, knownFail: true }), 'known_fail')
    assert.equal(classifyGcTest({ ...common, sweep: false }), 'sweep=false')
    assert.equal(classifyGcTest({ ...common, buildSkipped: true }), 'build')
    assert.equal(classifyGcTest({ ...common, gcRefusal: true }), 'gc-refusal')
    assert.equal(classifyGcTest({ ...common, args: ['docs', casePath] }), 'not-run')
    assert.equal(classifyGcTest({ ...common, args: ['--version'] }), 'not-run')
    assert.equal(classifyGcTest({ ...common, args: ['--help', casePath] }), 'not-run')
    assert.equal(classifyGcTest({ ...common, args: [] }), 'not-run')
    assert.equal(classifyGcTest({ ...common, kind: 'positive' }), null)
    assert.equal(classifyGcTest({ ...common, kind: 'snapshot' }), null)
    assert.equal(classifyGcTest({ ...common, args: ['--gc-check', 'counts', casePath] }), null)
})

test('a known failure outranks a sweep exclusion, as the rules table orders them', () => {
    assert.equal(
        classifyGcTest({
            mode: 'counts',
            kind: 'behavior',
            knownFail: true,
            sweep: false,
            args: [casePath],
            casePath,
        }),
        'known_fail',
    )
})

test('count mode excludes the tests that already read a counts report and counts mode excludes Count tests', () => {
    assert.equal(
        classifyGcTest({
            mode: 'count',
            kind: 'behavior',
            args: ['--gc-check', 'counts', casePath],
            casePath,
        }),
        'counts-check',
    )
    assert.equal(
        classifyGcTest({
            mode: 'count',
            kind: 'behavior',
            args: ['--gc-check', 'counts', '--gc-check', 'verify=both', casePath],
            casePath,
        }),
        'counts-check',
    )
    assert.equal(
        classifyGcTest({
            mode: 'counts',
            kind: 'behavior',
            args: ['--gc', 'kind=count', casePath],
            casePath,
        }),
        'kind-count',
    )
    assert.equal(
        classifyGcTest({
            mode: 'counts',
            kind: 'behavior',
            args: ['--gc', 'kind=count,kind=mark-sweep', casePath],
            casePath,
        }),
        null,
    )
    assert.equal(
        classifyGcTest({
            mode: 'count',
            kind: 'behavior',
            args: ['--gc', 'kind=count', casePath],
            casePath,
        }),
        null,
    )
})

test('a report is read from its site lines, its summary and its directory totals', () => {
    const stderr = [
        '[camel] GC counts premature: site=src/kernel/core/mm/gen.cpp:123 directory=src/kernel/core/mm kind=7 type=Struct object=0x1 thread=1',
        '[camel] GC counts leak: site=src/kernel/core/mm/gen.cpp:124 directory=src/kernel/core/mm kind=7 type=Struct object=0x2 thread=1',
        '[camel] GC counts: premature=1 leak=1',
        '[camel] GC counts directory src/kernel/core/mm: premature=1 leak=1',
        '[camel] GC counts: premature=0 leak=0',
    ].join('\n')
    const reports = parseGcCountsReports(stderr)
    assert.equal(reports.length, 2)
    assert.equal(reports[0].premature, 1)
    assert.equal(reports[0].leak, 1)
    assert.equal(reports[0].sites.length, 2)
    assert.equal(reports[0].sites[0].site, 'src/kernel/core/mm/gen.cpp:123')
    assert.equal(reports[0].directories.length, 1)
    assert.equal(reports[0].directories[0].directory, 'src/kernel/core/mm')
    assert.equal(reports[0].truncated, false)
    assert.equal(reports[1].premature, 0)
    assert.equal(reports[1].sites.length, 0)
})

test('truncation and unknown names are read as printed', () => {
    const reports = parseGcCountsReports(
        [
            '[camel] GC counts premature: site=unknown directory=unknown kind=0 type=Unknown object=0x0 thread=0',
            '[camel] GC counts: premature=90 leak=0 (first mismatches listed)',
            '[camel] GC counts directory unknown: premature=90 leak=0',
        ].join('\n'),
    )
    assert.equal(reports.length, 1)
    assert.equal(reports[0].truncated, true)
    assert.equal(reports[0].sites[0].site, 'unknown')
    assert.equal(reports[0].directories[0].directory, 'unknown')
})

test('an unknown site row is counted from its kind, not read as a number', () => {
    const reports = parseGcCountsReports(
        [
            '[camel] GC counts leak: site=unknown directory=unknown kind=6 type=Tuple object=0x1 thread=0',
            '[camel] GC counts leak: site=unknown directory=unknown kind=6 type=Tuple object=0x2 thread=0',
            '[camel] GC counts premature: site=unknown directory=unknown kind=1 type=String object=0x3 thread=0',
            '[camel] GC counts: premature=1 leak=2',
            '[camel] GC counts directory unknown: premature=1 leak=2',
        ].join('\n'),
    )
    assert.equal(reports[0].sites.length, 3)
    const lines = formatGcAttribution({
        mode: 'counts',
        selected: 1,
        injected: 1,
        buildSkipped: 0,
        records: [{ test: 'p/a', reports }],
    })
    assert.ok(
        lines.includes('[gc-attribution] unknown-site: tests=1 reports=1 max_premature=1 max_leak=2'),
    )
    assert.ok(!lines.some((line) => line.includes('NaN')))
})

test('the aggregate keeps the largest report, counts re-runs, and does not turn an absent report into zero', () => {
    const directory = { directory: 'src/a.cpp', premature: 2, leak: 1 }
    const site = {
        kind: 'premature',
        site: 'src/a.cpp:10',
        directory: 'src/a.cpp',
        kindId: 1,
        object: '0x1',
        thread: 1,
    }
    const reportsForA = [
        { premature: 2, leak: 1, truncated: false, sites: [site, { ...site, object: '0x3' }], directories: [directory] },
        { premature: 1, leak: 0, truncated: false, sites: [site], directories: [{ directory: 'src/a.cpp', premature: 1, leak: 0 }] },
    ]
    const reportsForB = [
        {
            premature: 0,
            leak: 0,
            truncated: true,
            sites: [],
            directories: [{ directory: 'unknown', premature: 7, leak: 0 }],
        },
    ]
    const records = [
        { test: 'p/a', reports: reportsForA },
        { test: 'p/b', reports: reportsForB },
    ]
    const aggregate = aggregateGcReports(records, 5)
    assert.equal(aggregate.testsWithReport, 2)
    assert.equal(aggregate.reports, 3)
    assert.equal(aggregate.cleanReports, 1)
    assert.equal(aggregate.nonzeroReports, 2)
    assert.equal(aggregate.truncatedReports, 1)
    assert.equal(aggregate.directories.get('src/a.cpp').reports, 2)
    assert.equal(aggregate.directories.get('src/a.cpp').tests.size, 1)
    assert.equal(aggregate.directories.get('src/a.cpp').maxPremature, 2)
    assert.equal(aggregate.unknownDirectory.reports, 1)
    assert.equal(aggregate.unknownDirectory.maxPremature, 7)
    assert.equal(aggregate.sites.size, 1)
    const siteBucket = [...aggregate.sites.values()][0]
    assert.equal(siteBucket.site, 'src/a.cpp:10')
    assert.equal(siteBucket.directory, 'src/a.cpp')
    assert.equal(siteBucket.kindId, 1)
    assert.equal(siteBucket.maxPremature, 2)
    assert.equal(siteBucket.reports, 2)

    const lines = formatGcAttribution({ mode: 'counts', selected: 7, injected: 5, buildSkipped: 2, records })
    const heading = lines[0]
    assert.match(heading, /^\[gc-attribution\] mode=counts tests=7 injected=5 tests_with_report=2 tests_without_report=3 reports=3 /)
    assert.match(heading, /clean_reports=1 nonzero_reports=2 build_skipped=2$/)
    assert.ok(
        lines.includes(
            '[gc-attribution] directory src/a.cpp: tests=1 reports=2 max_premature=2 max_leak=1',
        ),
    )
    assert.ok(
        lines.includes(
            '[gc-attribution] site src/a.cpp:10 directory=src/a.cpp kind=1: tests=1 reports=2 max_premature=2 max_leak=0',
        ),
    )
    assert.ok(lines.includes('[gc-attribution] unknown-directory: tests=1 reports=1 max_premature=7 max_leak=0'))
    assert.ok(lines.includes('[gc-attribution] site-truncated-reports=1'))
    assert.ok(lines.some((line) => line.startsWith('[gc-attribution] not-observed: 3 injected test(s)')))
})

test('no report prints no clean site and no zero', () => {
    const lines = formatGcAttribution({ mode: 'counts', selected: 3, injected: 3, buildSkipped: 0, records: [] })
    assert.match(lines[0], /tests_with_report=0 tests_without_report=3 reports=0 clean_reports=0 nonzero_reports=0/)
    assert.ok(lines.some((line) => line.startsWith('[gc-attribution] not-observed: no counts report')))
    assert.ok(!lines.some((line) => line.startsWith('[gc-attribution] directory ')))
    assert.ok(!lines.some((line) => line.startsWith('[gc-attribution] site ')))
})

test('a clean report is still a report', () => {
    const reports = parseGcCountsReports('[camel] GC counts: premature=0 leak=0\n')
    const lines = formatGcAttribution({
        mode: 'counts',
        selected: 1,
        injected: 1,
        buildSkipped: 0,
        records: [{ test: 'p/a', reports }],
    })
    assert.match(lines[0], /tests_with_report=1 tests_without_report=0 reports=1 clean_reports=1 nonzero_reports=0/)
    assert.ok(!lines.some((line) => line.startsWith('[gc-attribution] not-observed')))
})

test('the switch refuses the query and writing forms', () => {
    assert.match(gcModeRefusal({ listKnown: true }), /--list-known/)
    assert.match(gcModeRefusal({ printTimeSensitive: true }), /--print-time-sensitive/)
    assert.match(gcModeRefusal({ selectionCases: true }), /--selection-cases/)
    assert.match(gcModeRefusal({ selectionEmpty: true }), /--selection-empty/)
    assert.match(gcModeRefusal({ compileOnly: true }), /--compile-only/)
    assert.match(gcModeRefusal({ updateGolden: true }), /--update-golden/)
    assert.match(gcModeRefusal({ listCases: true }), /--list-cases/)
    assert.equal(gcModeRefusal({}), null)
    assert.equal(gcModeRefusal({ selectionCases: true, changedNarrowing: true }), null)
    assert.equal(gcModeRefusal({ selectionEmpty: true, changedNarrowing: true }), null)
})

test('counts names the build it found and count does not require Debug', () => {
    assert.match(gcModeBuildRefusal('counts', 'Build'), /only the Debug build records.*release/s)
    assert.match(gcModeBuildRefusal('counts', null), /only the Debug build records.*unknown/s)
    assert.equal(gcModeBuildRefusal('counts', 'Debug'), null)
    assert.equal(gcModeBuildRefusal('count', 'Build'), null)
})

test('the header names every reason that removed an entry', () => {
    const line = gcModeSummaryLine({
        mode: 'counts',
        selected: 9,
        injected: 4,
        excluded: 5,
        byReason: { 'kind-count': 1, 'counts-check': 0, tool: 2, known_fail: 1, 'sweep=false': 1 },
        buildWord: 'Debug',
    })
    assert.match(line, /^\[gc-mode\] counts \| selected=9 \| injected=4 \| excluded=5/)
    assert.match(line, /kind-count=1, tool=2, sweep=false=1, known_fail=1/)
    assert.match(line, /\| build=debug$/)
})

test('the wrapper refuses --gc-mode beside its query forms before anything is built', () => {
    const proc = nodeCli('test/runner.mjs', ['--gc-mode', 'counts', '--list'])
    const output = `${proc.stdout || ''}${proc.stderr || ''}`
    assert.equal(proc.status, 2, output)
    assert.match(output, /\[拒绝\] --gc-mode/)
    assert.match(output, /--list/)
    assert.doesNotMatch(output, /\[SUMMARY\]/)
})

test('the runner refuses an invalid mode and the forms it does not run', () => {
    const invalid = nodeCli('test/tools/run-tests.mjs', ['--gc-mode', 'both', '--list-known'])
    const invalidOutput = `${invalid.stdout || ''}${invalid.stderr || ''}`
    assert.equal(invalid.status, 1, invalidOutput)
    assert.match(invalidOutput, /--gc-mode must be counts or count/)

    const compileOnly = nodeCli('test/tools/run-tests.mjs', ['--gc-mode', 'counts', '--compile-only'])
    const compileOutput = `${compileOnly.stdout || ''}${compileOnly.stderr || ''}`
    assert.equal(compileOnly.status, 2, compileOutput)
    assert.match(compileOutput, /\[拒绝\]/)
    assert.match(compileOutput, /--compile-only/)

    const listKnown = nodeCli('test/tools/run-tests.mjs', ['--gc-mode', 'counts', '--list-known'])
    const listOutput = `${listKnown.stdout || ''}${listKnown.stderr || ''}`
    assert.equal(listKnown.status, 2, listOutput)
    assert.match(listOutput, /--list-known/)
})