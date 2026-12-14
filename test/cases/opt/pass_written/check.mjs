#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The operators the passes write, and the number of cases that hold each of them.
 *
 * These are the operators whose writer is a pass and not the builder, so "is it reachable?" has no
 * answer in the table -- the answer is the corpus. `:enum/tag`, `:enum/field` and `:enum/make` are
 * written by the defunctionalizer. The numbers below are pinned by name, because a count with no
 * names goes red without saying anything: one more case means a rule started writing the operator
 * where it did not, one fewer means a rule stopped, and either way someone has to look at which case
 * moved.
 *
 * The keeper a pass writes when a removal takes the last use of a node whose running is observed is
 * a `GATE` -- a node kind, not an operator (design principles 3.3, edges.cn.md 5.3) -- so it holds no
 * URI and has no family here. `src/stdlib/std/cxx/opt/generic/rewrite.cpp#keepThroughValue` writes it, as a
 * node of the draft's own (`GraphDraft::addGateNode`, include/camel/runtime/draft.h).
 *
 * The denominator is printed and not pinned: it is every case of the corpus directory, so it moves
 * when anyone adds a case there, and a red on it would say nothing about the passes. The numerator
 * is the pinned part: which cases hold the operator, and how many nodes each one holds. So a case
 * added to `opt/defun` changes `of 5` to `of 6` in the reading and leaves the check green, while
 * a case that starts holding `:enum/tag` is red -- the population is allowed to grow, the finding
 * is not allowed to move.
 *\n * A count of zero is pinned like any other, and it has an owner: `:enum/make` is written by the
 * defunctionalizer and no case of `test/cases/opt/defun` reaches that path today. Zero is a
 * measurement here, not an absence of one -- the day a case starts holding one, this goes red.
 *
 * Usage: node check.mjs
 */

import { spawnSync } from 'child_process'
import fs from 'fs'
import path from 'path'
import url from 'url'
import { takeCamel } from '../../../tools/camel-arg.mjs'

const HERE = path.dirname(url.fileURLToPath(import.meta.url))
const REPO_ROOT = path.resolve(HERE, '..', '..', '..', '..')
const CASES = path.join(REPO_ROOT, 'test', 'cases', 'opt')
function usage(message) {
    process.stderr.write(`check.mjs: ${message}\n`)
    process.exit(2)
}
const { camel: CAMEL } = takeCamel(process.argv.slice(2), REPO_ROOT, usage)
const env = {
    ...process.env,
    CAMEL_HOME: path.dirname(path.dirname(CAMEL))
}

/// One entry per operator: the corpus that answers the question for it, pinned by file. An
/// operator pinned to nothing is pinned to zero (`names` empty): that is a reading too, and the
/// owner line says who would write it.
const FAMILY = [
    {
        uri: 'std:enum/tag',
        corpus: 'defun',
        owner: 'the defunctionalizer (src/passes/opt/defun/defunctionalize.cpp)',
        names: {
            'captured.cml': 1,
            'closure_dispatch.cml': 1,
            'effects.cml': 1,
            'higher_order.cml': 1,
            'nested_signature.cml': 1,
            'widened_own_values.cml': 1
        }
    },
    {
        uri: 'std:enum/field',
        corpus: 'defun',
        owner: 'the defunctionalizer (src/passes/opt/defun/defunctionalize.cpp)',
        names: {
            'captured.cml': 1,
            'closure_dispatch.cml': 2,
            'fold_and_dispatch.cml': 1,
            'stream_pull.cml': 7,
            'widened_own_values.cml': 1
        }
    },
    {
        uri: 'std:enum/make',
        corpus: 'defun',
        owner:
            'the defunctionalizer, for a value that becomes an enum -- stream_pull.cml ' +
            "reaches it since a pulled stream takes its enum's place",
        names: {
            'stream_pull.cml': 6
        }
    }
]

const CORPUS_DIRS = ['effects', 'defun']

/// The programs the sweep cannot measure, with the reason each is out. A refused program has no graph
/// after `std::opt`, so it has no operators to count: measuring it would say "this case stopped
/// holding `:enum/tag`", which is not what happened. The list is per corpus and the reason is written
/// where the file is, so a reader who asks why the corpus is one shorter finds the answer here.
const REFUSED = {
    effects: {
        // `h` is put into the tuple `(1, h)` and `c` is written after it: allowed since the rule
        // that refused the write was retired (design principles 3.5), and the dead write the shape
        // used to hold is read on `dead_write_held_by_program.cml`.
        'dead_write_dropped_closure.cml':
            'no dead write left to measure: the write binds the name and the closure never reads it'
    }
}

