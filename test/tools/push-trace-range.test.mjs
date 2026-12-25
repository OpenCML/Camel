// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the push hook says about the process traces a push adds, run as git runs it: the real
 * `.husky/pre-push`, `scripts/hooks/pre-push` and `scripts/check-process-traces.mjs`, copied into a
 * throwaway repository, started by `sh -e` with the refs on stdin.
 *
 * The project's remote is recognised by its URL, so a push to the URL itself and a push under any
 * remote name are judged the same way. A push is judged on the lines it adds: a trace the tree
 * already held does not refuse it, a trace it writes does -- a date of any year, and a bare hash
 * that names a commit of the repository. Hex that names no commit and a constant written in code
 * are not traces. A push that only deletes a ref sends no commit and runs no checker.
 *
 * What a push adds is the commits no remote holds, not the commits the target ref did not have: a
 * release merge fast-forwards a branch over a line of work that is already published under another
 * name, and read from the tip that branch held, every one of those commits looks written again.
 * That push is judged on nothing and says so; a commit written on top of published history is still
 * judged, and still refused when it carries a trace. Each such commit is read against its own first
 * parent, and the value the remote reported for the pushed ref counts as published even when the
 * local remote-tracking ref is older.
 */
import './git-env.mjs';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { copyWithImports } from './fixture-modules.mjs'

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const project = 'git@github.com:OpenCML/Camel.git'
const elsewhere = 'ssh://build.example.invalid/srv/camel.git'
const zeros = '0'.repeat(40)

function gitShell() {
    const execPath = execFileSync('git', ['--exec-path'], { encoding: 'utf8' }).trim()
    const gitRoot = path.dirname(path.dirname(path.dirname(execPath)))
    const sh = [
        path.join(gitRoot, 'usr', 'bin', 'sh.exe'),
        path.join(gitRoot, 'bin', 'sh.exe'),
        path.join(gitRoot, 'usr', 'bin', 'sh'),
        path.join(gitRoot, 'bin', 'sh'),
    ].find((one) => fs.existsSync(one))
    if (!sh) throw new Error(`no sh beside git (${execPath})`)
    return { sh, gitRoot }
}

const shell = gitShell()
const env = { ...process.env }
for (const key of Object.keys(env)) if (key.toUpperCase() === 'PATH') delete env[key]
env.PATH = [
    path.dirname(process.execPath),
    path.join(shell.gitRoot, 'usr', 'bin'),
    path.join(shell.gitRoot, 'mingw64', 'bin'),
    process.env.PATH ?? process.env.Path ?? '',
]
    .filter(Boolean)
    .join(path.delimiter)

function put(dir, rel, text) {
    const full = path.join(dir, rel)
    fs.mkdirSync(path.dirname(full), { recursive: true })
    fs.writeFileSync(full, text)
}

function git(dir, ...args) {
    return execFileSync('git', ['-C', dir, '-c', 'core.autocrlf=false', '-c', 'user.email=t@example.invalid', '-c', 'user.name=t', ...args], {
        encoding: 'utf8',
    }).trim()
}

/**
 * A short prefix of `sha`, grown until it holds a letter. The checker reads a token as a hash only
 * when it holds one -- a plain number is not a hash, which keeps a comment's numbers out of its hits
 * -- and the first nine digits of a commit are all digits about once in 264 (`scripts/
 * check-process-traces.mjs`, the comment above `hashToken`). A prefix stays a prefix: the checker
 * resolves it against the commits of the fixture repository.
 */
function hashPrefix(sha) {
    let n = 9
    while (n < sha.length && !/[a-f]/.test(sha.slice(0, n))) n += 1
    return sha.slice(0, n)
}

/**
 * The same-tree scripts the hook starts, read out of the hook's own text instead of written down
 * here a second time: a checker the hook gains arrives in the fixture with it. A fixture with its own
 * list goes quietly blind at the first script the hook runs and the list lacks -- the chain stops
 * there, every push is refused for a reason that is not the rule under test, and the refusal reads
 * like the rule working.
 *
 * Only the scripts the hook starts with `node` are taken: a script named in a message the hook prints
 * is not one it runs.
 */
function hookChainScripts(hookRoot) {
    const found = new Set()
    for (const one of ['.husky/pre-push', 'scripts/hooks/pre-push']) {
        const text = fs.readFileSync(path.join(hookRoot, one), 'utf8')
        for (const match of text.matchAll(/node\s+"\$[A-Za-z_][A-Za-z0-9_]*\/(scripts\/[A-Za-z0-9_./-]+\.mjs)"/g)) {
            found.add(match[1])
        }
    }
    return [...found].sort()
}

