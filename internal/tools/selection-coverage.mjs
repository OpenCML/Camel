// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the plan selection actually read: how many plan files the tree holds, which of them the last
 * N merges selected, and which were never selected at all.
 *
 * The question this answers is a count, not a judgement: `--changed` names the plans a change
 * touches, and a plan no change touches is never read by a gate that runs `--changed`. The counts
 * below are what that sentence is made of, so that a page quoting "132 of 456" or "6 of 40" can be
 * re-run instead of believed.
 *
 * Nothing here re-implements the selection: the plans a merge selects are asked of
 * `scripts/lib/merge-selection.mjs#selectedPlans` -- the module the runner itself uses -- with the
 * merge's own first-parent diff. The fast layer's size is not recomputed either: it is the number
 * the runner prints (`The whole fast layer (N plan file(s) …)`), read from `--changed --list`.
 *
 * Usage:
 *   node internal/tools/selection-coverage.mjs --tree <checkout> [--merges N] [--base <ref>] [--json]
 *   node internal/tools/selection-coverage.mjs --self-test
 *
 * `--merges N` counts the last N first-parent merges of `--base` (default `origin/integration`).
 * `--self-test` runs the counting on synthetic input, including one case that must be refused.
 */

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync } from '../../scripts/lib/child-process.mjs'
import { pathToFileURL } from 'node:url'

const KINDS_OF_DIRECTORY = ['debug', 'feat', 'gpu', 'perf', 'probe', 'regress', 'smoke', 'stress']

/** Every plan file under `test/plans`, relative to `tree`, with `/` separators. */
export function planFiles(tree) {
    const root = path.join(tree, 'test', 'plans')
    if (!fs.existsSync(root)) return []
    const out = []
    const walk = (dir) => {
        for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
            const file = path.join(dir, entry.name)
            if (entry.isDirectory()) walk(file)
            else if (entry.name.endsWith('.plan.toml')) out.push(path.relative(tree, file).replace(/\\/g, '/'))
        }
    }
    walk(root)
    return out.sort()
}

/** `{ <first directory under test/plans>: count }`, so the shape of the tree is visible. */
export function countsByDirectory(files) {
    const counts = {}
    for (const file of files) {
        const parts = file.split('/')
        const kind = parts[2] ?? '(root)'
        counts[kind] = (counts[kind] ?? 0) + 1
    }
    return counts
}

/**
 * The fast layer's size as the runner states it: `{ total, smoke, feat, regress, text }`.
 *
 * Read from the runner's own output rather than counted a second way. `--changed --list` prints the
 * sentence whenever it selects nothing -- which is the case for a tree sitting on its base -- and a
 * tree with a change of its own may print plans instead; then this answers `unavailable` with the
 * output it saw, instead of a number nobody printed.
 */
export function fastLayer(tree) {
    let output
    // The sentence is printed when the selection is empty, and a tree with a change of its own selects
    // plans instead. Handing the runner an empty changed-file list is what makes the question "how big
    // is the layer" rather than "what did this checkout change", and the count is still the runner's
    // own: `--changed-files` is the switch the remote gate uses for exactly this reason.
    const empty = path.join(os.tmpdir(), `selection-coverage-empty-${process.pid}.txt`)
    fs.writeFileSync(empty, '')
    try {
        output = execFileSync(process.execPath, ['scripts/test.js', '--changed', '--list', '--changed-files', empty], {
            cwd: tree,
            encoding: 'utf8',
            maxBuffer: 1 << 26,
        })
    } catch (error) {
        output = `${error.stdout ?? ''}${error.stderr ?? ''}`
    } finally {
        if (fs.existsSync(empty)) fs.unlinkSync(empty)
    }
    const match = /The whole fast layer \((?:-- )?(\d+) plan file\(s\) \(smoke (\d+), feat (\d+), regress (\d+)\)\)/.exec(
        output,
    )
    if (!match) return { total: null, smoke: null, feat: null, regress: null, text: 'the runner printed no layer count', output }
    return {
        total: Number(match[1]),
        smoke: Number(match[2]),
        feat: Number(match[3]),
        regress: Number(match[4]),
        text: match[0],
    }
}

/** The last N first-parent merges of `base`, newest first: `[{ sha, subject }]`. */
export function lastMerges(tree, base, merges) {
    const out = execFileSync(
        'git',
        ['-C', tree, 'log', '--first-parent', '--merges', `-n`, String(merges), '--format=%H %s', base],
        { encoding: 'utf8', maxBuffer: 1 << 28 },
    )
    return out
        .split('\n')
        .filter(Boolean)
        .map((line) => {
            const [sha, ...rest] = line.split(' ')
            return { sha, subject: rest.join(' ') }
        })
}

/** The files a merge brought: the first-parent diff of the merge against its own parent. */
export function filesOfMerge(tree, sha) {
    const out = execFileSync('git', ['-C', tree, 'diff', '--name-only', `${sha}^1`, sha], {
        encoding: 'utf8',
        maxBuffer: 1 << 28,
    })
    return out.split('\n').filter(Boolean)
}

