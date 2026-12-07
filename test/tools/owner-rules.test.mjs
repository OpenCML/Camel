#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The owner's rules, asserted where a program can answer for them: the merge seat runs no plan, the
 * push asks a merge for a build record and no longer reads its `Lane-Reading` (the reading is written
 * for the seat's reuse and the promotion's comparison), and a red the promotion found becomes an
 * emergency at two hours instead of a nudge.
 *
 * Every check builds its own throwaway repository, so a red here is one of these rules and not the
 * state of the checkout it was run in.
 *
 * Usage: node test/tools/owner-rules.test.mjs
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { DEFAULT_LIMITS, RULES } from '../../internal/tools/camel-oversight/rules.js'
import { releaseRefusal } from '../../scripts/lib/promotion-build.mjs'

const here = path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'))
const root = path.join(os.tmpdir(), `owner-rules-${process.pid}`)
const tool = path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs')
const hook = path.resolve(here, '..', '..', 'scripts', 'hooks', 'pre-push')

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (ok) {
        console.log(`ok   ${name}`)
        return
    }
    failed += 1
    console.log(`FAIL  ${name}`)
    for (const line of String(detail).split('\n').slice(0, 20)) if (line.trim()) console.log(`      ${line}`)
}

function run(command, args, options = {}) {
    const result = spawnSync(command, args, { encoding: 'utf8', ...options })
    return { status: result.status ?? -1, out: `${result.stdout ?? ''}${result.stderr ?? ''}` }
}

function git(cwd, args) {
    const result = run('git', ['-C', cwd, ...args])
    if (result.status !== 0) throw new Error(`git ${args.join(' ')}: ${result.out}`)
    return result.out.trim()
}

fs.rmSync(root, { recursive: true, force: true })
fs.mkdirSync(root, { recursive: true })

// --- 1. the merge seat builds once and runs no plan ---------------------------------
// The default build is a command on `internal/tools/camel-remote.ps1` in the seat, so the seat holds a
// fake one that records the arguments it was given. A plan run would be a second call with `-Plan`.
{
    const dir = path.join(root, 'seat')
    fs.mkdirSync(path.join(dir, 'internal', 'tools'), { recursive: true })
    const log = path.join(root, 'calls.log')
    fs.writeFileSync(
        path.join(dir, 'internal', 'tools', 'camel-remote.ps1'),
        `Add-Content -Path '${log.replace(/'/g, "''")}' -Value ($args -join ' ')\nexit 0\n`,
    )
    run('git', ['init', '--bare', '--quiet', path.join(root, 'seat-remote.git')])
    run('git', ['init', '--quiet', dir])
    git(dir, ['config', 'user.email', 't@t'])
    git(dir, ['config', 'user.name', 't'])
    fs.writeFileSync(path.join(dir, 'a.txt'), 'base\n')
    git(dir, ['add', '-A'])
    git(dir, ['commit', '--quiet', '-m', 'base'])
    git(dir, ['branch', '-M', 'integration'])
    git(dir, ['remote', 'add', 'origin', path.join(root, 'seat-remote.git')])
    git(dir, ['push', '--quiet', 'origin', 'integration'])
    git(dir, ['checkout', '--quiet', '-b', 'lane/a'])
    fs.writeFileSync(path.join(dir, 'x.txt'), 'lane\n')
    git(dir, ['add', '-A'])
    git(dir, ['commit', '--quiet', '-m', 'adds x'])
    git(dir, ['checkout', '--quiet', 'integration'])
    const batch = run('node', [tool, '--seat', dir, '--lane', 'lane/a', '--no-fetch', '--build-timeout', '120'])
    const calls = fs.existsSync(log) ? fs.readFileSync(log, 'utf8').split('\n').filter(Boolean) : []
    check(
        'a batch calls the build once and runs no plan reading',
        calls.length === 1 && calls[0].includes('-Build') && !calls[0].includes('-Plan'),
        `${batch.out}\ncalls: ${JSON.stringify(calls)}`,
    )
    check('the batch that ran no reading still exits 0', batch.status === 0, batch.out)
}

