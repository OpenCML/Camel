// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The push hook and the checker it calls share one contract, and the hook owns half of it: the
 * checker reads a tree only when the caller names one, so the hook has to name this tree.
 *
 * The failure this file measures is the hook starting the checker without that name: the checker
 * answers that the tree was not named and exits 2, and every push to the remote is refused before
 * anything is read. A check that reads the hook's text cannot see it -- the line and the required
 * word are both present for a grep, and the pairing between them is what was missing. So the hook
 * is run, and the arguments the checker is actually started with are written down.
 *
 * The call sits one hop further than it used to, and both hops are measured here. `.husky/pre-push`
 * was the caller itself: it read the refs off stdin, piped them into `scripts/hooks/pre-push`, and
 * then ran the checker in its own loop. A wrapper that starts no node process would make every
 * assertion below read an invocation that never happened, so the first check is that the file git
 * runs hands argv and stdin to that script at all; the rest run the pair as git does and read what
 * the checker was given. The split is deliberate: the wrapper may hold no rule of its own, and
 * `scripts/check-hook-delegation.mjs` is the gate that keeps it to one line.
 *
 * Two checkers are started by that one push, and both are asserted: the process traces a commit adds
 * (`--root <tree> --range <base>..<tip>`) and the plan entries a batch removes or renames without a
 * row (`--before <base> --after <tip>`). They read one range from two sides, so the assertion that
 * they were given the same range is what a hole in one of them shows up as. The develop line is read
 * too: the same two checks run there and the run then stops on the develop lock, which this fixture
 * has no setting for -- the order is the point, because that branch is the one with work after the
 * checks.
 *
 * Why a throwaway repository instead of this tree: the checker read over this tree reads thousands
 * of files and judges them by a rule the tree is still being brought up to, so a run of it here
 * would be slow and red for reasons this file does not measure. The fixture's `src/` is clean and
 * carries the two-line header the header check asks for, so a non-zero exit can only be the argument
 * contract. Nothing is pushed and no remote is contacted: the hook is started by hand, in a
 * directory that is a repository and nothing else.
 *
 * The URL handed to the hook is the project's. The checker call sits behind the hook's test for the
 * project's remote, so any other URL skips the call and every assertion below would hold over an
 * invocation that never happened -- the vacuous reading is the one a reader reaches for first. The
 * push also names a real commit, because a push of nothing (or of a delete) reads no lines, and the
 * fixture keeps `refs/remotes/origin/integration` at the commit the pushed one is based on, because
 * the hook asks what a new ref adds against the merge base with the published line.
 *
 * The fixture's first commit holds everything else the run needs -- the whole `scripts/` directory,
 * the hook, the source -- and the pushed commit adds one file. Only added files are judged by the
 * header, syntax and trace checks, so the fixture's own furniture is not what a red here would be.
 *
 * `--hook <file>` reads another hook instead of `.husky/pre-push`, and `--source <file>` reads
 * another copy of `scripts/hooks/pre-push`. They are how the two controls are run without editing
 * the tree: a wrapper that is the caller itself must turn this file red on the first check, and a
 * source with a check removed must turn red on the assertion that check owns. The plan entry passes
 * no flag, so what a run measures by default is the pair the tree ships.
 *
 * Exit: 0 when every check holds, 1 when one does not, 2 when a hook, the source or the shell git
 * ships could not be read -- a host that cannot run this cannot say the hook is fine.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const treeRoot = path.resolve(here, '..', '..');
const defaultHook = path.join(treeRoot, '.husky', 'pre-push');
const defaultSource = path.join(treeRoot, 'scripts', 'hooks', 'pre-push');
const checkerFile = path.join(treeRoot, 'scripts', 'check-process-traces.mjs');
const checkerName = 'check-process-traces.mjs';
const movedCheckerName = 'check-moved-entries.mjs';
const zeros = '0'.repeat(40);
const branch = 'refs/heads/a-branch-this-fixture-never-sends';
const url = 'https://github.com/OpenCML/Camel.git';
const notNamed = '--root <dir> is required';
// The line git runs: the wrapper hands its arguments and its stdin to this script. Read as a value
// here, so the control can hand in a wrapper that is the caller itself and the first check goes red.
const delegation = /^exec sh scripts\/hooks\/pre-push "\$@"$/;

