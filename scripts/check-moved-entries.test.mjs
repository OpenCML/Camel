// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import '../test/tools/git-env.mjs';

/**
 * Self-check of `scripts/check-moved-entries.mjs` and the `removed` mark, over throwaway
 * repositories: an entry that leaves with no successor is recorded as removed, and the checker asks
 * the tree the question the mark is a claim about -- the name is gone, and nothing that did not run
 * its program before runs it now. The reverse fixtures are the point: a removal that did not happen
 * is refused, whether the entry is still declared or a new name took its case over. A case file that
 * was already run by another entry stays legal, so the check refuses a re-printed program and not a
 * shared case.
 *
 * Each scenario copies the checker and the modules it imports into its own repository, builds a
 * base tree, then a commit that removes an entry, then the tree the scenario is about, and reads the
 * checker's own lines with `--before <base> --after <scenario>`.
 */
import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { copyWithImports } from '../test/tools/fixture-modules.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..')
const MAP = 'test/selection/moved-entries.json'

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}

function git(cwd, ...args) {
    const ran = spawnSync('git', args, { cwd, encoding: 'utf8', windowsHide: true })
    if (ran.status !== 0) throw new Error(`git ${args.join(' ')}: ${ran.stderr}`)
    return ran.stdout.trim()
}

const entry = (name, rel) =>
    `[[tests]]\nname = "${name}"\nkind = "behavior"\ncase = "${rel}"\nargs = ["\${case}"]\nexpect_exit = 0\n`
const planText = (id, ...entries) => `id = "${id}"\ntier = "fast"\n\n${entries.join('\n')}`
const mapText = (entries) => `${JSON.stringify({ comment: 'fixture', entries }, null, 2)}\n`

const CASES = { 'test/cases/keep.cml': 'let kept = 1\n', 'test/cases/leaves.cml': 'let leaves = 2\n' }
const KEEP = planText('keep', entry('kept', '../../../../cases/keep.cml'))
const GONE = planText('gone', entry('leaves', '../../../../cases/leaves.cml'))
const GONE_SAME_CASE = planText('gone2', entry('leaves', '../../../../cases/keep.cml'))
const AGAIN = planText('again', entry('still_runs', '../../../../cases/leaves.cml'))

const made = []

/**
 * A repository with the checker copied in, a base tree and a commit that removes one entry.
 *
 * The checker comes with every module it imports, read out of the checker rather than listed here: a
 * list goes stale the moment the checker gains an import, and the scenario then stops at a module
 * error instead of at the removal it is about.
 */
function scenario({ keepPlan = KEEP, gonePlan = GONE, removeCase = true } = {}) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'moved-entries-'))
    made.push(dir)
    copyWithImports(REPO, dir, ['scripts/check-moved-entries.mjs'])
    const write = (rel, text) => {
        fs.mkdirSync(path.dirname(path.join(dir, rel)), { recursive: true })
        fs.writeFileSync(path.join(dir, rel), text)
    }
    write('test/plans/feat/x/keep.plan.toml', keepPlan)
    write('test/plans/feat/x/gone.plan.toml', gonePlan)
    for (const [rel, text] of Object.entries(CASES)) write(rel, text)
    write(MAP, mapText([]))
    git(dir, 'init', '-q', '-b', 'work')
    git(dir, 'config', 'user.email', 'selfcheck@example.invalid')
    git(dir, 'config', 'user.name', 'selfcheck')
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'base')
    const base = git(dir, 'rev-parse', 'HEAD')

    fs.rmSync(path.join(dir, 'test/plans/feat/x/gone.plan.toml'))
    if (removeCase) fs.rmSync(path.join(dir, 'test/cases/leaves.cml'))
    write(
        MAP,
        mapText([
            {
                old: `${gonePlan.includes('id = "gone2"') ? 'gone2' : 'gone'}/leaves`,
                removed: true,
                why: 'the transform that made it left with it',
            },
        ]),
    )
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'the entry leaves')
    const removed = git(dir, 'rev-parse', 'HEAD')
    return { dir, base, removed, write }
}

/** Run the checker over this repository's two refs and read what it printed. */
function run(dir, before, after) {
    const ran = spawnSync(process.execPath, [path.join(dir, 'scripts/check-moved-entries.mjs'), '--before', before, '--after', after], {
        cwd: dir,
        encoding: 'utf8',
        windowsHide: true,
    })
    return { code: ran.status, out: `${ran.stdout}${ran.stderr}` }
}

function commit(dir, message) {
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', message)
    return git(dir, 'rev-parse', 'HEAD')
}

/** Run the registration half of the checker: the batch's rows against the names it removes. */
function runReg(dir, before, after) {
    const ran = spawnSync(process.execPath, [path.join(dir, 'scripts/check-moved-entries.mjs'), '--before', before, '--after', after, '--only-registration'], {
        cwd: dir,
        encoding: 'utf8',
        windowsHide: true,
    })
    return { code: ran.status, out: `${ran.stdout}${ran.stderr}` }
}

