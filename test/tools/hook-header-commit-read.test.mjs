// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The push hook's header rule and the tree it is not standing in: the file a push adds is read from
 * the commit that is being pushed, not from the checkout the hook happens to run in.
 *
 * `check_new_file_headers` in `scripts/hooks/pre-push` asks about the paths a push adds --
 * `git diff --name-only --diff-filter=A` over the push's own range -- and hands them to
 * `scripts/headers.mjs`. Those paths exist in the commit being pushed. They need not exist in the
 * working tree of the seat that pushes: a merge seat checks out the integration tip, pushes a batch
 * whose range adds a file the tip does not hold yet, and the working tree of that seat has no such
 * file. Reading the working tree then fails with `ENOENT`, the check exits 2, and the push is
 * refused with an answer nobody can act on -- the file is in the commit, correctly headed.
 *
 * So the hook passes the commit down (`--from <sha>`), and the checker reads every path it was given
 * out of that commit in one `git cat-file --batch`. Two states are laid out here and both are asked:
 *
 *   the file is in the commit and not on disk, with its header     -> allowed, and nothing says
 *                                                                     ENOENT
 *   the same shape, and the commit's file has no header            -> still refused, the file named:
 *                                                                     a read that succeeds is what
 *                                                                     this changes, not what is asked
 *
 * Without `--from` the checker reads the working tree, which is what `--fix` writes to; that is the
 * third check. The fourth asks the new flag for the answer it must not give: a path the commit does
 * not hold is refused, because a read that found nothing is not a file that passed.
 *
 * The fixture is a repository, a bare remote whose path reads as the project's remote, and the
 * tree's own `scripts/` and `test/tools/`, so the hook and the checker under test are the tree's
 * files and not copies. Nothing is pushed to anything but the fixture's own bare repository.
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
    console.log(`hook-header-commit-read: not read -- ${shell.reason}`);
    console.log('hook-header-commit-read: 0 checks, 0 failed');
    process.exit(2);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'hook-header-commit-'));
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

