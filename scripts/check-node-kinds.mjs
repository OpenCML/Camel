#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT
//
// The kinds of a graph node are listed in one place: the port-group table
// (`src/kernel/graph/node_kind_table.h`), and a reader asks the table for a group by name
// instead of counting a node's inputs by position. This script counts the places that still
// branch on the kind itself:
//
//   switch-stored   a `switch` with at least two `case GCNodeKind::` arms -- the kind stored in
//                   a graph (`camel/runtime/node_kind.h`);
//   switch-view     a `switch` with at least two `case NodeKind::` arms naming the kinds of the
//                   graph view (`graph_view.h`: Data, Port, Oper, ... -- the mixed-case names,
//                   which is what tells them from the compile tree's `NodeKind::DECL` style);
//   name-table      a table that spells a stored kind next to its name outside the table.
//
// Two readings, and they answer different questions:
//
//   --all           every place above is a finding (what the whole tree still does);
//   --baseline F    only places that are not in the recorded inventory F are findings (what
//                   *new* code does). `--record F` writes that inventory for the tree read now.
//
// It is run by hand and never in a gate: no `-Check` name, no hook.
//
//   node scripts/check-node-kinds.mjs --rev origin/integration --all
//   node scripts/check-node-kinds.mjs --record scripts/node-kinds-baseline.json
//   node scripts/check-node-kinds.mjs --baseline scripts/node-kinds-baseline.json
//
// Exit: 0 when there is no finding, 1 when there is, 2 on a usage or repository error.

import { execFileSync } from 'node:child_process'
import { existsSync, readFileSync, writeFileSync } from 'node:fs'
import { dirname, resolve } from 'node:path'

// The one place the kinds are listed, and the enum that gives them their stored numbers.
const ALLOWED = new Set([
    'src/kernel/graph/node_kind_table.h',
    'src/kernel/include/camel/runtime/node_kind.h',
])

// A mirror of the kinds the language itself sees (`NodeKind` of a Camel program). It is a
// second listing by construction; reported apart so the reading can say what it is.
const SECOND_LISTING = new Set(['src/stdlib/graph/nodekind.cpp'])

// git grep reads extended regular expressions here (`-E`); the patterns are spelled for that.
const STORED_ARM = 'case[[:space:]]+GCNodeKind::[[:alnum:]_]+[[:space:]]*:'
const VIEW_ARM = 'case[[:space:]]+NodeKind::[A-Z][a-z][[:alnum:]_]*[[:space:]]*:' // mixed-case member = the graph view's kind
const NAME_TABLE = '\\{[[:space:]]*GCNodeKind::[[:alnum:]_]+[[:space:]]*,[[:space:]]*"'

function usage(message) {
    if (message) process.stderr.write(`check-node-kinds: ${message}\n`)
    process.stderr.write(
        'usage: node scripts/check-node-kinds.mjs [--rev <git rev>] [--all | --baseline <file>]\n' +
            '                                         [--record <file>] [--json] [--verbose]\n',
    )
    process.exit(2)
}

function parseArgs(argv) {
    const options = { rev: null, all: false, baseline: null, record: null, json: false, verbose: false }
    for (let i = 0; i < argv.length; i++) {
        const arg = argv[i]
        const value = () => {
            if (i + 1 >= argv.length) usage(`${arg} needs a value`)
            return argv[++i]
        }
        if (arg === '--rev') options.rev = value()
        else if (arg === '--all') options.all = true
        else if (arg === '--baseline') options.baseline = value()
        else if (arg === '--record') options.record = value()
        else if (arg === '--json') options.json = true
        else if (arg === '--verbose') options.verbose = true
        else if (arg === '--help' || arg === '-h') usage()
        else usage(`unknown argument '${arg}'`)
    }
    if (options.all && options.baseline) usage('--all and --baseline are two readings; pass one')
    return options
}

