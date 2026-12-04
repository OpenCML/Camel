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
import { spawnSync } from 'node:child_process'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const HERE = path.dirname(fileURLToPath(import.meta.url))
const REPO = path.resolve(HERE, '..')
const COPIES = ['scripts/check-ast-hashes.mjs', 'scripts/lib/changed-base.mjs', 'test/tools/camel-arg.mjs', 'scripts/lib/reading-scope.mjs', 'scripts/common.js']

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

/** A repository with the checker copied in, one base commit and one commit that changes a draft `.cml`. */
function makeRepo() {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ast-base-'))
    for (const rel of COPIES) {
        fs.mkdirSync(path.dirname(path.join(dir, rel)), { recursive: true })
        fs.copyFileSync(path.join(REPO, rel), path.join(dir, rel))
    }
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

try {
    // 1. CI shape: no origin/develop, no origin/integration, no CAMEL_TEST_BASE.
    {
        const { dir } = repo()
        const r = run(dir)
        check('no base resolves: the whole record is read, and says so', /base unresolvable .*read the whole record/.test(r.out), r.out)
        check('no base resolves: not refused for the base', !/this checkout has no ref|bad revision/.test(r.out), r.out)
        check('no base resolves: not a narrow run', !/changed against/.test(r.out), r.out)
    }
    // 2. CAMEL_TEST_BASE names a commit: the narrow run against it.
    {
        const { dir, base } = repo()
        const r = run(dir, { CAMEL_TEST_BASE: base })
        check('CAMEL_TEST_BASE: names itself as the base', r.out.includes('CAMEL_TEST_BASE') && r.out.includes(base), r.out)
        check('CAMEL_TEST_BASE: narrow run over the diff, exit 0', r.code === 0 && /1 \.cml file\(s\) changed against/.test(r.out), `${r.code} ${r.out}`)
    }
    // 3. origin/integration exists: the merge base with it is the base.
    {
        const { dir, base } = repo()
        git(dir, 'update-ref', 'refs/remotes/origin/integration', base)
        git(dir, 'update-ref', 'refs/remotes/origin/develop', 'HEAD')
        const r = run(dir)
        check('origin/integration: the merge base is the base', r.out.includes('merge base of HEAD and origin/integration') && r.out.includes(base), r.out)
        check('origin/integration: narrow run over the diff, exit 0', r.code === 0 && /1 \.cml file\(s\) changed against/.test(r.out), `${r.code} ${r.out}`)
    }
    // 4. only origin/develop exists: it is the last resort.
    {
        const { dir, base } = repo()
        git(dir, 'update-ref', 'refs/remotes/origin/develop', base)
        const r = run(dir)
        check('origin/develop only: used as the fallback', r.out.includes('origin/develop, because origin/integration cannot be read') && r.code === 0, `${r.code} ${r.out}`)
    }
    // 5. a CAMEL_TEST_BASE that names nothing: nothing resolves, the whole record is read.
    {
        const { dir } = repo()
        const r = run(dir, { CAMEL_TEST_BASE: 'no-such-ref' })
        check('unresolvable CAMEL_TEST_BASE: refused by name, exit 2, nothing read', r.code === 2 && r.out.includes('CAMEL_TEST_BASE no-such-ref does not resolve') && !/read the whole record|changed against/.test(r.out), `${r.code} ${r.out}`)
    }
    // 6. --base: a ref that does not exist is refused by name and never answered with another base; a sha
    // that exists is used; nothing given takes the default chain.
    {
        const { dir, base } = repo()
        git(dir, 'update-ref', 'refs/remotes/origin/develop', base)
        const refused = run(dir, {}, ['--base', 'origin/integration'])
        check('--base naming a ref that does not exist: exit 2, named, no fallback to another base', refused.code === 2 && refused.out.includes('--base origin/integration does not resolve') && !/HEAD~1|as the diff base|changed against/.test(refused.out), `${refused.code} ${refused.out}`)
        const given = run(dir, {}, ['--base', base])
        check('--base naming a sha that exists: used', given.code === 0 && given.out.includes('changed against') && given.out.includes(base.slice(0, 12)), `${given.code} ${given.out}`)
        const none = run(dir, {}, ['--changed'])
        check('nothing given: the default chain answers', none.code === 0 && none.out.includes('origin/develop, because origin/integration cannot be read'), `${none.code} ${none.out}`)
    }
} finally {
    for (const dir of made) fs.rmSync(dir, { recursive: true, force: true })
}

console.log(`check-ast-hashes.test: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)
