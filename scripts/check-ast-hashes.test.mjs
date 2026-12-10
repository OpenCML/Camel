// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

import '../test/tools/git-env.mjs';

// SPDX-License-Identifier: MIT

/**
 * Self-check of the base `scripts/check-ast-hashes.mjs --changed` narrows to: it is the one
 * `scripts/lib/changed-base.mjs` names, and a checkout where none resolves reads the whole record
 * instead of refusing.
 *
 * Each case copies the checker and the files it imports into a throwaway repository and runs it
 * there with `--changed`. The only `.cml` the repository changes sits under `internal/`, which is
 * outside the snapshot's corpus, so a narrow run ends at "nothing for this gate to read" without
 * needing a parser; a whole-record run goes on to read the golden, which the repository lacks, and
 * stops there -- after the line that says which of the two it is.
 */
import { spawnSync } from './lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { copyWithImports } from '../test/tools/fixture-modules.mjs'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..')

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks++
    if (!ok) failed++
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}

function git(cwd, ...args) {
    const ran = spawnSync('git', args, { cwd, encoding: 'utf8', windowsHide: true })
    if (ran.status !== 0) throw new Error(`git ${args.join(' ')}: ${ran.stderr}`)
    return ran.stdout.trim()
}

/**
 * A repository with the checker copied in, one base commit and one commit that changes a draft `.cml`.
 *
 * The checker comes with every module it imports, read out of the checker rather than listed here: a
 * list goes stale the moment the checker gains an import, and the fixture then stops at a module
 * error that is not about the narrowing it is meant to measure.
 */
function makeRepo() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ast-base-'))
    copyWithImports(REPO, dir, ['scripts/check-ast-hashes.mjs'])
    git(dir, 'init', '-q', '-b', 'work')
    git(dir, 'config', 'user.email', 'selfcheck@example.invalid')
    git(dir, 'config', 'user.name', 'selfcheck')
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'base')
    const base = git(dir, 'rev-parse', 'HEAD')
    fs.mkdirSync(path.join(dir, 'internal'), { recursive: true })
    fs.writeFileSync(path.join(dir, 'internal', 'draft.cml'), 'let a = 1\n')
    git(dir, 'add', '-A')
    git(dir, 'commit', '-q', '-m', 'draft')
    return { dir, base }
}

function run(dir, env = {}, extra = ['--changed']) {
    const clean = { ...process.env }
    delete clean.CAMEL_TEST_BASE
    const ran = spawnSync(process.execPath, ['scripts/check-ast-hashes.mjs', ...extra], {
        cwd: dir,
        encoding: 'utf8',
        env: { ...clean, ...env },
        windowsHide: true
    })
    return { code: ran.status, out: `${ran.stdout}${ran.stderr}` }
}

const made = []
function repo() {
    const r = makeRepo()
    made.push(r.dir)
    return r
}

// The answer as a caller reads it: the one line of fields this run ends with. A check that reads it
// cannot be moved by a reworded sentence -- the sentences stay what a lane reads and repairs the
// record from, and this file compares none of them.
const STATE = 'CHECK_AST_HASHES_STATE '
function stateOf(out) {
    const line = out.split('\n').filter((one) => one.startsWith(STATE)).pop()
    if (!line) return null
    try {
        return JSON.parse(line.slice(STATE.length))
    } catch {
        return null
    }
}

