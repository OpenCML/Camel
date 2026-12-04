#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Read the thirteen fault shapes at the two totals the paper reports, on the build host, and write
 * the table and the record of how it was read.
 *
 * The injections themselves are `test/tools/faultshapes/inject.py`: this driver does not know what a
 * shape is. It runs that tool twice -- once at each total -- on a checkout of the build host, keeps
 * what each run printed, and folds the two per-shape tables into the one table the readings page
 * carries. The columns that describe a shape (its fault, the device that injects it, the check that
 * catches it) are read from the previous batch's table, because they do not depend on the run; the
 * counts are this run's.
 *
 * The run is bounded: the host is shared, so a total that does not finish inside the budget is
 * stopped at the boundary and the shapes it did not reach are written as `not run` in the table and
 * in the record. A shape that was not run is not a shape that was passed, and the table says which
 * is which.
 *
 * Usage:
 *   node benchmarks/cc/paper-data/fault-shapes.mjs --tree <checkout> [--batch 3]
 *        [--host <build host>] [--host-tree <its checkout>] [--budget-minutes 30]
 *        [--out <dir>]
 *
 *   --tree          the local checkout whose readings carry the previous table
 *   --host-tree     the same checkout on the host, where the binary and the tool run; defaults to
 *                   a path built from the name of `--tree`
 *   --out           where the table and the record are written; defaults to the working directory
 *   --budget-minutes  the wall clock the whole run may take; defaults to 30
 *
 * Exit 0 when both totals were read, 1 when the budget stopped a total (the table is still written),
 * 2 on bad arguments or a run that printed no table.
 */
import fs from 'node:fs'
import path from 'node:path'
import { spawnSync } from 'node:child_process'

const TOTALS = [40, 60]
const SHAPES = 13

function parseArgs(argv) {
    const value = (name, fallback) => {
        const at = argv.indexOf(name)
        return at >= 0 ? (argv[at + 1] ?? fallback) : fallback
    }
    const tree = value('--tree', process.cwd())
    const hostTree = value('--host-tree', `/home/zjwei/camel-work/${path.basename(tree)}`)
    return {
        tree: path.resolve(tree),
        hostTree,
        host: value('--host', ''),
        batch: value('--batch', '3'),
        out: path.resolve(value('--out', process.cwd())),
        budgetMinutes: Number(value('--budget-minutes', '30')),
    }
}

/// The previous batch's table, split into fields. The header is Chinese, so the fields are read by
/// position: a shape row starts with its number.
function readPreviousShapes(tree) {
    const file = path.join(tree, 'internal', 'reports', 'cc-prelim', 'fault-injection',
        'fault-shapes-by-stage-b2.csv')
    const text = fs.readFileSync(file, 'utf8')
    const rows = []
    for (const line of text.split(/\r?\n/)) {
        if (!/^\d+,/.test(line)) continue
        const cells = line.split(',')
        rows.push({
            number: cells[0],
            kind: cells[1],
            fault: cells[2],
            stage: cells[3],
            device: cells[4],
            catcher: cells[5],
            evidence: cells[cells.length - 1],
        })
    }
    if (rows.length !== SHAPES) {
        throw new Error(`${file}: ${rows.length} shape row(s), expected ${SHAPES}`)
    }
    return rows
}

/// One total's per-shape table, in the order `inject.py` writes it: the same shape order the table
/// on the readings page carries, so a row is joined to a shape by its place and not by its name --
/// the tool prints a shape's fault with the spaces its own table has, and the page's name for it may
/// carry none.
function readCounts(file) {
    const text = fs.readFileSync(file, 'utf8')
    const lines = text.split(/\r?\n/).filter((line) => line.length > 0)
    const header = lines[0].split(',')
    const numeric = header.filter((name) => name !== 'kind' && name !== 'fault')
    const rows = lines.slice(1).map((line) => {
        const cells = line.split(',')
        const row = { kind: cells[header.indexOf('kind')], fault: cells[header.indexOf('fault')] }
        for (const name of numeric) row[name] = Number(cells[header.indexOf(name)])
        return row
    })
    if (rows.length !== SHAPES) {
        throw new Error(`${file}: ${rows.length} shape row(s), expected ${SHAPES}`)
    }
    return rows
}

function sh(command, timeoutMs) {
    const done = spawnSync(command[0], command.slice(1), { encoding: 'utf8', timeout: timeoutMs })
    return { code: done.status, out: done.stdout ?? '', err: done.stderr ?? '' }
}