// --- the interpreter git itself would use ------------------------------------------------------
// A hook is started by `sh`. On Windows that is the one Git for Windows installs beside git and not
// the one on the machine's PATH; asking git for its exec path and stepping up out of
// mingw64/libexec/git-core finds the same interpreter without a guess about one install, and on a
// host whose git keeps its shell in /bin the same step lands on /.
function gitShell() {
    let execPath = '';
    try {
        execPath = execFileSync('git', ['--exec-path'], { encoding: 'utf8' }).trim();
    } catch (error) {
        return { reason: `git could not be asked for its exec path: ${error.message}` };
    }
    const root = path.dirname(path.dirname(path.dirname(execPath)));
    if (!path.isAbsolute(root)) {
        return { reason: `git's exec path is not absolute (${execPath}), so no shell sits beside it` };
    }
    const candidates = [
        path.join(root, 'usr', 'bin', 'sh.exe'),
        path.join(root, 'bin', 'sh.exe'),
        path.join(root, 'usr', 'bin', 'sh'),
        path.join(root, 'bin', 'sh'),
    ];
    const sh = candidates.find((one) => fs.existsSync(one));
    if (!sh) {
        return { reason: `no sh beside git (looked in ${candidates.join(', ')})` };
    }
    return { sh, root };
}

// The hook's body runs `cat`, `tr`, `sed` and `git`, which on Windows are binaries in git's own
// usr/bin: a shell started from a node process has only the machine's PATH. This rebuilds the
// environment git gives a hook, with node's own directory kept first so the hook's `node` is the
// interpreter running this check. On Windows the PATH variable's name is not fixed in case, and two
// spellings of it in one environment is a coin toss, so every spelling is dropped before one is set.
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

// The stand-in for the checker. It writes down the arguments it was started with and then runs the
// real checker on them, so one run gives both readings: what the hook passed, and whether the
// checker accepted it. The record is appended to, not overwritten, because a hook that starts more
// than one node script must not be read as the one invocation a reader hopes for.
function standIn(recordPath, realChecker) {
    return [
        '// Copyright (c) the OpenCML Organization',
        '// SPDX-License-Identifier: MIT',
        '',
        '// A stand-in for the checker: it writes down its arguments and then runs the real one.',
        "import fs from 'node:fs';",
        "import { spawnSync } from 'node:child_process';",
        '',
        `const RECORD = ${JSON.stringify(recordPath)};`,
        `const CHECKER = ${JSON.stringify(realChecker)};`,
        '',
        'const argv = process.argv.slice(1);',
        'const child = spawnSync(process.execPath, [CHECKER, ...process.argv.slice(2)], {',
        "    encoding: 'utf8',",
        '});',
        'fs.appendFileSync(',
        '    RECORD,',
        '    JSON.stringify({',
        '        argv,',
        '        cwd: process.cwd(),',
        '        status: child.status ?? -1,',
        "        stdout: child.stdout ?? '',",
        "        stderr: child.stderr ?? '',",
        "    }) + '\\n',",
        ');',
        "process.stdout.write(child.stdout ?? '');",
        "process.stderr.write(child.stderr ?? '');",
        'process.exit(child.status ?? 1);',
        '',
    ].join('\n');
}

function write(dir, rel, text) {
    const full = path.join(dir, rel);
    fs.mkdirSync(path.dirname(full), { recursive: true });
    fs.writeFileSync(full, text, 'utf8');
    return full;
}

const header = '// Copyright (c) the OpenCML Organization\n// SPDX-License-Identifier: MIT\n\n';