try {
    // 1. CI shape: no origin/develop, no origin/integration, no CAMEL_TEST_BASE.
    {
        const { dir } = repo()
        const r = run(dir)
        const state = stateOf(r.out)
        check('no base resolves: the whole record is read, and says so', state?.baseHow === 'unresolved' && state.scope === 'whole' && state.reason !== 'base-unresolvable', r.out)
        check('no base resolves: not refused for the base', state?.reason !== 'base-unresolvable', r.out)
        check('no base resolves: not a narrow run', state?.scope === 'whole', r.out)
    }
    // 2. CAMEL_TEST_BASE names a commit: the narrow run against it.
    {
        const { dir, base } = repo()
        const r = run(dir, { CAMEL_TEST_BASE: base })
        const state = stateOf(r.out)
        check('CAMEL_TEST_BASE: names itself as the base', state?.baseHow === 'env' && state.base === base, r.out)
        check('CAMEL_TEST_BASE: narrow run over the diff, exit 0', r.code === 0 && state?.scope === 'changed' && state.changed === 1, `${r.code} ${r.out}`)
    }
    // 3. origin/integration exists: the merge base with it is the base.
    {
        const { dir, base } = repo()
        git(dir, 'update-ref', 'refs/remotes/origin/integration', base)
        git(dir, 'update-ref', 'refs/remotes/origin/develop', 'HEAD')
        const r = run(dir)
        const state = stateOf(r.out)
        check('origin/integration: the merge base is the base', state?.baseHow === 'merge-base' && state.base === base, r.out)
        check('origin/integration: narrow run over the diff, exit 0', r.code === 0 && state?.changed === 1, `${r.code} ${r.out}`)
    }
    // 4. only origin/develop exists: it is the last resort.
    {
        const { dir, base } = repo()
        git(dir, 'update-ref', 'refs/remotes/origin/develop', base)
        const r = run(dir)
        check('origin/develop only: used as the fallback', stateOf(r.out)?.baseHow === 'fallback' && r.code === 0, `${r.code} ${r.out}`)
    }
    // 5. a CAMEL_TEST_BASE that names nothing: nothing resolves, and no other base is read instead.
    {
        const { dir } = repo()
        const r = run(dir, { CAMEL_TEST_BASE: 'no-such-ref' })
        const state = stateOf(r.out)
        check(
            'unresolvable CAMEL_TEST_BASE: refused by name, exit 2, nothing read',
            r.code === 2 && state?.status === 'undecided' && state.reason === 'base-unresolvable' && state.base === 'no-such-ref' && state.baseHow === 'env' && state.stale === null,
            `${r.code} ${r.out}`,
        )
    }
    // 6. --base: a ref that does not exist is refused by name and never answered with another base; a sha
    // that exists is used; nothing given takes the default chain.
    {
        const { dir, base } = repo()
        git(dir, 'update-ref', 'refs/remotes/origin/develop', base)
        const refused = run(dir, {}, ['--base', 'origin/integration'])
        const refusedState = stateOf(refused.out)
        check(
            '--base naming a ref that does not exist: exit 2, named, no fallback to another base',
            refused.code === 2 && refusedState?.status === 'undecided' && refusedState.reason === 'base-unresolvable' && refusedState.base === 'origin/integration' && refusedState.baseHow === 'explicit',
            `${refused.code} ${refused.out}`,
        )
        const given = run(dir, {}, ['--base', base])
        const givenState = stateOf(given.out)
        check('--base naming a sha that exists: used', given.code === 0 && givenState?.baseHow === 'explicit' && givenState.base === base, `${given.code} ${given.out}`)
        const none = run(dir, {}, ['--changed'])
        check('nothing given: the default chain answers', none.code === 0 && stateOf(none.out)?.baseHow === 'fallback', `${none.code} ${none.out}`)
    }
    // 7. the record is in the diff and lost a row: the file still in the tree is missing (exit 1), the
    // file deleted with its row is a deletion (exit 0). No `.cml` is in the diff in the first case, so
    // no parser is needed.
    {
        const golden = 'test/plans/feat/parse/golden/ast_hashes.txt'
        const rows = ['0123456789abcdef ok test/cases/keep.cml', 'fedcba9876543210 ok test/cases/drop.cml']
        const build = (deleteFile) => {
            const { dir } = repo()
            fs.mkdirSync(path.join(dir, 'test/cases'), { recursive: true })
            fs.mkdirSync(path.dirname(path.join(dir, golden)), { recursive: true })
            fs.writeFileSync(path.join(dir, 'test/cases/keep.cml'), 'let a = 1\n')
            fs.writeFileSync(path.join(dir, 'test/cases/drop.cml'), 'let b = 2\n')
            fs.writeFileSync(path.join(dir, golden), rows.join('\n') + '\n')
            git(dir, 'add', '-A')
            git(dir, 'commit', '-q', '-m', 'record')
            const recordBase = git(dir, 'rev-parse', 'HEAD')
            fs.writeFileSync(path.join(dir, golden), rows[0] + '\n')
            if (deleteFile) fs.rmSync(path.join(dir, 'test/cases/drop.cml'))
            git(dir, 'add', '-A')
            git(dir, 'commit', '-q', '-m', 'lose a row')
            return { dir, recordBase }
        }
        const lost = build(false)
        const r1 = run(lost.dir, {}, ['--base', lost.recordBase])
        const s1 = stateOf(r1.out)
        check(
            'record lost a row, file still in the tree: missing, exit 1',
            r1.code === 1 && s1?.status === 'stale' && s1.missing === 1 && s1.stale === 1 && r1.out.includes('test/cases/drop.cml'),
            `${r1.code} ${r1.out}`,
        )
        const deleted = build(true)
        const r2 = run(deleted.dir, {}, ['--base', deleted.recordBase])
        const s2 = stateOf(r2.out)
        check(
            'record lost a row and the file is deleted too: a deletion, not reported, exit 0',
            r2.code === 0 && s2?.status === 'ok' && s2.stale === 0,
            `${r2.code} ${r2.out}`,
        )
    }
} finally {
    for (const dir of made) fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`check-ast-hashes.test: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