function git(args) {
    return execFileSync('git', args, {
        encoding: 'utf8',
        maxBuffer: 1 << 28,
        stdio: ['ignore', 'pipe', 'pipe'],
    })
}

// `git grep -n <pattern> [rev] -- src` as [{ path, line, text }], empty when nothing matches.
function grepLines(root, pattern, rev) {
    const args = ['grep', '-E', '-n', '--no-color']
    if (rev === null) args.push('--untracked') // a file the reading is about may be new and not yet staged
    args.push('-e', pattern)
    if (rev) args.push(rev)
    args.push('--', 'src')
    let out
    try {
        out = git(['-C', root, ...args])
    } catch (error) {
        // git grep exits 1 when nothing matches, and only then the reading is empty.
        if (error.status === 1 || error.code === 1) return []
        throw error
    }
    const hits = []
    for (const raw of out.split('\n')) {
        if (!raw) continue
        // `<rev>:<path>:<line>:<text>` when a revision is given, `<path>:<line>:<text>` otherwise.
        const withRev = rev ? /^([^:]+):([^:]+):(\d+):(.*)$/.exec(raw) : null
        const plain = withRev ? null : /^([^:]+):(\d+):(.*)$/.exec(raw)
        if (withRev) hits.push({ path: withRev[2], line: Number(withRev[3]), text: withRev[4] })
        else if (plain) hits.push({ path: plain[1], line: Number(plain[2]), text: plain[3] })
    }
    return hits
}

function groupByPath(hits) {
    const byPath = new Map()
    for (const hit of hits) {
        const entry = byPath.get(hit.path) ?? { count: 0, first: hit.line, lines: [] }
        entry.count += 1
        if (entry.lines.length < 3) entry.lines.push(hit.line)
        byPath.set(hit.path, entry)
    }
    return byPath
}

// Every reading class over the tree at `rev` (or the working tree when rev is null).
function readTree(root, rev) {
    const classes = {}

    const stored = groupByPath(grepLines(root, STORED_ARM, rev))
    classes['switch-stored'] = new Map()
    for (const [path, entry] of stored) {
        if (ALLOWED.has(path) || SECOND_LISTING.has(path)) continue
        if (entry.count < 2) continue
        classes['switch-stored'].set(path, entry)
    }

    const view = groupByPath(grepLines(root, VIEW_ARM, rev))
    classes['switch-view'] = new Map()
    for (const [path, entry] of view) {
        if (ALLOWED.has(path) || SECOND_LISTING.has(path)) continue
        if (entry.count < 2) continue
        classes['switch-view'].set(path, entry)
    }

    const tables = groupByPath(grepLines(root, NAME_TABLE, rev))
    classes['name-table'] = new Map()
    for (const [path, entry] of tables) {
        if (ALLOWED.has(path) || SECOND_LISTING.has(path)) continue
        classes['name-table'].set(path, entry)
    }

    return classes
}

function counted(classes) {
    const byClass = {}
    let total = 0
    for (const [name, map] of Object.entries(classes)) {
        const hits = [...map.values()].reduce((sum, entry) => sum + entry.count, 0)
        byClass[name] = { files: map.size, hits }
        total += hits
    }
    return { byClass, total }
}

function inventory(classes, rev) {
    const files = {}
    for (const [name, map] of Object.entries(classes)) {
        files[name] = {}
        for (const [path, entry] of [...map.entries()].sort(([a], [b]) => a.localeCompare(b))) {
            files[name][path] = entry.count
        }
    }
    return { rev, files }
}

// The places a baseline does not carry, or carries with a smaller count.
function compare(classes, baseline) {
    const findings = []
    for (const [name, map] of Object.entries(classes)) {
        const known = baseline.files?.[name] ?? {}
        for (const [path, entry] of map) {
            const before = known[path] ?? 0
            if (entry.count > before) {
                findings.push({ class: name, path, count: entry.count, before, first: entry.first })
            }
        }
    }
    return findings
}