// A repository and nothing else: the hook resolves its tree through `git rev-parse --show-toplevel`
// exactly as it does on a real push, so the value it passes has to be found the same way and not
// inherited from a directory this file happened to be started in.
//
// The fixture carries the tree's whole `scripts/` directory, because the source that holds the rules
// calls the other checkers beside it (`headers.mjs`, `check-moved-entries.mjs`, `work.mjs`); the
// checker under measurement is then replaced by the stand-in. That furniture is in the first commit
// and the pushed commit adds one file, so the checks that judge added files judge that file alone.
function buildFixture(hookSource, sourceText) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hook-contract-'));
    const recordPath = path.join(dir, 'record.jsonl');
    write(dir, '.husky/pre-push', hookSource);
    const scripts = path.join(treeRoot, 'scripts');
    fs.cpSync(scripts, path.join(dir, 'scripts'), { recursive: true });
    write(dir, 'scripts/hooks/pre-push', sourceText);
    // The checks the fixture cannot satisfy are answered as the tree's own switch answers them: a
    // relaxation names a check that cannot run here, and the run goes on with a warning. The
    // process-trace check is not in this list: it is the one under measurement.
    write(dir, 'scripts/hooks/relaxed', 'work-panel\njs-syntax\n');
    // The two checkers a push to the project's remote starts: the process traces a commit adds, and
    // the plan entries a batch removes or renames without a row. Each is stood in for at the name the
    // hook calls, and each stand-in runs the real one from `checker-real/`, so one run gives both
    // readings: the arguments the hook passed, and whether the checker accepted them.
    write(
        dir,
        'scripts/check-process-traces.mjs',
        standIn(recordPath, path.join(dir, 'checker-real', 'check-process-traces.mjs')),
    );
    write(
        dir,
        'scripts/check-moved-entries.mjs',
        standIn(recordPath, path.join(dir, 'checker-real', 'check-moved-entries.mjs')),
    );
    // The checkers answer with the names beside them (`./lib/child-process.mjs`, `./lib/plan-scope.mjs`,
    // `./process-traces-published.mjs`), so the real `scripts/` tree is copied whole into
    // `checker-real/`: a checker that stops at a missing module is read by the hook as a refusal, and
    // that refusal would be this fixture's, not the contract's.
    fs.cpSync(scripts, path.join(dir, 'checker-real'), { recursive: true });
    // The ledger names commits of this tree, and the reader refuses a name its own repository does
    // not have -- in a fixture with no such history that is the reader's other answer, not the
    // contract this file measures.
    fs.rmSync(path.join(dir, 'checker-real', 'process-traces-published.txt'), { force: true });
    // `scripts/headers.mjs` imports `../test/tools/runner-output.mjs`, so the fixture carries the
    // tools directory too: a checker that stops at a missing module is read by the hook as a refusal
    // of the header rule, and that refusal would be this fixture's, not the contract's.
    fs.cpSync(path.join(treeRoot, 'test', 'tools'), path.join(dir, 'test', 'tools'), { recursive: true });
    write(dir, 'checker-real/check-process-traces.mjs', fs.readFileSync(checkerFile, 'utf8'));
    write(dir, 'src/base.c', `${header}// The program reads nothing and answers zero.\nint main(void) { return 0; }\n`);
    // The map the moved-entry check reads. It is in the first commit, so the check has one to read
    // and the pushed commit adds no file it has to judge: a missing map is the check's refusal, and
    // that refusal would be this fixture's, not the contract's.
    write(dir, 'test/selection/moved-entries.json', '{"entries": []}\n');
    execFileSync('git', ['init', '--quiet', '--initial-branch=main', dir], { encoding: 'utf8' });
    const inFixture = (...gitArgs) =>
        execFileSync('git', ['-C', dir, '-c', 'user.email=t@example.invalid', '-c', 'user.name=t', ...gitArgs], {
            encoding: 'utf8',
        });
    inFixture('add', '-A');
    inFixture('commit', '--quiet', '-m', 'the tree the push is based on');
    // The published line, so a push that creates a ref has a base to be read against.
    inFixture('update-ref', 'refs/remotes/origin/integration', inFixture('rev-parse', 'HEAD').trim());
    // The one file the pushed commit adds: a member file with the header, so the checks that judge
    // added files have something clean to read.
    write(dir, 'src/clean.c', `${header}// A file the pushed commit adds: the checker reads it.\nint clean(void) { return 1; }\n`);
    inFixture('add', '-A');
    inFixture('commit', '--quiet', '-m', 'the pushed commit');
    const sha = inFixture('rev-parse', 'HEAD').trim();
    return { dir, recordPath, sha };
}