// --- a repository with a remote, a merge, and one record ---------------------------
function fixture(name) {
    const base = path.join(root, name)
    fs.mkdirSync(base, { recursive: true })
    const remote = path.join(base, 'remote.git')
    const seed = path.join(base, 'seed')
    const seat = path.join(base, 'seat')
    run('git', ['init', '--bare', '--quiet', remote])
    run('git', ['init', '--quiet', seed])
    git(seed, ['config', 'user.email', 't@t'])
    git(seed, ['config', 'user.name', 't'])
    fs.writeFileSync(path.join(seed, 'a.txt'), 'base\n')
    // The pre-push hook reads `internal/work` through `scripts/work.mjs`; this fixture has no panel,
    // and that rule belongs to its own test, so the stub is its answer for a tree with nothing in
    // flight.
    fs.mkdirSync(path.join(seed, 'scripts'), { recursive: true })
    fs.writeFileSync(path.join(seed, 'scripts', 'work.mjs'), 'process.exit(0);\n')
    git(seed, ['add', '-A'])
    git(seed, ['commit', '--quiet', '-m', 'base'])
    git(seed, ['branch', '-M', 'integration'])
    git(seed, ['remote', 'add', 'origin', remote])
    git(seed, ['push', '--quiet', 'origin', 'integration'])
    git(seed, ['checkout', '--quiet', '-b', 'lane/a'])
    fs.writeFileSync(path.join(seed, 'x.txt'), 'lane\n')
    git(seed, ['add', '-A'])
    git(seed, ['commit', '--quiet', '-m', 'adds x'])
    git(seed, ['push', '--quiet', 'origin', 'lane/a'])
    git(seed, ['checkout', '--quiet', 'integration'])
    run('git', ['init', '--quiet', seat])
    git(seat, ['config', 'user.email', 't@t'])
    git(seat, ['config', 'user.name', 't'])
    git(seat, ['remote', 'add', 'origin', remote])
    git(seat, ['fetch', '--quiet', 'origin', '+refs/heads/*:refs/remotes/origin/*'])
    git(seat, ['checkout', '--quiet', '-B', 'integration', 'origin/integration'])
    // The hook the repository installs, so the push is the repository's own rule.
    const hooksDir = path.resolve(seat, git(seat, ['rev-parse', '--git-path', 'hooks']))
    fs.mkdirSync(hooksDir, { recursive: true })
    fs.copyFileSync(hook, path.join(hooksDir, 'pre-push'))
    return { base, remote, seed, seat, common: path.join(seat, '.git') }
}

// --- 2. the push does not read the Lane-Reading line -------------------------------
{
    const f = fixture('no-record')
    // The line names a record nobody wrote: the shape is right, the record is missing. The push used
    // to refuse this; what it asks now is a build record, which this merge does not need (it touches
    // no path the build reads), so the merge lands and the line is simply not read.
    const made = run('node', [tool, '--seat', f.seat, '--lane', 'origin/lane/a', '--build', 'node -p 1', '--no-fetch', '--push'])
    const landed = git(f.remote, ['log', '-1', '--format=%s', 'refs/heads/integration'])
    check(
        'a merge whose Lane-Reading names a record nobody wrote is no longer refused by the push',
        made.status === 0 && landed !== 'base' && !made.out.includes('does not stand'),
        `${made.out}\nremote integration tip: ${landed}`,
    )
}

