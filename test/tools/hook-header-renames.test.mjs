// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The push hook's header rule and the file a rename hides: a file moved into a member directory from
 * a path the rules do not read is a file the push adds, and it must be judged.
 *
 * `check_new_file_headers` in `scripts/hooks/pre-push` asks `scripts/headers.mjs` about the paths a
 * push adds -- `git diff --name-only --diff-filter=A`. A rename is not an `A`: git reports the move
 * as one `R` row, the added path is never in the list, and a headerless file moved into `scripts/`
 * is published with the check green. That is the hole this file closes and holds closed.
 *
 * Three pushes, one fixture:
 *
 *   a branch that adds a headerless `scripts/` file            -> refused, the file named
 *   a headerless file the base holds outside the member        -> refused, the moved path named
 *     paths, and the push moves it into `scripts/` -- one `R`
 *     row, which the flag turns into a delete and an add
 *   a file that already carries the header, moved the same     -> allowed: the flag must not turn
 *     way                                                         a legitimate move into a refusal
 *
 * The seed uses `--no-verify` because that is how such a file exists at all in a branch that is
 * pushed: the commit that added it was made before the rule or with the hook out of the way, and
 * what this file measures is the *push* that carries the move.
 *
 * The fixture is a repository, a bare remote whose path reads as the project's remote, and the
 * tree's own `scripts/` (so `headers.mjs`, the checker and the other checkers are the tree's, not
 * copies), plus `test/tools/` for the module `headers.mjs` imports. Nothing is pushed to anything
 * but the fixture's own bare repository.
 *
 * Exit: 0 when every check holds, 1 when one does not, 2 when the fixture could not be built.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const treeRoot = path.resolve(here, '..', '..');
const header = '// Copyright (c) the OpenCML Organization\n// SPDX-License-Identifier: MIT\n\n';
const zeros = '0'.repeat(40);

function gitShell() {
    let execPath = '';
    try {
        execPath = execFileSync('git', ['--exec-path'], { encoding: 'utf8' }).trim();
    } catch (error) {
        return { reason: `git could not be asked for its exec path: ${error.message}` };
    }
    const root = path.dirname(path.dirname(path.dirname(execPath)));
    const sh = [
        path.join(root, 'usr', 'bin', 'sh.exe'),
        path.join(root, 'bin', 'sh.exe'),
        path.join(root, 'usr', 'bin', 'sh'),
        path.join(root, 'bin', 'sh'),
    ].find((one) => fs.existsSync(one));
    if (!sh) return { reason: `no sh beside git (${root})` };
    return { sh, root };
}

// The environment git gives a hook: node first (so the hook's `node` is this interpreter), git's own
// usr/bin for `cat`, `tr` and `sed`, then the machine's PATH.
function hookEnv(root) {
    const env = { ...process.env };
    for (const key of Object.keys(env)) {
        if (key.toUpperCase() === 'PATH') delete env[key];
    }
    const dirs = [path.dirname(process.execPath)];
    for (const one of [path.join(root, 'usr', 'bin'), path.join(root, 'mingw64', 'bin')]) {
        if (fs.existsSync(one)) dirs.push(one);
    }
    dirs.push(process.env.PATH ?? process.env.Path ?? '');
    env.PATH = dirs.filter(Boolean).join(path.delimiter);
    return env;
}

function write(dir, rel, text) {
    const full = path.join(dir, rel);
    fs.mkdirSync(path.dirname(full), { recursive: true });
    fs.writeFileSync(full, text, 'utf8');
    return full;
}

const shell = gitShell();
if (shell.reason) {
    console.log(`hook-header-renames: not read -- ${shell.reason}`);
    console.log('hook-header-renames: 0 checks, 0 failed');
    process.exit(2);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'hook-headers-'));
const remote = path.join(root, 'github.com', 'OpenCML', 'Camel.git');
const dir = path.join(root, 'work');

function inDir(...args) {
    return execFileSync('git', ['-C', dir, '-c', 'user.email=t@example.invalid', '-c', 'user.name=t', ...args], {
        encoding: 'utf8',
        env: hookEnv(shell.root),
    });
}

// The hook, started the way the dispatcher starts it: `sh -e`, the remote's arguments, the refs on
// stdin. The push is not made -- what the rule answers is a function of the range, and the range is
// what git would hand it. The remote's name is the fixture's own path, which carries the project's
// name, so the hook's project-remote test answers the way it does for a real push.
function push(ref) {
    const sha = inDir('rev-parse', ref).trim();
    const refLine = `${ref} ${sha} ${ref} ${zeros}\n`;
    try {
        const out = execFileSync(shell.sh, ['-e', '.husky/pre-push', 'origin', remote], {
            cwd: dir,
            env: hookEnv(shell.root),
            input: refLine,
            encoding: 'utf8',
        });
        return { status: 0, output: out };
    } catch (error) {
        return {
            status: typeof error.status === 'number' ? error.status : -1,
            output: `${error.stdout ?? ''}${error.stderr ?? ''}`,
        };
    }
}

let added;
let moved;
let clean;

