// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import '../test/tools/git-env.mjs';

/**
 * Self-check of `scripts/check-moved-entries.mjs`, over throwaway repositories: the checker reports
 * the entries a batch adds, removes and moves, and refuses nothing for them. Every scenario ends in
 * exit 0 whatever the lists hold, and the lists name the entries.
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

try {
    // 1. A removal the map declares: listed as removed with its reason, exit 0.
    {
        const { dir, base, removed } = scenario()
        const r = run(dir, base, removed)
        check('a declared removal is listed with its reason, exit 0', r.code === 0 && r.out.includes('removed (1):') && r.out.includes('gone/leaves -- the transform that made it left with it'), `${r.code} ${r.out}`)
        check('and the summary counts it', r.out.includes('1 removed') && r.out.includes('0 added'), r.out)
    }
    // 2. A removal with no row is listed the same way, exit 0.
    {
        const { dir, base, write } = scenario()
        write(MAP, mapText([]))
        const silent = commit(dir, 'the entry leaves with nothing said')
        const r = run(dir, base, silent)
        check('a removal with no row is listed by name, exit 0', r.code === 0 && r.out.includes('removed (1):') && r.out.includes('gone/leaves'), `${r.code} ${r.out}`)
    }
    // 3. An entry that is still declared although the map calls it removed is not refused.
    {
        const { dir, base, write } = scenario()
        write('test/plans/feat/x/gone.plan.toml', GONE)
        const after = commit(dir, 'the entry stays')
        const r = run(dir, base, after)
        check('a removed row whose entry stays: nothing is listed as removed, exit 0', r.code === 0 && r.out.includes('removed (0)'), `${r.code} ${r.out}`)
    }
    // 4. A new name that runs the program of a removed one is just an added entry.
    {
        const { dir, base, write } = scenario()
        write('test/cases/leaves.cml', CASES['test/cases/leaves.cml'])
        write('test/plans/feat/x/again.plan.toml', AGAIN)
        const after = commit(dir, 'another entry takes the case over')
        const r = run(dir, base, after)
        check('a new entry that runs the removed program is listed as added, exit 0', r.code === 0 && r.out.includes('added (1):') && r.out.includes('again/still_runs'), `${r.code} ${r.out}`)
    }
    // 5. A batch that removes one entry and adds an unrelated one lists both halves.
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
            'a batch that removes one entry and adds another lists both, exit 0',
            r.code === 0 && r.out.includes('1 removed') && r.out.includes('1 added') && r.out.includes('fresh/arrives -- the tool has no test of its own yet'),
            `${r.code} ${r.out}`,
        )
    }
    // 6. A move the map declares is one line, not a removal and an addition.
    {
        const { dir, base, write } = scenario()
        write('test/plans/feat/x/gone.plan.toml', GONE)
        write('test/plans/feat/x/gone.plan.toml', planText('gone', entry('leaves_here', '../../../../cases/leaves.cml')))
        write('test/cases/leaves.cml', CASES['test/cases/leaves.cml'])
        write(MAP, mapText([{ old: 'gone/leaves', new: 'gone/leaves_here', plan: 'test/plans/feat/x/gone.plan.toml', split: false }]))
        const after = commit(dir, 'the entry is renamed')
        const r = run(dir, base, after)
        check(
            'a declared rename is listed as moved, not as removed and added, exit 0',
            r.code === 0 && r.out.includes('moved (1):') && r.out.includes('gone/leaves -> gone/leaves_here') && r.out.includes('removed (0)') && r.out.includes('added (0)'),
            `${r.code} ${r.out}`,
        )
    }
    // 7. A moved row whose entry changed is a note, and still exit 0.
    {
        const { dir, base, write } = scenario()
        write('test/plans/feat/x/gone.plan.toml', planText('gone', entry('leaves_here', '../../../../cases/keep.cml')))
        write(MAP, mapText([{ old: 'gone/leaves', new: 'gone/leaves_here', plan: 'test/plans/feat/x/gone.plan.toml', split: false }]))
        const after = commit(dir, 'the entry is renamed and runs another case')
        const r = run(dir, base, after)
        check('a moved row that differs from its source prints a note, exit 0', r.code === 0 && r.out.includes('note: gone/leaves_here'), `${r.code} ${r.out}`)
    }
    // 7b. Names the table declares that no plan matches are listed, and the exit code stays 0.
    {
        const { dir, base, removed, write } = scenario()
        write(MAP, mapText([
            { new: 'gone/invented', added: true, why: 'declared but never written' },
            { old: 'keep/kept', removed: true, why: 'declared gone but still defined' },
        ]))
        const after = commit(dir, 'the table names entries the plans do not match')
        const r = run(dir, base, after)
        check(
            'a declared name the plans do not match is listed under its own heading, exit 0',
            r.code === 0 && r.out.includes('names the table declares that the plans do not match (2):') && r.out.includes('gone/invented') && r.out.includes('keep/kept'),
            `${r.code} ${r.out}`,
        )
        const quiet = run(dir, base, removed)
        check('and a table that matches the plans prints no such heading', quiet.code === 0 && !quiet.out.includes('do not match'), quiet.out)
    }
    // 8. A usage error is the one exit 2.
    {
        const { dir } = scenario()
        const ran = spawnSync(process.execPath, [path.join(dir, 'scripts/check-moved-entries.mjs'), '--before', 'HEAD'], { cwd: dir, encoding: 'utf8', windowsHide: true })
        check('a missing --after is a usage error, exit 2', ran.status === 2, `${ran.status} ${ran.stderr}`)
    }
} finally {
    for (const dir of made) fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`check-moved-entries.test: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)