// --- 4. two hours of a new red is an emergency ------------------------------------
{
    const rule = RULES.find((one) => one.id === 'unfixed-new-red')
    const due = RULES.find((one) => one.id === 'promotion-due')
    const read = (minutes) => ({
        newReds: { promotion: 129, reds: [['plan_a', 'case_x']], sinceMinutes: minutes, mergesSince: 3 },
        integration: { head: 'abcdef123', ageMinutes: 90, developBehind: 4 },
        develop: { head: 'fedcba321', ageMinutes: minutes },
    })
    const at100 = rule ? rule.check({ m: read(100), limits: DEFAULT_LIMITS }) : null
    const at121 = rule ? rule.check({ m: read(121), limits: DEFAULT_LIMITS }) : null
    check('the emergency does not fire before two hours', at100 === null, JSON.stringify(at100))
    check(
        'a red unfixed for two hours is an emergency naming the reds and the bisect',
        Boolean(at121) && at121.text.includes('121 分钟') && at121.text.includes('bisect-merge'),
        JSON.stringify(at121),
    )
    const promotion = due ? due.check({ m: read(121), limits: DEFAULT_LIMITS }) : null
    check('a promotion is due at 120 minutes, not 180', Boolean(promotion), JSON.stringify(promotion))
    check('the promotion limit is 120 minutes', DEFAULT_LIMITS.promotionMinutes === 120 && DEFAULT_LIMITS.unfixedRedMinutes === 120)
    const unreadable = rule ? rule.check({ m: { newReds: { unreadable: 'no two tables' } }, limits: DEFAULT_LIMITS }) : null
    check('a missing reading is reported, not passed over', Boolean(unreadable) && unreadable.text.includes('no two tables'))
}

// --- 5. a promotion reads Release, and says so -------------------------------
{
    const dir = path.join(root, 'promotion-build')
    fs.mkdirSync(path.join(dir, 'out', 'latest'), { recursive: true })
    const stamp = (value) => fs.writeFileSync(path.join(dir, 'out', 'latest', 'build-info.json'), JSON.stringify(value))
    check('an unbuilt tree is not refused: the run builds Release itself', releaseRefusal(dir) === null, String(releaseRefusal(dir)))
    stamp({ config: 'RelWithDebInfo' })
    const refused = releaseRefusal(dir)
    check(
        'a tree built for another configuration is refused, naming the configuration',
        typeof refused === 'string' && refused.includes('RelWithDebInfo') && refused.includes('Release'),
        String(refused),
    )
    stamp({ config: 'Release' })
    check('a Release tree is read', releaseRefusal(dir) === null, String(releaseRefusal(dir)))
    const promote = fs.readFileSync(path.resolve(here, '..', '..', 'scripts', 'promote.mjs'), 'utf8')
    check(
        'the promotion names the Release build itself instead of taking a default',
        promote.includes('-Build release'),
        'promote.mjs does not pass -Build release',
    )
}

