#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * W8, re-read: does the saturating road and the greedy road end on the same graph?
 *
 * The page `internal/reports/2026-11-30-w8-saturation-vs-greedy.cn.md` answered this at `04bb6db2cc`.
 * This script answers the same question at the tip it is run on, with the same two command lines and
 * the same five programs, and it compares the whole `GRAPH_STATS` line -- every counter
 * (`graphs/nodes/edges/opers/direct_calls/indirect_calls/closures/branches/loops/eaches/bytes/
 * specializations`), not just the node count.
 *
 * Re-read at `9033673061` (the `integration` tip the rows came back on): the five rows are unchanged,
 * byte for byte, and the two `rewrite::extract` failures are still there on the same two programs at
 * the same nodes. The conclusion of the page therefore still holds at that tip, and the base any
 * sentence quoting it must state is `9033673061`.
 *
 * What is *not* here: the page's "compilation cost +70-80 ms" is a time reading; this script does not
 * take it and does not repeat it. That number waits for the workstation window.
 *
 * Run:  node benchmarks/cc/paper-data/w8-field-equality.mjs [--bin <camel>]
 * Out:  benchmarks/cc/paper-data/w8-field-equality.csv
 */

import { execFileSync } from 'node:child_process'
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const root = path.resolve(here, '..', '..', '..')

const binArg = process.argv.indexOf('--bin')
const defaultBin = path.join(root, 'out', 'latest', 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const bin =
    binArg >= 0 ?
        path.resolve(process.argv[binArg + 1]) :
        (process.env.CAMEL_BIN ?? defaultBin)
if (!fs.existsSync(bin)) {
    // Without a binary every row reads "-" and both roads look equal-but-empty, which is the shape a
    // real disagreement would not have; refuse instead of writing that table.
    console.error(`no camel binary at ${bin}: pass --bin <camel> or set CAMEL_BIN`)
    process.exit(2)
}

// The page's five programs. Three of them are the instruments the page kept beside it; `svm` is a
// case; `spectral_norm` is the RQ1 model, chosen by the reading: its greedy road is 415 nodes, the
// row the page's table states (the classic benchmark's `main.cml` reads 736 and is another program).
const PROGRAMS = [
    { name: 'spectral_norm', file: 'benchmarks/rq1/spectral-norm/model.cml' },
    { name: 'p1_matmul_chain', file: 'internal/reports/w8-instruments/p1_matmul_chain.cml' },
    { name: 'p2_mlp_forward', file: 'internal/reports/w8-instruments/p2_mlp_forward.cml' },
    { name: 'p3_elementwise_chain', file: 'internal/reports/w8-instruments/p3_elementwise_chain.cml' },
    { name: 'svm', file: 'test/cases/modules/nn/svm.cml' },
]

const AFTER = ['std::cxx::inline', 'std::cxx::fold', 'std::cxx::cse', 'std::cxx::dce']
const ROADS = {
    greedy: ['std::cxx::algebra', ...AFTER, 'std::stats', 'std::nop'],
    saturate: ['std::cxx::saturate', 'rewrite::extract', 'cost=rules::nodes', ...AFTER, 'std::stats', 'std::nop'],
}

function read(program, passes) {
    let out = ''
    let status = 0
    let stderr = ''
    try {
        out = execFileSync(bin, [program, ...passes], {
            encoding: 'utf8',
            stdio: ['ignore', 'pipe', 'pipe'],
            maxBuffer: 64 * 1024 * 1024,
        })
    } catch (error) {
        status = error.status ?? 'spawn-failed'
        out = error.stdout ?? ''
        // A run that never started has no stderr; without its code the row would say only "no
        // GRAPH_STATS", which reads the same as a road that ran and printed nothing. A road that did
        // run keeps the two lines it printed.
        const text = (error.stderr ?? '') || (error.code ? `${error.code} ${String(error.message).split('\n')[0]}` : '')
        stderr = String(text).split('\n').filter(Boolean).slice(0, 2).join(' | ')
    }
    const line = out
        .split('\n')
        .filter((text) => text.includes('GRAPH_STATS '))
        .pop()
    let stats = null
    if (line) {
        try {
            stats = JSON.parse(line.slice(line.indexOf('{')))
        } catch {
            stats = null
        }
    }
    return { status, stats, stderr: stderr.replaceAll('\n', ' ').replaceAll(',', ';') }
}

const FIELDS = [
    'graphs', 'nodes', 'edges', 'opers', 'direct_calls', 'indirect_calls', 'closures',
    'branches', 'loops', 'eaches', 'bytes', 'specializations',
]

const columns = [
    'program', 'case',
    ...FIELDS.map((field) => `greedy_${field}`),
    ...FIELDS.map((field) => `saturate_${field}`),
    'greedy_status', 'saturate_status', 'graph_identical_to_other_road', 'differing_fields', 'note',
]
const rows = []
for (const { name, file } of PROGRAMS) {
    const program = path.join(root, file)
    const greedy = read(program, ROADS.greedy)
    const saturate = read(program, ROADS.saturate)
    const differing = []
    for (const field of FIELDS) {
        const left = greedy.stats?.[field]
        const right = saturate.stats?.[field]
        if (left !== right) differing.push(field)
    }
    const identical =
        greedy.status === 0 && saturate.status === 0 && greedy.stats && saturate.stats && differing.length === 0
    const note =
        saturate.stats === null ? saturate.stderr || 'saturating road produced no GRAPH_STATS' : ''
    rows.push({
        program: name,
        case: file,
        ...Object.fromEntries(FIELDS.map((field) => [`greedy_${field}`, greedy.stats?.[field] ?? ''])),
        ...Object.fromEntries(FIELDS.map((field) => [`saturate_${field}`, saturate.stats?.[field] ?? ''])),
        greedy_status: greedy.status,
        saturate_status: saturate.status,
        graph_identical_to_other_road: identical ? 'yes' : 'no',
        differing_fields: differing.join(' '),
        note: note.replaceAll(',', ';'),
    })
    console.log(
        `${name.padEnd(22)}greedy ${String(greedy.stats?.nodes ?? '-').padStart(6)} nodes  ` +
            `saturate ${String(saturate.stats?.nodes ?? '-').padStart(6)} nodes  ` +
            `${identical ? 'IDENTICAL' : 'not identical'}${differing.length ? ' (' + differing.join(' ') + ')' : ''}` +
            `${note ? '  ' + note : ''}`,
    )
}

const outFile = path.join(here, 'w8-field-equality.csv')
fs.writeFileSync(outFile, [columns.join(','), ...rows.map((row) => columns.map((column) => row[column]).join(','))].join('\n') + '\n')
console.log(`\ncsv: ${path.relative(root, outFile)}`)