function headersCli(args, input) {
    try {
        const out = execFileSync(process.execPath, [path.join(dir, 'scripts', 'headers.mjs'), ...args], {
            cwd: dir,
            env: hookEnv(shell.root),
            input,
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

let tipped;
let tippedBad;
let fixed;
let fixedText = '';
let absent;
let baseSha;

try {
    fs.mkdirSync(remote, { recursive: true });
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
    fs.mkdirSync(dir, { recursive: true });
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', dir]);
    inDir('remote', 'add', 'origin', remote);
    inDir('config', 'core.autocrlf', 'false');
    inDir('config', 'commit.gpgsign', 'false');
    write(dir, '.husky/pre-push', fs.readFileSync(path.join(treeRoot, '.husky', 'pre-push'), 'utf8'));
    // The tree's own `scripts/`, so the hook and the header tool it calls are the tree's files.
    fs.cpSync(path.join(treeRoot, 'scripts'), path.join(dir, 'scripts'), { recursive: true });
    // The published ledger names commits of the real history, and the trace check refuses an entry it
    // cannot resolve to a commit of the repository it is read in: a throwaway repository holds none of
    // them, so the ledger is not carried.
    fs.rmSync(path.join(dir, 'scripts', 'process-traces-published.txt'), { force: true });
    // `headers.mjs` imports `../test/tools/runner-output.mjs`.
    fs.cpSync(path.join(treeRoot, 'test', 'tools'), path.join(dir, 'test', 'tools'), { recursive: true });
    // The map the moved-entry check reads; a missing map is that check's refusal, not the header
    // rule's, and this file measures the header rule.
    fs.cpSync(path.join(treeRoot, 'test', 'selection'), path.join(dir, 'test', 'selection'), { recursive: true });
    // The checks this fixture cannot satisfy are answered by the tree's own relaxed switch.
    write(dir, 'scripts/hooks/relaxed', 'work-panel\njs-syntax\n');
    write(dir, 'src/base.c', `${header}// The program reads nothing and answers zero.\nint main(void) { return 0; }\n`);
    inDir('add', '-A');
    inDir('commit', '--quiet', '--no-verify', '-m', 'the tree the pushes are based on');
    baseSha = inDir('rev-parse', 'HEAD').trim();
    inDir('update-ref', 'refs/remotes/origin/integration', baseSha);

    // --- the accident shape: the file is in the commit, and the checkout is not on it -----------
    // The branch is built and then the working tree goes back to the base, which is the state a
    // merge seat pushes from: it sits on the integration tip and pushes a batch whose range adds a
    // file that tip does not hold.
    inDir('checkout', '--quiet', '-B', 'branch/tipped', 'integration');
    write(dir, 'scripts/parser-tipped.mjs', `${header}export const answer = 3\n`);
    inDir('add', '--', 'scripts/parser-tipped.mjs');
    inDir('commit', '--quiet', '-m', 'a script with its header');
    inDir('checkout', '--quiet', 'integration');

    // The same shape, and the commit's file has no header: the read must succeed and the answer
    // must still be no.
    inDir('checkout', '--quiet', '-B', 'branch/tipped-bad', 'integration');
    write(dir, 'scripts/parser-tipped-bad.mjs', 'export const answer = 4\n');
    inDir('add', '--', 'scripts/parser-tipped-bad.mjs');
    inDir('commit', '--quiet', '-m', 'a script with no header');
    inDir('checkout', '--quiet', 'integration');

    console.log(`hook-header-commit-read: the working tree holds ${fs.existsSync(path.join(dir, 'scripts', 'parser-tipped.mjs')) ? 'the file' : 'no such file'}`);

    tipped = push('refs/heads/branch/tipped');
    tippedBad = push('refs/heads/branch/tipped-bad');

    // --- `--fix` still writes the working tree -------------------------------------------------
    write(dir, 'scripts/parser-legacy.mjs', 'export const answer = 5\n');
    fixed = headersCli(['--fix', '--paths', '-'], 'scripts/parser-legacy.mjs\n');
    fixedText = fs.readFileSync(path.join(dir, 'scripts', 'parser-legacy.mjs'), 'utf8');

    // --- a path the commit does not hold is refused, not passed --------------------------------
    absent = headersCli(['--check', '--from', baseSha, '--paths', '-'], 'scripts/parser-absent.mjs\n');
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
    'a file its commit holds and the checkout does not, headed in the commit, is allowed',
    tipped.status === 0 && !/ENOENT|no such file/i.test(tipped.output),
    `the push exited ${tipped.status}: ${tipped.output.trim().split(/\r?\n/).slice(-4).join(' / ')}`,
);
check(
    'and the same shape is still refused when the commit\'s file carries no header',
    tippedBad.status !== 0 &&
        /parser-tipped-bad\.mjs/.test(tippedBad.output) &&
        /does not carry the two-line header/.test(tippedBad.output) &&
        !/ENOENT|no such file/i.test(tippedBad.output),
    `the push exited ${tippedBad.status}: ${tippedBad.output.trim().split(/\r?\n/).slice(-4).join(' / ')}`,
);
check(
    '--fix still rewrites a file on disk, with no commit named',
    fixed.status === 0 && /fixed\s+scripts\/parser-legacy\.mjs/.test(fixed.output) && fixedText.startsWith(header),
    `--fix exited ${fixed.status}: ${fixed.output.trim().split(/\r?\n/).slice(-3).join(' / ')}`,
);
check(
    'a path the named commit does not hold is refused, not reported as passing',
    absent.status === 2 && /parser-absent\.mjs/.test(absent.output) && /does not hold/.test(absent.output),
    `--check --from exited ${absent.status}: ${absent.output.trim().split(/\r?\n/).slice(-3).join(' / ')}`,
);

const failed = results.filter((ok) => !ok).length;
console.log('');
console.log(`hook-header-commit-read: ${results.length} checks, ${failed} failed`);
process.exit(failed > 0 ? 1 : 0);