// --- 6. a change to the owner's rules names a rule the registry lists -------------
{
    // The registry is the first column of the page's table, which is what the hook reads. The fixture
    // page is written in that shape so the same read applies here.
    const pageOf = (extra = []) =>
        [
            "| 编号 | 规矩 | 负责人原话与日期 | 由谁守住 |",
            '|---|---|---|---|',
            ...['owner-rules-registry', 'promotion-reads-release', 'lane-reads-own-tip', ...extra].map(
                (id) => `| \`${id}\` | 一条规矩 | 某日 | 某处 |`,
            ),
            '',
        ].join('\n')
    const page = pageOf()
    const attempt = (tag, line, pageText = page) => {
        const f = fixture(tag)
        git(f.seat, ['checkout', '--quiet', '-b', 'lane/rules'])
        fs.mkdirSync(path.join(f.seat, 'internal', 'collab'), { recursive: true })
        fs.writeFileSync(path.join(f.seat, 'internal', 'collab', 'owner-rules.md'), pageText)
        git(f.seat, ['add', '-A'])
        git(f.seat, ['commit', '--quiet', '-m', `the rules page, changed\n\n${line}`])
        git(f.seat, ['checkout', '--quiet', 'integration'])
        // An arrival is a merge, so the marker line goes on the merge's message, which is the commit a
        // reader of the page's history finds.
        // The trailer needs a paragraph of its own, so the line under test stands alone above it.
        git(f.seat, ['merge', '--quiet', '--no-ff', '-m', `Merge the rules page\n\n${line}\n\nLane-Reading: docs-only`, 'lane/rules'])
        const made = run('git', ['-C', f.seat, 'push', '--quiet', 'origin', 'HEAD:refs/heads/integration'])
        const landed = git(f.remote, ['log', '-1', '--format=%s', 'refs/heads/integration'])
        return { made, landed }
    }
    // A rule added to the page passes with no change to the hook: the ids are the page's, not a list
    // kept beside it.
    const addedRule = attempt('rule-added', 'Owner-Rule-Change: example-new-rule', pageOf(['example-new-rule']))
    check(
        'a rule the page registers passes, without the hook being changed',
        !`${addedRule.made.out}`.includes('the registry does not list it') &&
            !`${addedRule.made.out}`.includes("changes the owner's rules"),
        `${addedRule.made.out}\nremote integration tip: ${addedRule.landed}`,
    )
    const removedRule = attempt('rule-removed', 'Owner-Rule-Change: example-new-rule', page)
    check(
        'the same id is refused once the page stops registering it',
        removedRule.made.status !== 0 &&
            removedRule.made.out.includes('the registry does not list it') &&
            removedRule.landed === 'base',
        `${removedRule.made.out}\nremote integration tip: ${removedRule.landed}`,
    )
    const dispatch = attempt('rule-dispatch', 'Owner-Rule-Change: D-1202-589')
    check(
        'a dispatch number is not a rule id, and the push is refused',
        dispatch.made.status !== 0 && dispatch.made.out.includes('a dispatch number is not a rule id') && dispatch.landed === 'base',
        `${dispatch.made.out}\nremote integration tip: ${dispatch.landed}`,
    )
    const unlisted = attempt('rule-unlisted', 'Owner-Rule-Change: not-a-rule')
    check(
        'a word the registry does not list is refused, and the ids are listed back',
        unlisted.made.status !== 0 &&
            unlisted.made.out.includes('the registry does not list it') &&
            unlisted.made.out.includes('promotion-reads-release') &&
            unlisted.landed === 'base',
        `${unlisted.made.out}\nremote integration tip: ${unlisted.landed}`,
    )
    const listed = attempt('rule-listed', 'Owner-Rule-Change: promotion-reads-release')
    // The fixture tree is not this repository: the gates behind this one (the work panel reads
    // `scripts/work.mjs`) refuse it for their own reasons. What is asserted is the owner-rules gate's
    // answer, which is the one this check owns.
    const listedBlocked =
        listed.made.out.includes("changes the owner's rules") ||
        listed.made.out.includes('Owner-Rule-Change') ||
        listed.made.out.includes('the registry does not list it')
    check(
        'an id the registry lists is not refused by the owner-rules gate',
        !listedBlocked,
        `${listed.made.out}\nremote integration tip: ${listed.landed}`,
    )
    const silent = attempt('rule-silent', 'no marker here')
    check(
        'a change with no marker at all is refused and the ids are listed back',
        silent.made.status !== 0 && silent.made.out.includes('without naming the rule it changes') && silent.made.out.includes('lane-reads-own-tip'),
        `${silent.made.out}\nremote integration tip: ${silent.landed}`,
    )
    // What the rules say is the page and the test's assertions. A commit that only changes where the
    // rules test takes a helper from is not asked to name a rule; one that also changes a line beside
    // the import is.
    const testEdit = (tag, edited) => {
        const f = fixture(tag)
        const file = (dir) => path.join(dir, 'test', 'tools', 'owner-rules.test.mjs')
        fs.mkdirSync(path.dirname(file(f.seed)), { recursive: true })
        fs.writeFileSync(file(f.seed), "import { spawnSync } from 'node:child_process'\n\ncheck('a rule', true)\n")
        git(f.seed, ['add', '-A'])
        git(f.seed, ['commit', '--quiet', '-m', 'the rules test is already there'])
        git(f.seed, ['push', '--quiet', 'origin', 'integration'])
        git(f.seat, ['fetch', '--quiet', 'origin', '+refs/heads/*:refs/remotes/origin/*'])
        git(f.seat, ['checkout', '--quiet', '-B', 'integration', 'origin/integration'])
        git(f.seat, ['checkout', '--quiet', '-b', 'lane/helper'])
        fs.writeFileSync(file(f.seat), edited)
        git(f.seat, ['add', '-A'])
        git(f.seat, ['commit', '--quiet', '-m', 'the rules test takes its helper from elsewhere'])
        git(f.seat, ['checkout', '--quiet', 'integration'])
        git(f.seat, ['merge', '--quiet', '--no-ff', '-m', 'Merge the helper change\n\nLane-Reading: docs-only', 'lane/helper'])
        return run('git', ['-C', f.seat, 'push', '--quiet', 'origin', 'HEAD:refs/heads/integration'])
    }
    const importOnly = testEdit('rule-import-only', "import { spawnSync } from '../../scripts/lib/child-process.mjs'\n\ncheck('a rule', true)\n")
    check(
        'a commit that changes only an import line of the rules test is not asked to name a rule',
        !importOnly.out.includes("changes the owner's rules") && !importOnly.out.includes('Owner-Rule-Change'),
        importOnly.out,
    )
    const importAndRule = testEdit('rule-import-and-line', "import { spawnSync } from '../../scripts/lib/child-process.mjs'\n\ncheck('a rule', false)\n")
    check(
        'a commit that changes an import and a line beside it is still asked to name the rule',
        importAndRule.status !== 0 && importAndRule.out.includes('without naming the rule it changes'),
        importAndRule.out,
    )
}