try {
    fs.mkdirSync(remote, { recursive: true });
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
    fs.mkdirSync(dir, { recursive: true });
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', dir]);
    // The project's remote, spelled as a path: `is_project_remote` matches the URL git hands the
    // hook, and this one carries the project's name, so the hook's checks run for real.
    inDir('remote', 'add', 'origin', remote);
    // git runs the hook the tree ships, as husky's `core.hooksPath` makes it.
    inDir('config', 'core.autocrlf', 'false');
    inDir('config', 'commit.gpgsign', 'false');
    write(dir, '.husky/pre-push', fs.readFileSync(path.join(treeRoot, '.husky', 'pre-push'), 'utf8'));
    // The tree's own `scripts/`, so the source that holds the rules and the header tool it calls are
    // the tree's files and not a copy this test wrote.
    fs.cpSync(path.join(treeRoot, 'scripts'), path.join(dir, 'scripts'), { recursive: true });
    // The published ledger names commits of the real history, and the trace check refuses an entry it
    // cannot resolve to a commit of the repository it is read in: a throwaway repository holds none of
    // them. This file measures the header rule, so the ledger is not carried -- a missing one is read
    // as nothing published, which is what a fixture with its own history has.
    fs.rmSync(path.join(dir, 'scripts', 'process-traces-published.txt'), { force: true });
    // `headers.mjs` imports `../test/tools/runner-output.mjs`.
    fs.cpSync(path.join(treeRoot, 'test', 'tools'), path.join(dir, 'test', 'tools'), { recursive: true });
    // The map the moved-entry check reads; a missing map is that check's refusal, not the header
    // rule's, and this file measures the header rule.
    fs.cpSync(path.join(treeRoot, 'test', 'selection'), path.join(dir, 'test', 'selection'), { recursive: true });
    // The checks this fixture cannot satisfy are answered by the tree's own relaxed switch.
    write(dir, 'scripts/hooks/relaxed', 'work-panel\njs-syntax\n');
    write(dir, 'src/base.c', `${header}// The program reads nothing and answers zero.\nint main(void) { return 0; }\n`);
    // The base tree holds the two files the moves start from, one headerless and one with its header.
    // They are seeded with `--no-verify` because a headerless file exists in a published tree for one
    // of two reasons -- the rule came later, or the commit that wrote it was made with the hook out
    // of the way -- and what this file measures is the push that carries the move, not the seed.
    write(dir, 'internal/work/release/parser-moved.mjs', 'export const answer = 1\n');
    write(dir, 'internal/work/release/parser-clean.mjs', `${header}export const answer = 2\n`);
    inDir('add', '-A');
    inDir('commit', '--quiet', '--no-verify', '-m', 'the tree the pushes are based on');
    // The published line the hook reads a new ref against, without a push: the fixture's remote is
    // never contacted.
    inDir('update-ref', 'refs/remotes/origin/integration', inDir('rev-parse', 'HEAD').trim());

    // --- 1. a headerless file added to a member directory -----------------------------------------
    inDir('checkout', '--quiet', '-B', 'branch/added', 'integration');
    write(dir, 'scripts/parser-headerless.mjs', 'export const answer = 0\n');
    inDir('add', '--', 'scripts/parser-headerless.mjs');
    inDir('commit', '--quiet', '-m', 'a script with no header');
    added = push('refs/heads/branch/added');

    // --- 2. a file the base already holds outside the member paths, moved into `scripts/` ----------
    // The push is a rename and nothing else: `git diff base..tip` reports one `R` row, and without
    // `--no-renames` the added path is in no list the rule is asked about.
    inDir('checkout', '--quiet', '-B', 'branch/moved', 'integration');
    inDir('mv', 'internal/work/release/parser-moved.mjs', 'scripts/parser-moved.mjs');
    inDir('commit', '--quiet', '-m', 'the file moved into scripts', '--no-verify');
    moved = push('refs/heads/branch/moved');

    // --- 3. the flag must not turn a legitimate move into a refusal --------------------------------
    inDir('checkout', '--quiet', '-B', 'branch/moved-clean', 'integration');
    inDir('mv', 'internal/work/release/parser-clean.mjs', 'scripts/parser-clean.mjs');
    inDir('commit', '--quiet', '-m', 'the file with its header, moved into scripts', '--no-verify');
    clean = push('refs/heads/branch/moved-clean');
} finally {
    try {
        fs.rmSync(root, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 });
    } catch (error) {
        // A leftover fixture in the temp directory is not a reading; the checks below are.
    }
}

const results = [];
function check(name, ok, detail = '') {
    results.push(ok);
    console.log(ok ? `  PASS  ${name}` : `  FAIL  ${name}`);
    if (!ok && detail) console.log(`        ${detail}`);
}

check(
    'a headerless file added to a member directory is refused',
    added.status !== 0 && /scripts\/parser-headerless\.mjs|parser-headerless\.mjs/.test(added.output),
    `the push exited ${added.status}: ${added.output.trim().split(/\r?\n/).slice(-4).join(' / ')}`,
);
check(
    'a headerless file moved into a member directory is refused too',
    moved.status !== 0 && /scripts\/parser-moved\.mjs|parser-moved\.mjs/.test(moved.output),
    `the push exited ${moved.status}: ${moved.output.trim().split(/\r?\n/).slice(-4).join(' / ')}`,
);
check(
    'and a file that carries its header is allowed through the same kind of move',
    clean.status === 0,
    `the push exited ${clean.status}: ${clean.output.trim().split(/\r?\n/).slice(-4).join(' / ')}`,
);

const failed = results.filter((ok) => !ok).length;
console.log('');
console.log(`hook-header-renames: ${results.length} checks, ${failed} failed`);
process.exit(failed > 0 ? 1 : 0);