function describe(name) {
    if (name === 'switch-stored') return 'switch over the stored kind (GCNodeKind)'
    if (name === 'switch-view') return 'switch over the view kind (NodeKind)'
    return 'table of kinds and their names'
}

function main() {
    const options = parseArgs(process.argv.slice(2))
    const root = execFileSync('git', ['rev-parse', '--show-toplevel'], { encoding: 'utf8' }).trim()
    if (!existsSync(resolve(root, 'src/kernel/graph/node_kind_table.h'))) {
        usage('the port-group table is not in this tree; run it inside the repository')
    }

    let rev = null
    if (options.rev && options.rev !== 'WORKTREE') {
        rev = git(['-C', root, 'rev-parse', '--verify', `${options.rev}^{commit}`]).trim()
    }
    const classes = readTree(root, rev)
    const totals = counted(classes)

    if (options.record) {
        const file = resolve(options.record)
        writeFileSync(file, `${JSON.stringify(inventory(classes, rev ?? 'worktree'), null, 2)}\n`)
        process.stdout.write(
            `[node-kinds] recorded ${totals.total} place(s) at ${rev ?? 'the working tree'} into ${file}\n`,
        )
        return 0
    }

    const reading = options.all ? 'all' : options.baseline ? 'new only' : 'all'
    let findings = []
    if (options.all) {
        for (const [name, map] of Object.entries(classes)) {
            for (const [path, entry] of map) {
                findings.push({ class: name, path, count: entry.count, before: 0, first: entry.first })
            }
        }
    } else if (options.baseline) {
        const file = resolve(options.baseline)
        if (!existsSync(file)) usage(`no baseline at ${file}; record one with --record`)
        const baseline = JSON.parse(readFileSync(file, 'utf8'))
        findings = compare(classes, baseline)
        findings.sort((a, b) => a.class.localeCompare(b.class) || a.path.localeCompare(b.path))
    }

    const byClass = { 'switch-stored': 0, 'switch-view': 0, 'name-table': 0 }
    for (const finding of findings) byClass[finding.class] += 1
    const watched = SECOND_LISTING.size
        ? [...SECOND_LISTING]
              .map((path) => `${path}: lists the kinds the language sees (a mirror of the table)`)
              .join(', ')
        : ''

    if (options.json) {
        process.stdout.write(
            `${JSON.stringify(
                {
                    rev: rev ?? 'worktree',
                    reading,
                    findings: findings.map((f) => ({
                        class: f.class,
                        path: f.path,
                        count: f.count,
                        baseline: f.before,
                        first_line: f.first,
                    })),
                    inventory: totals.byClass,
                    second_listing: [...SECOND_LISTING],
                },
                null,
                2,
            )}\n`,
        )
    } else {
        process.stdout.write(
            `[node-kinds] ${findings.length} problem(s): ` +
                `${byClass['switch-stored']} switch-stored, ${byClass['switch-view']} switch-view, ` +
                `${byClass['name-table']} name-table; ${totals.byClass['switch-stored'].files} stored ` +
                `switch file(s), ${totals.byClass['switch-view'].files} view switch file(s) in the tree` +
                `${rev ? ` at ${rev.slice(0, 10)}` : ''}\n`,
        )
        for (const finding of findings) {
            const moved = finding.before ? ` (was ${finding.before})` : ''
            process.stdout.write(
                `  ${finding.class} ${finding.path}:${finding.first} ` +
                    `${finding.count} case(s)${moved} -- ${describe(finding.class)}\n`,
            )
        }
        if (watched && options.verbose) {
            process.stdout.write(`  note ${watched}\n`)
        }
        if (reading === 'new only') {
            process.stdout.write(
                `  reading: new only -- ${findings.length} place(s) not in the baseline\n`,
            )
        }
        process.stdout.write(`guard-count: node-kinds ${findings.length}\n`)
    }
    return findings.length === 0 ? 0 : 1
}

process.exitCode = main()