/** A repository holding the real hook files and one commit; returns the directory and that commit. */
function fixture(baseSource) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'push-trace-range-'))
    git(dir, 'init', '--quiet', '--initial-branch=main')
    // The hook and every script it runs, with every module they import: the fixture must run the
    // shipped chain, not stop at its first missing script. The move map is the one data file the
    // chain reads (`check-moved-entries.mjs`'s own default path, read out of the pushed commit), so
    // the fixture commits it as well: without it the checker prints a usage line into the hook's output.
    copyWithImports(root, dir, [
        '.husky/pre-push',
        'scripts/hooks/pre-push',
        'test/selection/moved-entries.json',
        ...hookChainScripts(root),
        // Started by `check-process-traces-commits.mjs` as a child, so neither the hook's text nor an
        // import names it.
        'scripts/check-process-traces.mjs',
    ])
    put(dir, 'src/a.c', baseSource)
    git(dir, 'add', '-A')
    git(dir, 'commit', '--quiet', '-m', 'base')
    return { dir, base: git(dir, 'rev-parse', 'HEAD') }
}

/** Commits `source` as `a.c` and runs the hook for the push base -> that commit. */
function push(fx, source, remote, url, line = null) {
    put(fx.dir, 'src/a.c', source)
    git(fx.dir, 'add', '-A')
    git(fx.dir, 'commit', '--quiet', '-m', 'change')
    const head = git(fx.dir, 'rev-parse', 'HEAD')
    const refs = line ?? `refs/heads/x ${head} refs/heads/x ${fx.base}`
    const run = spawnSync(shell.sh, ['-e', '.husky/pre-push', remote, url], {
        cwd: fx.dir,
        env,
        input: `${refs}\n`,
        encoding: 'utf8',
        timeout: 60000,
    })
    return { status: run.status, text: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

/** Renames `a.c` to `b.c`, appending `extra` when it is given, and runs the hook for that push. */
function pushMove(fx, extra = null) {
    git(fx.dir, 'mv', 'src/a.c', 'src/b.c')
    if (extra !== null) fs.appendFileSync(path.join(fx.dir, 'src/b.c'), extra)
    git(fx.dir, 'add', '-A')
    git(fx.dir, 'commit', '--quiet', '-m', 'move')
    const head = git(fx.dir, 'rev-parse', 'HEAD')
    const run = spawnSync(shell.sh, ['-e', '.husky/pre-push', 'gh', project], {
        cwd: fx.dir,
        env,
        input: `refs/heads/x ${head} refs/heads/x ${fx.base}\n`,
        encoding: 'utf8',
        timeout: 60000,
    })
    return { status: run.status, text: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

/**
 * Publishes the fixture's current tip to a bare repository under the remote name `gh`, so its
 * commits are reachable from a remote-tracking ref. The hook recognises the project's remote by the
 * URL git hands it, so the fixture pushes to a local path while the refs line names that URL.
 */
function publish(fx) {
    const bare = fs.mkdtempSync(path.join(os.tmpdir(), 'push-trace-remote-'))
    git(bare, 'init', '--quiet', '--bare')
    git(fx.dir, 'remote', 'add', 'gh', bare)
    // A new ref is read from where it left the published trunk, so the fixture publishes one.
    git(fx.dir, 'push', '--quiet', 'gh', 'HEAD:refs/heads/x', 'HEAD:refs/heads/integration')
    return bare
}

/** Runs the hook for a refs line written here, without making a commit. */
function hook(fx, refs) {
    const run = spawnSync(shell.sh, ['-e', '.husky/pre-push', 'gh', project], {
        cwd: fx.dir,
        env,
        input: `${refs}\n`,
        encoding: 'utf8',
        timeout: 60000,
    })
    return { status: run.status, text: `${run.stdout ?? ''}${run.stderr ?? ''}` }
}

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    process.stdout.write(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}\n`)
}

// The fixture's files carry the two-line header the hook's header check wants: the chain runs past
// the trace rule to the next check, and a push refused by a check the test is not about says nothing
// about the rule it is about. The header is the same in base and in the change, so it is never among
// the lines a push adds.
const header = `// Copyright (c) the OpenCML Organization\n// SPDX-License-Identifier: MIT\n\n`
const cleanBase = `${header}int main(void) { return 0; }\n`
// The fixtures' comments are built here and not written out, so that this file's own text carries no
// comment marker or date inside a string for the checker to read as a trace.
const note = (text) => `${'/'}${'/'} ${text}\n`
const stamp = (year) => `${year}-03-04`
const dir = []
function run(name, base, source, remote, url, expected, line = null, extra = () => true) {
    const fx = fixture(base)
    dir.push(fx.dir)
    const got = push(fx, typeof source === 'function' ? source(fx) : source, remote, url, line)
    check(name, got.status === expected && extra(got.text), `exit ${got.status}, expected ${expected}: ${got.text.trim().slice(0, 2000)}`)
}

try {
    const dated = `${cleanBase}${note(`Measured on ${stamp(2027)} on the loaded host.`)}`
    run('a push by URL to the project remote that adds a dated comment is refused', cleanBase, dated, project, project, 1, null, (t) => /2027-03-04/.test(t))
    run('the same push under a remote named gh is refused', cleanBase, dated, 'gh', project, 1)
    run('the same push under origin is refused', cleanBase, dated, 'origin', project, 1)
    run('a date of any year is a trace (2031)', cleanBase, `${cleanBase}${note(`Held on ${stamp(2031)}.`)}`, 'gh', project, 1)
    run('the same comment pushed to another host is not read', cleanBase, dated, 'host', elsewhere, 0)
    run(
        'a trace the tree already held does not refuse a push that adds a clean line',
        `${cleanBase}${note(`Measured on ${stamp(2026)} on the loaded host.`)}`,
        `${cleanBase}${note(`Measured on ${stamp(2026)} on the loaded host.`)}int other(void) { return 1; }\n`,
        'gh',
        project,
        0,
    )
    run(
        'a bare hash of a commit in a comment is a trace',
        cleanBase,
        (fx) => `${cleanBase}${note(`Written after ${hashPrefix(fx.base)} went in.`)}`,
        'gh',
        project,
        1,
        null,
        (t) => t.includes('Written after'),
    )
    run(
        'a hex constant in code and hex that names no commit are not',
        cleanBase,
        `${cleanBase}unsigned mask = 0x1a2b3c4d5e6f;\nunsigned wide = 0xdeadbeef1234;\n${note('the mask is 1a2b3c4d5e')}`,
        'gh',
        project,
        0,
    )
    run(
        'a push that only deletes a ref runs no checker',
        `${cleanBase}${note(`Measured on ${stamp(2026)} on the loaded host.`)}`,
        cleanBase,
        'gh',
        project,
        0,
        `(delete) ${zeros} refs/heads/x ${zeros}`,
        (t) => !/trace\(s\) in the lines|process traces/.test(t),
    )

    // What a push adds is measured against every remote-tracking ref, not against the tip the target
    // ref held: a branch fast-forwarded over published history adds no line of its own, and a commit
    // written on top of that history is still judged on the lines it writes.
    {
        const fx = fixture(cleanBase)
        dir.push(fx.dir)
        dir.push(publish(fx))
        const overPublished = hook(fx, `refs/heads/release ${fx.base} refs/heads/release ${zeros}`)
        check(
            'a fast-forward over published commits is not read as new lines',
            overPublished.status === 0 && /nothing judged/.test(overPublished.text) && !/trace\(s\) in the lines/.test(overPublished.text),
            `exit ${overPublished.status}: ${overPublished.text.trim().slice(0, 2000)}`,
        )
        const sameCommit = hook(fx, `refs/heads/x ${fx.base} refs/heads/x ${fx.base}`)
        check(
            'a ref updated to the commit the remote already holds has nothing to read',
            sameCommit.status === 0 && /nothing judged/.test(sameCommit.text),
            `exit ${sameCommit.status}: ${sameCommit.text.trim().slice(0, 2000)}`,
        )
    }
    {
        const fx = fixture(cleanBase)
        dir.push(fx.dir)
        dir.push(publish(fx))
        put(fx.dir, 'src/a.c', `${cleanBase}int other(void) { return 1; }\n`)
        git(fx.dir, 'add', '-A')
        git(fx.dir, 'commit', '--quiet', '-m', 'change')
        const clean = git(fx.dir, 'rev-parse', 'HEAD')
        const readClean = hook(fx, `refs/heads/x ${clean} refs/heads/x ${fx.base}`)
        check(
            'a commit on top of published history is judged, and passes when it is clean',
            readClean.status === 0 && /\b1 read\b/.test(readClean.text) && !/nothing judged/.test(readClean.text),
            `exit ${readClean.status}: ${readClean.text.trim().slice(0, 2000)}`,
        )
        put(fx.dir, 'src/a.c', `${cleanBase}${note(`Held on ${stamp(2026)}.`)}int third(void) { return 2; }\n`)
        git(fx.dir, 'add', '-A')
        git(fx.dir, 'commit', '--quiet', '-m', 'change')
        const traced = git(fx.dir, 'rev-parse', 'HEAD')
        const readTraced = hook(fx, `refs/heads/x ${traced} refs/heads/x ${clean}`)
        check(
            'a trace written on top of published history is still refused',
            readTraced.status === 1 && /\b1 read\b/.test(readTraced.text) && /Held on/.test(readTraced.text),
            `exit ${readTraced.status}: ${readTraced.text.trim().slice(0, 2000)}`,
        )
    }
    // A move writes no line. Read with rename detection a file that only changed path adds nothing;
    // read without it every line of the file counts as written again, and a comment the file has
    // carried since before refuses a push that touched none of it.
    {
        const carried = `${header}${note(`Held on ${stamp(2026)}.`)}int main(void) { return 0; }\n`
        const fx = fixture(carried)
        dir.push(fx.dir)
        git(fx.dir, 'mv', 'src/a.c', 'src/moved.c')
        git(fx.dir, 'commit', '--quiet', '-m', 'the file changed path and nothing else')
        const head = git(fx.dir, 'rev-parse', 'HEAD')
        const moved = hook(fx, `refs/heads/x ${head} refs/heads/x ${fx.base}`)
        check(
            'a file that only changed path writes no line, and the comment it carries does not refuse the push',
            moved.status === 0 && !/Held on/.test(moved.text),
            `exit ${moved.status}: ${moved.text.trim().slice(0, 2000)}`,
        )
        // The same move with one line edited: the reading is the line that changed, and the comment
        // the file carried is not one of them.
        put(fx.dir, 'src/moved.c', `${header}${note(`Held on ${stamp(2026)}.`)}int main(void) { return 1; }\n`)
        git(fx.dir, 'add', '-A')
        git(fx.dir, 'commit', '--quiet', '-m', 'the file changed path and one line')
        const edited = git(fx.dir, 'rev-parse', 'HEAD')
        const readEdit = hook(fx, `refs/heads/x ${edited} refs/heads/x ${head}`)
        check(
            'a move that also edits one line is read on that line, not on the whole file',
            readEdit.status === 0 && !/Held on/.test(readEdit.text),
            `exit ${readEdit.status}: ${readEdit.text.trim().slice(0, 2000)}`,
        )
        // And a move that also writes a trace still refuses, naming the path it landed at.
        const fx2 = fixture(cleanBase)
        dir.push(fx2.dir)
        git(fx2.dir, 'mv', 'src/a.c', 'src/moved.c')
        put(fx2.dir, 'src/moved.c', `${cleanBase}${note(`Held on ${stamp(2027)}.`)}`)
        git(fx2.dir, 'add', '-A')
        git(fx2.dir, 'commit', '--quiet', '-m', 'the file changed path and wrote a line')
        const written = git(fx2.dir, 'rev-parse', 'HEAD')
        const readWritten = hook(fx2, `refs/heads/x ${written} refs/heads/x ${fx2.base}`)
        check(
            'a move that also writes a trace is still refused, and names the path it landed at',
            readWritten.status === 1 && /Held on/.test(readWritten.text) && /src\/moved\.c/.test(readWritten.text),
            `exit ${readWritten.status}: ${readWritten.text.trim().slice(0, 2000)}`,
        )
    }
    // A branch based before a published commit that carries a trace, and that merged that commit in:
    // the fresh commits stand on two boundaries, and a diff from either one reads the other side as
    // written again. Each commit is read against its own first parent.
    {
        const stage = (extra) => {
            const fx = fixture(cleanBase)
            dir.push(fx.dir)
            dir.push(publish(fx))
            git(fx.dir, 'checkout', '--quiet', '-b', 'lane')
            put(fx.dir, 'src/b.c', `${cleanBase}${extra}`)
            git(fx.dir, 'add', '-A')
            git(fx.dir, 'commit', '--quiet', '-m', 'lane change')
            git(fx.dir, 'checkout', '--quiet', 'main')
            put(fx.dir, 'src/a.c', `${cleanBase}${note(`Held on ${stamp(2026)}.`)}`)
            git(fx.dir, 'add', '-A')
            git(fx.dir, 'commit', '--quiet', '-m', 'published change with a trace')
            const published = git(fx.dir, 'rev-parse', 'HEAD')
            git(fx.dir, 'push', '--quiet', 'gh', 'HEAD:refs/heads/x', 'HEAD:refs/heads/integration')
            git(fx.dir, 'checkout', '--quiet', 'lane')
            git(fx.dir, 'merge', '--quiet', '--no-ff', '--no-edit', 'main')
            return { fx, published, tip: git(fx.dir, 'rev-parse', 'HEAD') }
        }
        const clean = stage('int other(void) { return 1; }\n')
        const readClean = hook(clean.fx, `refs/heads/lane ${clean.tip} refs/heads/lane ${zeros}`)
        check(
            'a branch based before a published commit with a trace, and merged with it, is not refused for that commit',
            readClean.status === 0 && !/Held on/.test(readClean.text),
            `exit ${readClean.status}: ${readClean.text.trim().slice(0, 2000)}`,
        )
        const own = stage(note(`Own note from ${stamp(2027)}.`))
        const readOwn = hook(own.fx, `refs/heads/lane ${own.tip} refs/heads/lane ${zeros}`)
        check(
            'the same branch carrying a trace of its own is refused for that line only',
            readOwn.status === 1 && /Own note from/.test(readOwn.text) && !/Held on/.test(readOwn.text),
            `exit ${readOwn.status}: ${readOwn.text.trim().slice(0, 2000)}`,
        )
        // The remote-tracking ref is older than the remote: it still names the base, while the push
        // line carries the value the remote holds now.
        git(clean.fx.dir, 'update-ref', 'refs/remotes/gh/x', git(clean.fx.dir, 'rev-parse', 'main~1'))
        const stale = hook(clean.fx, `refs/heads/lane ${clean.tip} refs/heads/x ${clean.published}`)
        check(
            'a stale remote-tracking ref does not make the published commit count as written by the push',
            stale.status === 0 && !/Held on/.test(stale.text),
            `exit ${stale.status}: ${stale.text.trim().slice(0, 2000)}`,
        )
    }
    // What every pass above rests on, checked the other way round: take one script the hook runs out
    // of the fixture and a push that should pass must be refused for that missing script, not for a
    // trace. A fixture that is not running the chain cannot show what the chain says.
    {
        const fx = fixture(cleanBase)
        dir.push(fx.dir)
        fs.rmSync(path.join(fx.dir, 'scripts', 'check-process-traces.mjs'))
        const got = push(fx, `${cleanBase}int other(void) { return 1; }\n`, 'gh', project)
        check(
            'a fixture missing a script the hook runs is refused for that, so a pass above is the chain and not a gap',
            got.status === 1 && /check-process-traces/.test(got.text) && !/trace\(s\) in the lines/.test(got.text),
            `exit ${got.status}: ${got.text.trim().slice(0, 2000)}`,
        )
    }
    // A move writes no line. Read with rename detection on, a file that only changed directory is
    // collapsed to `similarity index 100%` with no hunk, so a comment it already held is not read as
    // a line this push wrote; a move that also edits a line is read on that one line, and the verdict
    // names the file and the line it landed on. The header rule reads the same range with
    // `--no-renames` and still sees the new path as added, which is the other half of the rule.
    {
        const fx = fixture(`${cleanBase}${note('The encoder used to be a red here.')}`)
        dir.push(fx.dir)
        const moved = pushMove(fx)
        check(
            'a file moved without changing a line is not refused for the comments it already held',
            moved.status === 0 && /\b0 trace\(s\) in the lines/.test(moved.text),
            `the move was read as new lines: ${moved.text.trim().slice(0, 400)}`,
        )
    }
    {
        const fx = fixture(`${cleanBase}${note('The encoder used to be a red here.')}`)
        dir.push(fx.dir)
        const movedEdited = pushMove(fx, note('This used to be a bug here.'))
        check(
            'a move that also writes a traced line is refused on that line, naming the file and the line',
            /\b1 trace\(s\) in the lines/.test(movedEdited.text) &&
                /src[\\/]b\.c:\d+:/.test(movedEdited.text) &&
                /used to be a bug here/.test(movedEdited.text),
            `exit ${movedEdited.status}: ${movedEdited.text.trim().slice(0, 400)}`,
        )
    }
} finally {
    for (const one of dir) fs.rmSync(one, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 })
}

process.stdout.write(`push-trace-range: ${checks} checks, ${failed} failed\n`)
process.exit(failed ? 1 : 0)