// --- 7. no force push: integration only moves forward -----------------------------
{
    const f = fixture('no-force')
    // The remote moves on without the seat: the seed adds a commit the seat never had, so the seat's
    // integration and the remote's have parted. The seat's own arrival is a merge with a docs-only
    // reading, so the gates before this one have nothing to say about it and the force push is the
    // only thing left to refuse.
    fs.writeFileSync(path.join(f.seed, 'later.txt'), 'later\n')
    git(f.seed, ['add', '-A'])
    git(f.seed, ['commit', '--quiet', '-m', 'integration moves on'])
    git(f.seed, ['push', '--quiet', 'origin', 'integration'])
    git(f.seat, ['fetch', '--quiet', 'origin'])
    git(f.seat, ['checkout', '--quiet', '-b', 'lane/more'])
    fs.writeFileSync(path.join(f.seat, 'more.txt'), 'more\n')
    git(f.seat, ['add', '-A'])
    git(f.seat, ['commit', '--quiet', '-m', 'adds more'])
    git(f.seat, ['checkout', '--quiet', 'integration'])
    git(f.seat, ['merge', '--quiet', '--no-ff', '-m', 'Merge the lane that adds more\n\nLane-Reading: docs-only', 'lane/more'])
    const forced = run('git', ['-C', f.seat, 'push', '--quiet', '--force', 'origin', 'HEAD:refs/heads/integration'])
    const landed = git(f.remote, ['log', '-1', '--format=%s', 'refs/heads/integration'])
    check(
        'a force push to integration is refused, and the remote keeps its tip',
        forced.status !== 0 &&
            forced.out.includes('this is no-force-push') &&
            forced.out.includes('only moves forward') &&
            landed === 'integration moves on',
        `${forced.out}\nremote integration tip: ${landed}`,
    )
    // The same rule covers every line work is handed over on: `dm/x` and `refs/heads/fsh-dev` are
    // protected wherever they appear.
    for (const ref of ['refs/heads/dm/x', 'refs/heads/fsh-dev']) {
        git(f.seed, ['push', '--quiet', 'origin', `integration:${ref}`])
        const pushed = run('git', ['-C', f.seat, 'push', '--quiet', '--force', 'origin', `HEAD:${ref}`])
        const kept = git(f.remote, ['log', '-1', '--format=%s', ref])
        check(
            `a force push to ${ref} is refused`,
            pushed.status !== 0 && pushed.out.includes('this is no-force-push') && kept === 'integration moves on',
            `${pushed.out}\n${ref} tip: ${kept}`,
        )
    }
}

fs.rmSync(root, { recursive: true, force: true })
console.log(`owner-rules: ${checks} checks, ${failed} failed`)
process.exit(failed === 0 ? 0 : 1)