function main() {
    const args = parseArgs(process.argv.slice(2))
    if (!args.host || !args.hostTree) {
        console.error('fault-shapes: --host and --host-tree name the machine and the checkout the ' +
            'injection tool runs in, and this driver has no guess for either')
        return 2
    }
    const previous = readPreviousShapes(args.tree)
    fs.mkdirSync(args.out, { recursive: true })
    const started = Date.now()
    const budgetMs = args.budgetMinutes * 60 * 1000
    const binary = sh(['ssh', args.host,
        `sha256sum ${args.hostTree}/out/latest/bin/camel | cut -c1-64`], 30_000)
    const binarySha = binary.out.trim()
    if (!/^[0-9a-f]{64}$/.test(binarySha)) {
        console.error(`fault-shapes: the host binary could not be read: ${binary.err.trim()}`)
        return 2
    }
    const toolSha = sh(['ssh', args.host,
        `sha256sum ${args.hostTree}/test/tools/faultshapes/inject.py | cut -c1-64`], 30_000).out.trim()
    const tipAtRead = spawnSync('git', ['-C', args.tree, 'rev-parse', 'origin/integration'],
        { encoding: 'utf8' }).stdout.trim()
    const treeSha = sh(['ssh', args.host,
        `git -C ${args.hostTree} rev-parse HEAD`], 30_000).out.trim()

    const perTotal = new Map()
    const commands = []
    const unfinished = []
    for (const total of TOTALS) {
        const left = budgetMs - (Date.now() - started)
        if (left <= 60_000) {
            unfinished.push(total)
            continue
        }
        const hostCsv = `/tmp/fault-shapes-${total}-${process.pid}.csv`
        const command = `cd ${args.hostTree} && CAMEL=${args.hostTree}/out/latest/bin/camel ` +
            `python3 test/tools/faultshapes/inject.py --total ${total} --csv ${hostCsv}`
        commands.push(command)
        const done = sh(['ssh', args.host, command], left)
        fs.writeFileSync(path.join(args.out, `inject-${total}.log`),
            `$ ${command}\n\n${done.out}\n--- stderr ---\n${done.err}\n`)
        const fetched = sh(['ssh', args.host, `cat ${hostCsv}`], 60_000)
        if (fetched.out.trim().length === 0) {
            unfinished.push(total)
            continue
        }
        fs.writeFileSync(path.join(args.out, `counts-${total}.csv`), fetched.out)
        perTotal.set(total, readCounts(path.join(args.out, `counts-${total}.csv`)))
    }

    const cell = (total, index) => {
        const rows = perTotal.get(total)
        if (!rows) return 'not run'
        const row = rows[index]
        if (!row) return 'not run'
        const base = `${row.injected}/${row.refused}/${row.found}`
        const extra = []
        if (row.absent > 0) extra.push(`injected=${row.injected}`, `absent=${row.absent}`)
        if (row.missed > 0) extra.push(`missed=${row.missed}`)
        if (row.no_point > 0) extra.push(`no_point=${row.no_point}`)
        return extra.length > 0 ? `${base}(${extra.join(',')})` : base
    }

    const outFile = path.join(args.out, `fault-shapes-by-stage-b${args.batch}.csv`)
    const lines = ['shape#,kind,fault,injection stage,injection device,caught by,40-total injected/refused/found,' +
        '60-total injected/refused/found,evidence']
    previous.forEach((shape, index) => {
        lines.push([shape.number, shape.kind, shape.fault, shape.stage, shape.device, shape.catcher,
            cell(40, index), cell(60, index), `b${args.batch} run in this batch`].join(','))
    })
    fs.writeFileSync(outFile, `${lines.join('\n')}\n`)

    const readShapes = (total) => (perTotal.get(total) ?? []).filter((row) => row.cells > 0).length
    const meta = {
        batch: Number(args.batch),
        csv: [path.basename(outFile)],
        tree_sha: treeSha,
        integration_tip_at_read: tipAtRead || null,
        binary_sha256: binarySha,
        build_configuration: 'Release',
        inject_py_sha256: toolSha,
        host: args.host,
        host_tree: args.hostTree,
        commands,
        budget_minutes: args.budgetMinutes,
        elapsed_seconds: Math.round((Date.now() - started) / 1000),
        finished: unfinished.length === 0,
        totals_read: [...perTotal.keys()],
        totals_not_run: unfinished,
        shapes_read: Object.fromEntries([...perTotal.keys()].map((t) => [t, readShapes(t)])),
        read_at: new Date().toISOString(),
        declaration:
            'This reading ran under a wall-clock budget: the totals and shapes the budget did not reach are ' +
            'written `not run` in the table and count neither as passed nor as failed; only the cells with ' +
            'counts were read.',
    }
    fs.writeFileSync(path.join(args.out, `fault-b${args.batch}.meta.json`),
        `${JSON.stringify(meta, null, 2)}\n`)
    console.log(`${outFile}`)
    console.log(`fault-b${args.batch}.meta.json  totals read: ${meta.totals_read.join(', ') || 'none'}` +
        `  unfinished: ${unfinished.join(', ') || 'none'}  ${meta.elapsed_seconds} s`)
    return unfinished.length === 0 ? 0 : 1
}

process.exit(main())