// One path, two spellings: a hook's `$top` comes out of git with forward slashes and the drive in
// either case, and a path this file resolved itself carries backslashes. They name one directory or
// they name two, and realpath settles a short name or a junction between them.
function asKey(one, base) {
    let text = String(one ?? '').replace(/^\/([A-Za-z])\//, (_, drive) => `${drive.toUpperCase()}:/`);
    let resolved = path.resolve(base, text);
    try {
        resolved = fs.realpathSync.native(resolved);
    } catch (error) {
        // An unreadable path is not the same tree as a readable one; the string comparison below
        // still decides, and the caller prints both spellings.
    }
    return resolved.replace(/\\/g, '/').replace(/\/+$/, '').toLowerCase();
}

// husky's dispatcher starts the hook as `sh -e`, and the line it prints when the hook fails is that
// dispatcher's; the same flag is used here, or a hook whose first command fails would run on and
// this file would measure a state a real push never reaches.
function runHook(dir, ref, sha, shell) {
    const refLine = `${ref} ${sha} ${ref} ${zeros}\n`;
    try {
        return {
            status: 0,
            output: execFileSync(shell.sh, ['-e', '.husky/pre-push', 'origin', url], {
                cwd: dir,
                env: hookEnv(shell.root),
                input: refLine,
                encoding: 'utf8',
            }),
        };
    } catch (error) {
        return {
            status: typeof error.status === 'number' ? error.status : -1,
            output: `${error.stdout ?? ''}${error.stderr ?? ''}`,
        };
    }
}

function readRecord(recordPath) {
    if (!fs.existsSync(recordPath)) return [];
    return fs
        .readFileSync(recordPath, 'utf8')
        .split('\n')
        .filter((line) => line.trim())
        .map((line) => JSON.parse(line));
}

function measure(hookSource, sourceText, shell) {
    const { dir, recordPath, sha } = buildFixture(hookSource, sourceText);
    const readings = { dir, recordPath, entries: [], developEntries: [] };
    let removed = false;
    let removeError = '';
    try {
        readings.toplevel = execFileSync('git', ['rev-parse', '--show-toplevel'], {
            cwd: dir,
            encoding: 'utf8',
        }).trim();
        const pushed = runHook(dir, branch, sha, shell);
        readings.hookStatus = pushed.status;
        readings.hookOutput = pushed.output;
        readings.entries = readRecord(recordPath);
        // The develop push is the other line the same hook is responsible for, and the two checks
        // above exist for both. Read in its own record: the same commit is pushed, so an argument
        // list cannot tell the two runs apart and a shared record would read them as one.
        fs.rmSync(recordPath, { force: true });
        const develop = runHook(dir, 'refs/heads/develop', sha, shell);
        readings.developStatus = develop.status;
        readings.developOutput = develop.output;
        readings.developEntries = readRecord(recordPath);
    } finally {
        try {
            fs.rmSync(dir, { recursive: true, force: true, maxRetries: 10, retryDelay: 50 });
        } catch (error) {
            removeError = error.message;
        }
        readings.removed = !fs.existsSync(dir);
        readings.removeError = removeError;
    }
    return readings;
}

// --- arguments ---------------------------------------------------------------------------------
const argv = process.argv.slice(2);
let hookPath = defaultHook;
let sourcePath = defaultSource;
for (let i = 0; i < argv.length; i += 1) {
    if (argv[i] === '--hook' && argv[i + 1]) {
        hookPath = path.resolve(argv[i + 1]);
        i += 1;
    } else if (argv[i] === '--source' && argv[i + 1]) {
        sourcePath = path.resolve(argv[i + 1]);
        i += 1;
    } else {
        console.log(`hook-checker-contract: cannot read this argument: '${argv[i]}'`);
        console.log('usage: node test/tools/hook-checker-contract.test.mjs [--hook <file>] [--source <file>]');
        process.exit(2);
    }
}

const results = [];
function check(name, ok, detail = '') {
    results.push(ok);
    console.log(ok ? `  PASS  ${name}` : `  FAIL  ${name}`);
    if (!ok && detail) console.log(`        ${detail}`);
}

function cannotRead(reason) {
    console.log(`hook-checker-contract: not read -- ${reason}`);
    console.log('hook-checker-contract: 0 checks, 0 failed');
    process.exit(2);
}

// --- the files this measures, and the interpreter ----------------------------------------------
console.log(`hook-checker-contract: reading ${hookPath} and ${sourcePath}`);
if (!fs.existsSync(hookPath)) cannotRead(`${hookPath} is not there`);
if (!fs.existsSync(sourcePath)) cannotRead(`${sourcePath} is not there`);
if (!fs.existsSync(checkerFile)) cannotRead(`the checker is not there (${checkerFile})`);
const shell = gitShell();
if (shell.reason) cannotRead(shell.reason);
const hookSource = fs.readFileSync(hookPath, 'utf8');
const sourceText = fs.readFileSync(sourcePath, 'utf8');

// The wrapper's half of the contract, read before it is run: git executes this file, so this file
// must hand the push on rather than hold a rule of its own. A wrapper that is the caller itself (the
// shape it had while it held the loop) fails here, which is what the `--hook` control demonstrates.
const hookBody = hookSource
    .split(/\r?\n/)
    .map((line) => line.trim())
    .filter((line) => line !== '');
check(
    'the file git runs hands the push to the script that holds the rules',
    hookBody.length === 1 && delegation.test(hookBody[0]),
    `its body is ${hookBody.length} line(s): ${hookBody.slice(0, 3).join(' | ') || '(nothing)'} -- ` +
        'the one line is `exec sh scripts/hooks/pre-push "$@"`',
);

let readings = null;
try {
    readings = measure(hookSource, sourceText, shell);
} catch (error) {
    cannotRead(`the fixture could not be read: ${error.message}`);
}
const calls = readings.entries.filter((entry) => String(entry.argv?.[0] ?? '').endsWith(checkerName));
const movedCalls = readings.entries.filter((entry) =>
    String(entry.argv?.[0] ?? '').endsWith(movedCheckerName),
);
for (const entry of readings.entries) {
    console.log(`  call  node ${entry.argv.join(' ')}  (exit ${entry.status})`);
}

// The value the checker would read as its tree, by the checker's own rule: the word after `--root`,
// and not empty, and not the next flag. A `--root` with nothing behind it is a half-made edit that
// the checker refuses, and a reader of this file must meet it as "no tree named", not as a value
// that happens to resolve.
function treeNamed(entry) {
    const args = Array.isArray(entry.argv) ? entry.argv : [];
    const at = args.indexOf('--root');
    const value = at >= 0 ? args[at + 1] : undefined;
    return typeof value === 'string' && value !== '' && !value.startsWith('--') ? value : undefined;
}
const names = calls.map(treeNamed);

check(
    'the hook reaches the checker',
    calls.length > 0,
    `no call to ${checkerName} was recorded (${readings.entries.length} node script(s) started)`,
);
check(
    'the checker is told which tree to read',
    calls.length > 0 && calls.every((entry) => treeNamed(entry) !== undefined),
    `the arguments were: ${calls.map((entry) => entry.argv.join(' ')).join(' | ') || '(none)'}`,
);
check(
    'and the tree it is told is the one the hook runs in',
    calls.length > 0 &&
        calls.every((entry) => {
            const value = treeNamed(entry);
            return (
                value !== undefined &&
                asKey(value, entry.cwd ?? readings.dir) === asKey(readings.toplevel, readings.dir)
            );
        }),
    `--root names ${names.join(', ') || '(nothing)'}; the tree root is ${readings.toplevel}`,
);
check(
    `the checker accepted the invocation (no "${notNamed}")`,
    calls.length > 0 && calls.every((entry) => entry.status === 0) && !readings.hookOutput.includes(notNamed),
    `the checker exited ${calls.map((entry) => entry.status).join(', ') || '(never started)'}` +
        `: ${`${readings.hookOutput}`.trim()}`,
);
// The messages and the lines of a push are judged in two calls. Each has to have read something of
// its own kind, and the lines have to be read by one of them.
const amount = (entry, what) => Number((String(entry.stdout ?? '').match(new RegExp(`scanned (\\d+) ${what}`)) ?? [])[1]) || 0;
const messagesOnly = (entry) => (entry.argv ?? []).includes('--messages-only');
check(
    'the checker read the tree it was told about',
    calls.some((entry) => !messagesOnly(entry)) &&
        calls.every((entry) => amount(entry, messagesOnly(entry) ? 'commit message' : 'files') > 0),
    `the checker's reading: ` +
        `${calls.map((entry) => `${entry.stdout ?? ''}${entry.stderr ?? ''}`).join(' ')}`.trim(),
);
check(
    'a push from this tree would go through',
    readings.hookStatus === 0,
    `the hook exited ${readings.hookStatus}: ${`${readings.hookOutput}`.trim()}`,
);

// The second checker the same push starts. It is handed a different pair of words -- the base the
// push is read from and the tip it brings -- and no `--root`, so it is asserted on those: the same
// range the trace checker was given, read the same way.
function rangeOf(entry) {
    const args = Array.isArray(entry.argv) ? entry.argv : [];
    const at = args.indexOf('--before');
    const after = args.indexOf('--after');
    if (at < 0 || after < 0) return undefined;
    return { before: args[at + 1], after: args[after + 1] };
}
const movedRanges = movedCalls.map(rangeOf);
check(
    'the hook reaches the entry map too',
    movedCalls.length > 0,
    `no call to ${movedCheckerName} was recorded (${readings.entries.length} node script(s) started)`,
);
check(
    'and the two checkers are asked about the same range',
    movedCalls.length > 0 &&
        movedRanges.every((one) => one !== undefined) &&
        calls.every((entry) => {
            const range = (String(entry.argv?.[entry.argv.indexOf('--range') + 1] ?? '') || '').split('..');
            return (
                range.length === 2 &&
                movedRanges.every((one) => one.before === range[0] && one.after === range[1])
            );
        }),
    `the trace checker was given ${calls.map((entry) => entry.argv?.[entry.argv.indexOf('--range') + 1]).join(', ') || '(nothing)'}; ` +
        `the map checker was given ${movedRanges.map((one) => `${one?.before}..${one?.after}`).join(', ') || '(nothing)'}`,
);

// The develop line runs the same two checks first and then the develop lock, which this fixture has
// no setting for. The assertion is that order: both checkers start, and the run stops on the
// setting -- not on a trace or a moved entry. This is the branch of the hook the placement fix could
// have broken, because it is the branch that already had work after the checks.
const developReads = readings.developEntries.some((entry) =>
    String(entry.argv?.[0] ?? '').endsWith(checkerName),
);
const developReadsMap = readings.developEntries.some((entry) =>
    String(entry.argv?.[0] ?? '').endsWith(movedCheckerName),
);
check(
    'a develop push is read the same way, then the develop lock answers',
    developReads &&
        developReadsMap &&
        readings.developStatus !== 0 &&
        /camel-gate\.local\.json/.test(readings.developOutput) &&
        !/process traces in |moved-entries: .*refused/.test(readings.developOutput),
    `the develop run exited ${readings.developStatus} with ${readings.developEntries.length} call(s): ` +
        `${`${readings.developOutput}`.trim().split(/\r?\n/).slice(-4).join(' / ')}`,
);
check(
    'the fixture left nothing behind',
    readings.removed,
    `the fixture is still there (${readings.dir})${readings.removeError ? `: ${readings.removeError}` : ''}`,
);

const failed = results.filter((ok) => !ok).length;
console.log('');
console.log(`hook-checker-contract: ${results.length} checks, ${failed} failed`);
process.exit(failed > 0 ? 1 : 0);