/// Every `:oper` label of one program's graph after `std::opt`, once per program.
const histogram = (file) => {
    // Why the pipeline ends in `std::nop`: what this function counts is the JSON `std::jgir` writes,
    // and that pass hands the graph on, so the fallback ran the program behind the document. The
    // corpus is chosen so its programs have observable exits -- `dce_effect_under_pure_arithmetic.cml`
    // exits 7 by design -- so the run was what `run.status` saw: measured against one scheduler, every
    // corpus file threw here with `... std::opt std::jgir exited 7`, while `develop` reads the same
    // documents and passes. The document is the subject; the programs are counted, not executed.
    const run = spawnSync(CAMEL, [file, 'std::opt', 'std::jgir', 'std::nop'], { env, encoding: 'utf8' })
    if (run.status !== 0) {
        throw new Error(`camel ${file} std::opt std::jgir std::nop exited ${run.status}: ${run.stderr}`)
    }
    const counts = {}
    for (const match of run.stdout.matchAll(/"label": "([^"]+)"/g)) {
        counts[match[1]] = (counts[match[1]] || 0) + 1
    }
    return counts
}

/// The measured map for one corpus: `{ 'case.cml': { 'std:enum/tag': 1, ... } }`.
const sweep = (corpus) => {
    const out = REFUSED[corpus] || {}
    const files = fs
        .readdirSync(path.join(CASES, corpus))
        .filter((name) => name.endsWith('.cml'))
        .filter((name) => !(name in out))
        .sort()
    const measured = {}
    for (const name of files) {
        measured[name] = histogram(path.join(CASES, corpus, name))
    }
    return { files, measured }
}

const corpora = Object.fromEntries(CORPUS_DIRS.map((corpus) => [corpus, sweep(corpus)]))

const counted = (map) => Object.values(map).reduce((sum, n) => sum + n, 0)

/// Both directions of one pin: what stopped holding the operator, and what started holding it
/// without being pinned. The walking of each corpus also names every file, so a red line can be
/// read next to the whole population it moved in.
const compare = (entry, found) => {
    const lines = []
    const pinned = entry.names
    for (const name of Object.keys(pinned).sort()) {
        if (!(name in found)) {
            lines.push(`[FAMILY] RED ${entry.uri} ${name} no longer holds it (a rule stopped)`)
        } else if (found[name] !== pinned[name]) {
            lines.push(
                `[FAMILY] RED ${entry.uri} ${name} holds ${found[name]} node(s), pinned ${pinned[name]}`
            )
        }
    }
    for (const name of Object.keys(found).sort()) {
        if (!(name in pinned)) {
            lines.push(`[FAMILY] RED ${entry.uri} ${name} holds it and is not pinned (a rule started)`)
        }
    }
    if (Object.keys(found).length !== Object.keys(pinned).length) {
        lines.push(
            `[FAMILY] RED ${entry.uri} pinned in ${Object.keys(pinned).length} case(s), found in ` +
                `${Object.keys(found).length}`
        )
    }
    return lines
}

const lines = []
let red = 0
for (const entry of FAMILY) {
    const corpus = corpora[entry.corpus]
    const found = {}
    for (const [name, counts] of Object.entries(corpus.measured)) {
        const nodes = counts[entry.uri] || 0
        if (nodes > 0) {
            found[name] = nodes
        }
    }
    const head =
        `[FAMILY] ${entry.uri} cases=${Object.keys(found).length} nodes=${counted(found)} ` +
        `of ${corpus.files.length} (corpus ${entry.corpus})`
    const verdicts = compare(entry, found)
    red += verdicts.length
    lines.push(head)
    for (const [name, nodes] of Object.entries(found).sort()) {
        lines.push(`[FAMILY]   ${entry.uri} ${name} nodes=${nodes}`)
    }
    if (Object.keys(found).length === 0) {
        lines.push(`[FAMILY]   ${entry.uri} pinned to zero -- owner: ${entry.owner}`)
    }
    lines.push(...verdicts)
}
lines.push(red === 0 ? '[FAMILY] ok' : `[FAMILY] RED ${red} pinned number(s) moved`)
process.stdout.write(lines.join('\n') + '\n')
process.exit(red === 0 ? 0 : 1)