try {
    // 1. The removal as it is recorded: the name is gone, its case is gone, nothing runs it.
    {
        const { dir, base, removed } = scenario()
        const r = run(dir, base, removed)
        check('a removed entry with no writer left: the batch holds, exit 0', r.code === 0 && r.out.includes('the batch holds'), `${r.code} ${r.out}`)
        check(
            'a removed entry counts as one entry fewer, and the summary says how many',
            r.out.includes('1 removed') && !r.out.includes('entry count:'),
            r.out,
        )
    }
    // 2. Reverse fixture: the entry the map calls removed is still declared.
    {
        const { dir, base, removed, write } = scenario()
        write('test/plans/feat/x/gone.plan.toml', GONE)
        const after = commit(dir, 'the entry stays')
        const r = run(dir, base, after)
        check(
            'a removed entry that is still declared: refused by name, exit 1',
            r.code === 1 && r.out.includes('gone/leaves: 1 entries after the batch; a removed entry leaves none'),
            `${r.code} ${r.out}`,
        )
    }
    // 3. Reverse fixture: the name is gone but a new name runs the program it ran.
    {
        const { dir, base, removed, write } = scenario()
        write('test/cases/leaves.cml', CASES['test/cases/leaves.cml'])
        write('test/plans/feat/x/again.plan.toml', AGAIN)
        const after = commit(dir, 'another entry takes the case over')
        const r = run(dir, base, after)
        check(
            'a removed entry whose program a new name runs: refused, the writer is named, exit 1',
            r.code === 1 && r.out.includes('still run by again/still_runs'),
            `${r.code} ${r.out}`,
        )
    }
    // 4. A `removed` row that also names a successor is a contradiction.
    {
        const { dir, base, removed, write } = scenario()
        write(
            MAP,
            mapText([{ old: 'gone/leaves', new: 'keep/kept', removed: true, why: 'it went' }]),
        )
        const after = commit(dir, 'the row names a successor too')
        const r = run(dir, base, after)
        check(
            'a removed row naming a successor: refused, exit 1',
            r.code === 1 && r.out.includes('a removed entry has no successor'),
            `${r.code} ${r.out}`,
        )
    }
    // 5. The case file another entry already ran is not a writer that appeared: a shared case stays
    // legal, which is what keeps the check from refusing a re-printed program and every shared file.
    {
        const { dir, base, removed } = scenario({ gonePlan: GONE_SAME_CASE, removeCase: false })
        const r = run(dir, base, removed)
        check('a case file an earlier entry still runs: not a writer, the batch holds', r.code === 0 && r.out.includes('the batch holds'), `${r.code} ${r.out}`)
    }
    // 6. The other half of the count: a batch that removes one entry and brings in an unrelated one.
    {
        const { dir, base, write } = scenario()
        write('test/plans/feat/x/fresh.plan.toml', planText('fresh', entry('arrives', '../../../../cases/fresh.cml')))
        write('test/cases/fresh.cml', 'let fresh = 3\n')
        write(
            MAP,
            mapText([
                { old: 'gone/leaves', removed: true, why: 'the transform that made it left with it' },
                { new: 'fresh/arrives', added: true, plan: 'test/plans/feat/x/fresh.plan.toml', why: 'the tool has no test of its own yet' },
            ]),
        )
        const after = commit(dir, 'and a new entry arrives')
        const r = run(dir, base, after)
        check(
            'a batch that removes one entry and adds an unrelated one: both halves named, the batch holds',
            r.code === 0 && r.out.includes('the batch holds') && r.out.includes('1 removed, 1 added'),
            `${r.code} ${r.out}`,
        )
    }
    // 7. Reverse fixture: an added row that also names a source.
    {
        const { dir, base, write } = scenario()
        write('test/plans/feat/x/fresh.plan.toml', planText('fresh', entry('arrives', '../../../../cases/fresh.cml')))
        write('test/cases/fresh.cml', 'let fresh = 3\n')
        write(
            MAP,
            mapText([
                { old: 'gone/leaves', removed: true, why: 'the transform that made it left with it' },
                { old: 'keep/kept', new: 'fresh/arrives', added: true, plan: 'test/plans/feat/x/fresh.plan.toml', why: 'it is new' },
            ]),
        )
        const after = commit(dir, 'and a new entry arrives with a source')
        const r = run(dir, base, after)
        check('an added row naming a source: refused, exit 1', r.code === 1 && r.out.includes('an added entry has no source'), `${r.code} ${r.out}`)
    }
// 8. The registration half: a batch that declares the entry it removes is let through.
    {
        const { dir, base, removed } = scenario()
        const r = runReg(dir, base, removed)
        check(
            'a removal the batch declares: registration passes, exit 0',
            r.code === 0 && r.out.includes('every entry this batch removes or renames is declared'),
            `${r.code} ${r.out}`,
        )
    }
    // 9. The registration half: the same removal with no row is refused, and the line names the
    //    entry and both rows it could write.
    {
        const { dir, base, write } = scenario()
        write(MAP, mapText([]))
        const silent = commit(dir, 'the entry leaves with nothing said')
        const r = runReg(dir, base, silent)
        check(
            'a removal with no row: refused, exit 1, and the entry is named',
            r.code === 1 && r.out.includes('gone/leaves: this batch removes or renames it') && r.out.includes('removed": true'),
            `${r.code} ${r.out}`,
        )
        check(
            'the refusal says which file the row goes in and how many names went undeclared',
            r.out.includes('test/selection/moved-entries.json') && r.out.includes('1 entry(s) removed or renamed with no row'),
            r.out,
        )
    }
} finally {
    for (const dir of made) fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`check-moved-entries.test: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)