/**
 * How a merge's selection came out, in three kinds that are counted apart because they mean
 * different things:
 *
 *  - `plans` -- the selection named plans (possibly a directory, which stands for its files);
 *  - `empty` -- no rule matched the change, so the selection is empty on purpose (the runner refuses
 *    to widen an empty selection into a plan expansion);
 *  - `error` -- the selector could not answer at all.
 */
export function classify(errors, plans) {
    if (plans && plans.length > 0) return 'plans'
    const text = String(errors ?? '')
    if (/selection is empty/.test(text)) return 'empty'
    return 'error'
}

/**
 * The plans a selection of directories and files covers, as a set of plan files:
 * a directory entry stands for every plan file under it.
 */
export function expand(entries, files) {
    const covered = new Set()
    for (const entry of entries) {
        const clean = String(entry).replace(/^\.\//, '').replace(/\\/g, '/')
        if (clean.endsWith('.plan.toml')) {
            covered.add(clean)
            continue
        }
        for (const file of files) if (file === clean || file.startsWith(`${clean}/`)) covered.add(file)
    }
    return covered
}

/** `{ covered, never }` for a set of plan files against what the selections reached. */
export function coverage(files, entries) {
    const covered = expand(entries, files)
    const never = files.filter((file) => !covered.has(file))
    return { covered, never }
}

/** Never-selected files grouped by `feat/<group>` (or the file's own kind directory). */
export function countsByLayer(files) {
    const counts = {}
    for (const file of files) {
        // `test/plans/<kind>/[<group>/]<stem>.plan.toml`: a feat plan is named by its group, because
        // the groups are the layers ("feat/opt", "feat/modules") and the kind alone says nothing.
        const parts = file.split('/')
        const kind = parts[2]
        const layer = kind === 'feat' ? `feat/${parts[3] ?? '(root)'}` : kind
        counts[layer] = (counts[layer] ?? 0) + 1
    }
    return counts
}

/** The whole measurement for a tree. Pure over what it is given, so `--self-test` can drive it. */
export function measure({ files, fastTotal, selections }) {
    const entries = []
    const perMerge = []
    let empty = 0
    let errored = 0
    let withPlans = 0
    for (const selection of selections) {
        const kind = classify(selection.error, selection.plans)
        if (kind === 'plans') withPlans += 1
        else if (kind === 'empty') empty += 1
        else errored += 1
        if (selection.plans) entries.push(...selection.plans)
        perMerge.push({
            sha: selection.sha,
            subject: selection.subject,
            files: selection.files,
            plans: selection.plans ? selection.plans.length : null,
            kind,
        })
    }
    const fastFiles = files.filter((file) => /^test\/plans\/(smoke|feat|regress)\//.test(file))
    const { never } = coverage(fastFiles, entries)
    return {
        perMerge,
        withPlans,
        empty,
        errored,
        fastFiles: fastFiles.length,
        fastTotal,
        covered: fastFiles.length - never.length,
        never,
        byLayer: countsByLayer(never),
    }
}

/* ------------------------------------------------------------------ self test */

function assertEqual(actual, expected, what) {
    const a = JSON.stringify(actual)
    const b = JSON.stringify(expected)
    if (a !== b) throw new Error(`${what}: expected ${b}, got ${a}`)
}

function assertRefused(what, run) {
    let refused = false
    try {
        run()
    } catch {
        refused = true
    }
    if (!refused) throw new Error(`${what}: the case was accepted, and it must be refused`)
}

/**
 * The self test drives `measure`, `expand`, `coverage` and `classify` on three synthetic merges --
 * one that covers plans, one whose selection is empty, one that errored -- and then holds the
 * result to numbers computed by hand. The last two cases are the ones that must be refused: a run
 * of zero merges, and a coverage count off by one.
 */
export function selfTest() {
    const files = [
        'test/plans/feat/opt/a.plan.toml',
        'test/plans/feat/opt/b.plan.toml',
        'test/plans/feat/modules/c.plan.toml',
        'test/plans/smoke/d.plan.toml',
        'test/plans/perf/e.plan.toml',
    ]
    const selections = [
        { sha: '1111111111', subject: 'a merge that covers a directory', files: 2, plans: ['test/plans/feat/opt'] },
        {
            sha: '2222222222',
            subject: 'a merge whose selection is empty',
            files: 1,
            error: 'exit 2: no rule in test/plan-selection.json matches the 1 changed file(s): docs/x.md, so the selection is empty',
        },
        { sha: '3333333333', subject: 'a merge that errored', files: 1, error: 'exit 2: cannot read the changed-file list' },
    ]
    const result = measure({ files, fastTotal: 4, selections })

    assertEqual(result.withPlans, 1, 'one merge names plans')
    assertEqual(result.empty, 1, 'one merge has an empty selection')
    assertEqual(result.errored, 1, 'one merge errors')
    assertEqual(result.perMerge.map((m) => m.kind), ['plans', 'empty', 'error'], 'the three kinds are counted apart')
    assertEqual(result.fastFiles, 4, 'the fast layer is feat + smoke + regress')
    assertEqual(result.covered, 2, 'the opt directory covers its two files')
    assertEqual(result.never, ['test/plans/feat/modules/c.plan.toml', 'test/plans/smoke/d.plan.toml'], 'the difference is exact')
    assertEqual(result.byLayer['feat/modules'], 1, 'the layers are named')
    assertEqual(classify('', ['x']), 'plans', 'plans win over an empty error text')
    assertEqual(expand(['test/plans/feat/opt/a.plan.toml'], files).size, 1, 'a file entry covers only itself')

    assertRefused('--merges 0', () => parseArgs(['--tree', '.', '--merges', '0']))
    assertRefused('a coverage count off by one', () => {
        const tampered = measure({ files, fastTotal: 4, selections })
        tampered.covered += 1
        assertEqual(tampered.covered, 2, 'the tampered coverage count')
    })
    return 'selection-coverage self-test: 12 checks passed, 2 refusals'
}

/* ------------------------------------------------------------------ arguments */

export function parseArgs(argv) {
    const options = { tree: null, merges: 40, base: 'origin/integration', json: false, selfTest: false, help: false }
    for (let i = 0; i < argv.length; i += 1) {
        const arg = argv[i]
        if (arg === '--tree') options.tree = argv[++i]
        else if (arg === '--merges') options.merges = Number(argv[++i])
        else if (arg === '--base') options.base = argv[++i]
        else if (arg === '--json') options.json = true
        else if (arg === '--self-test') options.selfTest = true
        else if (arg === '--help' || arg === '-h') options.help = true
        else throw new Error(`unknown argument: ${arg}`)
    }
    if (!Number.isInteger(options.merges) || options.merges < 1) {
        throw new Error(`--merges takes a positive whole number; got ${options.merges}`)
    }
    if (!options.selfTest && !options.help && !options.tree) throw new Error('--tree <checkout> is required')
    return options
}

/* ------------------------------------------------------------------ main */

async function run(argv) {
    const options = parseArgs(argv)
    if (options.help) {
        console.log('node internal/tools/selection-coverage.mjs --tree <checkout> [--merges N] [--base <ref>] [--json]')
        console.log('node internal/tools/selection-coverage.mjs --self-test')
        return 0
    }
    if (options.selfTest) {
        console.log(selfTest())
        return 0
    }

    const tree = path.resolve(options.tree)
    const selection = await import(pathToFileURL(path.join(tree, 'scripts/lib/merge-selection.mjs')).href)
    const files = planFiles(tree)
    const inventory = fastLayer(tree)
    const merges = lastMerges(tree, options.base, options.merges)
    const listFile = path.join(os.tmpdir(), `selection-coverage-${process.pid}.txt`)
    const selections = []
    try {
        for (const merge of merges) {
            const changed = filesOfMerge(tree, merge.sha)
            fs.writeFileSync(listFile, changed.join('\n') + '\n')
            let plans = null
            let error = null
            try {
                plans = selection.selectedPlans(tree, `${merge.sha}^1`, listFile)
            } catch (thrown) {
                error = String(thrown.message ?? thrown)
            }
            selections.push({ sha: merge.sha.slice(0, 10), subject: merge.subject, files: changed.length, plans, error })
        }
    } finally {
        if (fs.existsSync(listFile)) fs.unlinkSync(listFile)
    }

    const result = measure({ files, fastTotal: inventory.total, selections })
    const report = {
        tree,
        base: options.base,
        merges: options.merges,
        planFiles: files.length,
        byDirectory: countsByDirectory(files),
        fastLayer: inventory,
        ...result,
    }

    if (options.json) {
        console.log(JSON.stringify(report, null, 1))
        return 0
    }

    console.log(`SELECTION_COVERAGE tree=${tree}`)
    console.log(`plan files: ${report.planFiles}`)
    console.log(`by directory: ${Object.entries(report.byDirectory).map(([k, v]) => `${k} ${v}`).join(', ')}`)
    console.log(`fast layer: ${inventory.total} plan file(s) (${inventory.text})`)
    console.log(`merges read: ${report.merges} (${options.base}, first parent)`)
    console.log(`merges that named plans: ${report.withPlans}; selection empty: ${report.empty}; selector error: ${report.errored}`)
    console.log(`covered: ${report.covered} of ${report.fastFiles}; never selected: ${report.never.length}`)
    console.log(`never selected by layer: ${Object.entries(report.byLayer).sort((a, b) => b[1] - a[1]).map(([k, v]) => `${k} ${v}`).join(', ')}`)
    console.log('--- per merge (newest first):')
    for (const merge of report.perMerge) {
        const plans = merge.plans === null ? '-' : String(merge.plans)
        console.log(`${merge.sha} ${merge.kind.padEnd(6)} plans=${plans.padStart(2)} files=${String(merge.files).padStart(3)} ${merge.subject.slice(0, 60)}`)
    }
    return 0
}

if (import.meta.url === pathToFileURL(process.argv[1] ?? '').href) {
    try {
        process.exitCode = await run(process.argv.slice(2))
    } catch (error) {
        console.error(`selection-coverage: ${error.message}`)
        process.exitCode = 2
    }
}