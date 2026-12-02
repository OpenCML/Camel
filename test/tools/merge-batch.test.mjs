// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` over a throwaway remote with an integration branch and five lanes:
 * two that merge and build, one that could be fast-forwarded, one whose change conflicts with what integration gained after the lane
 * branched, and one that merges cleanly and breaks the (stub) build. The build is a stub command
 * that exits 1 when the file BROKEN exists, so the in-batch search has something to tell apart:
 * the broken lane sits between the two good ones, so dropping the wrong lane, or dropping
 * everything after the first bad prefix, shows up as a different merged set.
 *
 * Read from the result: the lanes that went in and those skipped with their reason, the first
 * parent of every merge (the integration tip it landed on), the trailer on every merge, the
 * remote untouched without --push and advanced to the tool's tip with it, and the build count
 * (the base, the full batch, two prefix probes, the rebuilt result); and, over a base that already
 * carries the breaking file, exit 4 with nothing dropped and nothing pushed.
 *
 * The reading of the touched plans runs over a second remote with a stub selector and a stub plan
 * run: a red that the newest promotion table lists (in either of its row shapes) lets the batch
 * through and leaves `camel-read/<sha>` with `new=0`; a red that it does not list, or that only an
 * older table lists, is printed with its plan, exits 5, pushes nothing and leaves no record. A batch
 * that changes no path the build reads is not read (the first remote's lanes).
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { isRedStatus } from './run-tests.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs');

// This self-test builds its own repositories, its own integration tips and its own base commit, and
// it asks `--changed` about those. A `CAMEL_TEST_BASE` present in the caller's environment -- a gate
// that exported one, a lane mid-rebase -- is inherited by every child process below and makes
// `--changed` answer about a tree these scratch repositories never had, so the run goes red for the
// caller's environment instead of for the tool. Removed once, here, so what the children see is the
// base this file makes.
delete process.env.CAMEL_TEST_BASE;

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '');
}

function write(dir, rel, text) {
    const full = path.join(dir, rel);
    fs.mkdirSync(path.dirname(full), { recursive: true });
    fs.writeFileSync(full, text, 'utf8');
}

function commit(dir, note) {
    git(dir, ['add', '-A']);
    git(dir, ['commit', '--quiet', '-m', note]);
    return git(dir, ['rev-parse', 'HEAD']);
}

function identity(dir) {
    git(dir, ['config', 'user.name', 'merge-batch test']);
    git(dir, ['config', 'user.email', 'merge-batch@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
    git(dir, ['config', 'commit.gpgsign', 'false']);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
const buildLog = path.join(root, 'builds.log');

// The stub build: red when BROKEN is in the tree, and it records every call.
fs.writeFileSync(
    buildStub,
    `import fs from 'node:fs';\n` +
        `fs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n` +
        `process.exit(fs.existsSync('BROKEN') ? 1 : 0);\n`,
);

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
write(maker, 'shared.txt', 'line one\nline two\n');
const root0 = commit(maker, 'the integration tip lanes branched from');

function lane(name, files, note) {
    git(maker, ['checkout', '--quiet', '-b', name, root0]);
    for (const [rel, text] of Object.entries(files)) write(maker, rel, text);
    const sha = commit(maker, note);
    git(maker, ['push', '--quiet', 'origin', name]);
    return sha;
}

lane('lane/clean-a', { 'a.txt': 'a\n' }, 'add a');
lane('lane/conflict', { 'shared.txt': 'line one\nline two, lane edit\n' }, 'edit line two on the lane');
lane('lane/breaks', { 'BROKEN': 'x\n', 'b.txt': 'b\n' }, 'add b and break the build');
lane('lane/clean-b', { 'c.txt': 'c\n' }, 'add c');

// Integration moves on after the lanes branched: the same line the conflicting lane edited.
git(maker, ['checkout', '--quiet', 'integration']);
write(maker, 'shared.txt', 'line one\nline two, integration edit\n');
const tipBefore = commit(maker, 'integration edits line two');
git(maker, ['push', '--quiet', 'origin', 'integration']);

// A lane branched from the current tip could be fast-forwarded; it must still arrive as a merge.
git(maker, ['checkout', '--quiet', '-b', 'lane/ff', tipBefore]);
write(maker, 'd.txt', 'd\n');
commit(maker, 'add d on the current tip');
git(maker, ['push', '--quiet', 'origin', 'lane/ff']);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
for (const name of ['lane/clean-a', 'lane/conflict', 'lane/breaks', 'lane/clean-b', 'lane/ff']) {
    git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
}

const lanes = [
    { branch: 'lane/clean-a', reading: 'adds a.txt; plan x green' },
    { branch: 'lane/conflict', reading: 'edits shared.txt' },
    { branch: 'lane/breaks', reading: 'adds b.txt' },
    { branch: 'lane/clean-b', reading: 'adds c.txt; plan y green' },
    { branch: 'lane/ff', reading: 'adds d.txt' },
];
const lanesFile = path.join(root, 'lanes.json');
fs.writeFileSync(lanesFile, JSON.stringify(lanes));

function run(extra) {
    fs.rmSync(buildLog, { force: true });
    const result = spawnSync(
        process.execPath,
        [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`, ...extra],
        { encoding: 'utf8' },
    );
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
    return {
        status: result.status ?? -1,
        out,
        result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null,
        builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
    };
}

// --- without --push: the build and the search, and nothing leaves the seat -----
const first = run([]);
const names = (list) => list.map((one) => one.branch).join(',');
check('the batch finishes with exit 0', first.status === 0 && first.result, first.out);
if (first.result) {
    check(
        'the clean lanes are merged and the build-breaking one is not, in lane order',
        names(first.result.merged) === 'lane/clean-a,lane/clean-b,lane/ff',
        names(first.result.merged),
    );
    const conflict = first.result.skipped.find((one) => one.branch === 'lane/conflict');
    check(
        'the conflicting lane is skipped for a textual conflict naming the file',
        conflict && conflict.reason.includes('textual conflict') && conflict.reason.includes('shared.txt'),
        JSON.stringify(first.result.skipped),
    );
    const breaker = first.result.skipped.find((one) => one.branch === 'lane/breaks');
    check(
        'the build-breaking lane is skipped for the build, not for a conflict',
        breaker && breaker.reason.includes('build'),
        JSON.stringify(first.result.skipped),
    );
    check(
        'the build ran for the base, the full batch, two prefix probes and the rebuilt result (5 builds)',
        first.builds === 5 && first.result.builds === 5,
        `${first.builds} builds`,
    );

    const chain = git(seat, ['rev-list', '--first-parent', '--reverse', `${tipBefore}..${first.result.tip}`]).split('\n');
    check('the result is three merge commits above the tip', chain.length === 3, chain.join(','));
    let parentOk = true;
    let expectedFirst = tipBefore;
    for (const sha of chain) {
        const parents = git(seat, ['rev-list', '--parents', '-n', '1', sha]).split(' ').slice(1);
        if (parents.length !== 2 || parents[0] !== expectedFirst) parentOk = false;
        expectedFirst = sha;
    }
    check('every merge has the integration tip it landed on as its first parent', parentOk, chain.join(','));
    const readings = chain.map((sha) => git(seat, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', sha]).trim());
    check(
        'every merge carries the lane reading as a Lane-Reading trailer',
        readings[0] === 'adds a.txt; plan x green' && readings[1] === 'adds c.txt; plan y green' && readings[2] === 'adds d.txt',
        readings.join(' | '),
    );
    const body = git(seat, ['log', '-n', '1', '--format=%B', chain[0]]);
    check('the merge message lists the lane commit titles', body.includes('add a'), body);
    check('the tree has the clean lanes and not the broken one', fs.existsSync(path.join(seat, 'c.txt')) && !fs.existsSync(path.join(seat, 'BROKEN')), '');
}
check(
    'without --push the remote integration is where it was',
    git(remote, ['rev-parse', 'integration']) === tipBefore,
    git(remote, ['rev-parse', 'integration']),
);

// --- a lane pinned to the commit its reading was taken on --------------------------
// The lane goes on committing after it was queued; the pin merges the commit that was read, and a
// pin that is not on the branch is no lane to merge.
git(seat, ['checkout', '--quiet', '-B', 'lane/pinned', 'origin/integration']);
write(seat, 'p1.txt', 'read\n');
const pinRead = commit(seat, 'the commit the reading was taken on');
write(seat, 'p2.txt', 'after the reading\n');
commit(seat, 'a commit nobody read');
git(seat, ['checkout', '--quiet', '--detach', 'origin/integration']);
const pinFile = path.join(root, 'pinned.lanes.json');
fs.writeFileSync(pinFile, JSON.stringify([
    { branch: 'lane/pinned', commit: pinRead, reading: 'adds p1.txt' },
    { branch: 'lane/ff', commit: pinRead, reading: 'a pin that is not on this branch' },
]));
const pinned = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', pinFile, '--build', `node "${buildStub}"`, '--no-fetch'], { encoding: 'utf8' });
const pinnedOut = `${pinned.stdout ?? ''}${pinned.stderr ?? ''}`;
const pinnedLine = pinnedOut.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const pinnedResult = pinnedLine ? JSON.parse(pinnedLine.slice('MERGE_BATCH_RESULT '.length)) : null;
check(
    'a pinned lane is merged at the commit that was read, and its later commit does not come with it',
    pinnedResult !== null &&
        pinnedResult.merged.length === 1 &&
        pinnedResult.merged[0].branch === 'lane/pinned' &&
        git(seat, ['rev-parse', `${pinnedResult.merged[0].sha}^2`]) === pinRead &&
        pinnedOut.includes('lane/pinned is merged at') &&
        git(seat, ['ls-tree', '--name-only', pinnedResult.tip]).split('\n').includes('p1.txt') &&
        !git(seat, ['ls-tree', '--name-only', pinnedResult.tip]).split('\n').includes('p2.txt'),
    pinnedOut,
);
check(
    'a pin that is not on its branch is skipped and says so',
    pinnedResult !== null && pinnedResult.skipped.some((one) => one.branch === 'lane/ff' && one.reason.includes('is not on the branch')),
    JSON.stringify(pinnedResult && pinnedResult.skipped),
);

// --- with --push: the remote moves to the tool's tip ---------------------------
// The seat carries the real pre-push hook, so a batch of three merges is pushed through the shape
// and trailer rules the repository enforces, not past them.
const hooksDir = path.resolve(seat, git(seat, ['rev-parse', '--git-path', 'hooks']));
fs.mkdirSync(hooksDir, { recursive: true });
fs.copyFileSync(path.resolve(here, '..', '..', 'scripts', 'hooks', 'pre-push'), path.join(hooksDir, 'pre-push'));
// --- with --push (continued) ---------------------------
const second = run(['--push']);
check(
    'with --push the remote integration is the tool\'s tip',
    second.status === 0 && second.result && git(remote, ['rev-parse', 'integration']) === second.result.tip,
    second.out,
);

// --- a build that did not run is not a verdict on a lane ----------------------
fs.writeFileSync(path.join(root, 'infra.lanes.json'), JSON.stringify([{ branch: 'lane/breaks', reading: 'adds b.txt' }]));
const infra = spawnSync(
    process.execPath,
    [tool, '--seat', seat, '--lanes', path.join(root, 'infra.lanes.json'), '--build', 'node -e "process.exit(5)"', '--base', 'origin/integration'],
    { encoding: 'utf8' },
);
check(
    'a build that exits with something other than the red code stops the tool (2) and drops no lane',
    infra.status === 2 && !`${infra.stdout}`.includes('dropping'),
    `${infra.stdout}${infra.stderr}`,
);

// --- a build that hangs is ended at its limit and is no verdict on a lane --------
// The stub records its own pid and then sleeps for ten minutes; the tool has to end it (the whole
// tree, the shell that started it included) and report that the build gave no verdict.
const hangStub = path.join(root, 'stub-hang.mjs');
const hangPid = path.join(root, 'hang.pid');
fs.writeFileSync(
    hangStub,
    `import fs from 'node:fs';\n` +
        `fs.writeFileSync(${JSON.stringify(hangPid)}, String(process.pid));\n` +
        `setTimeout(() => {}, 600000);\n`,
);
const remoteAtHang = git(remote, ['rev-parse', 'integration']);
const hung = spawnSync(
    process.execPath,
    [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${hangStub}"`, '--build-timeout', '3', '--push', '--base', 'origin/integration'],
    { encoding: 'utf8', timeout: 60000 },
);
const hungOut = `${hung.stdout}${hung.stderr}`;
check(
    'a build that hangs past --build-timeout stops the tool with exit 2 and says it gave no verdict',
    hung.status === 2 && hungOut.includes('did not run to a verdict') && hungOut.includes('ran past its limit'),
    hungOut,
);
check(
    'a hung build drops no lane and pushes nothing',
    !hungOut.includes('dropping') && git(remote, ['rev-parse', 'integration']) === remoteAtHang && !hungOut.includes('MERGE_BATCH_RESULT'),
    hungOut,
);
const hangingPid = fs.existsSync(hangPid) ? Number(fs.readFileSync(hangPid, 'utf8')) : 0;
const stillThere = (() => {
    if (!hangingPid) return true;
    try {
        process.kill(hangingPid, 0);
        return true;
    } catch {
        return false;
    }
})();
check('the hung build\'s process is gone when the tool returns', hangingPid > 0 && !stillThere, `pid ${hangingPid}`);

// --- an integration tip that does not build is no lane's fault ----------------
// A base that already carries BROKEN makes every prefix of the batch red; the search must not
// blame the first lane, it must say the tip itself is red and stop.
git(maker, ['checkout', '--quiet', '-b', 'red-base', tipBefore]);
write(maker, 'BROKEN', 'x');
commit(maker, 'a tip that does not build');
git(maker, ['push', '--quiet', 'origin', 'red-base']);
const remoteBefore = git(remote, ['rev-parse', 'integration']);
const redBase = run(['--push', '--base', 'origin/red-base']);
check(
    'a base that does not build stops the tool with its own exit code (7)',
    redBase.status === 7,
    redBase.out,
);
check(
    'a red base drops no lane and says the integration tip itself does not build',
    !redBase.out.includes('dropping') && redBase.out.includes('integration tip itself does not build'),
    redBase.out,
);
check(
    'a red base pushes nothing',
    git(remote, ['rev-parse', 'integration']) === remoteBefore && redBase.result === null,
    redBase.out,
);
check('a red base costs the batch build and one build of the base (2 builds)', redBase.builds === 2, `${redBase.builds} builds`);

// --- the reading of the touched plans on the built tip ----------------------------
// A second remote whose tip carries a stub plan selector (scripts/test.js), two red tables (the
// newest by promotion number is the baseline, one of its rows in the hand-written shape) and a lane
// that adds a file under src/, which the build reads. The build is green; the plan run is a stub that
// writes a summary.json from a scenario file, so what the tool does with the reds is the variable.
const readRoot = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-read-'));
const readRemote = path.join(readRoot, 'remote.git');
const readMaker = path.join(readRoot, 'maker');
const readSeat = path.join(readRoot, 'seat');
const selectLog = path.join(readRoot, 'select.log');
const readLog = path.join(readRoot, 'read.log');
const scenario = path.join(readRoot, 'scenario.json');
const readStub = path.join(readRoot, 'stub-read.mjs');
fs.writeFileSync(
    readStub,
    `import fs from 'node:fs';\n` +
        `import path from 'node:path';\n` +
        `const [seat, plans, backends] = process.argv.slice(2);\n` +
        `fs.appendFileSync(${JSON.stringify(readLog)}, plans + '|' + backends + '\\n');\n` +
        `const rows = JSON.parse(fs.readFileSync(${JSON.stringify(scenario)}, 'utf8'));\n` +
        `const out = path.join(seat, 'test', 'results', 'fetched', '20261129_000000_1_test');\n` +
        `fs.mkdirSync(out, { recursive: true });\n` +
        `fs.writeFileSync(path.join(out, 'summary.json'), JSON.stringify({ test_timings: rows }));\n` +
        `process.exit(rows.some((r) => r.status !== 'pass') ? 1 : 0);\n`,
);
execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', readRemote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', readMaker]);
identity(readMaker);
git(readMaker, ['remote', 'add', 'origin', readRemote]);
write(
    readMaker,
    'scripts/test.js',
    `import fs from 'node:fs';\n` +
        `if (process.argv.includes('--list-backends')) { for (const name of (process.env.STUB_BACKENDS || 'fvm').split(',')) console.log(name); process.exit(0); }\n` +
        `fs.appendFileSync(${JSON.stringify(selectLog)}, process.argv.slice(2).join(' ') + ' base=' + process.env.CAMEL_TEST_BASE + '\\n');\n` +
        `console.log('[INFO] --changed: 1 changed file(s) select 2 plan(s)');\n` +
        `console.log(process.cwd() + '/test/plans/smoke');\n` +
        `console.log(process.cwd() + '/test/plans/feat/compile');\n`,
);
write(readMaker, '.gitignore', 'test/results/\n');
write(readMaker, 'internal/reports/2026-01-01-promotion-2-reds.tsv', '# older\nplan_a\tonly_in_older\n');
write(
    readMaker,
    'internal/reports/2026-01-02-promotion-3-reds.tsv',
    '# newest\nplan_a\tknown_red\nlegacy_red\ttest/plans/feat/compile.plan.toml\tfast\t\n',
);
// The daily table of the all-layer reading: the baseline of the slow layer. It is what a slow red
// is compared with -- the promotion's table has no slow row at all -- and it makes no claim about
// the fast layer.
write(readMaker, 'internal/reports/2026-01-03-daily-all-abc123-reds.tsv', '# all layers\nplan_a\tslow_known\n');
write(
    readMaker,
    'internal/reports/2026-01-03-daily-all-abc123.record.json',
    JSON.stringify({ red_table: '2026-01-03-daily-all-abc123-reds.tsv', comparison: { with: '2026-01-01-daily-all-0000000-reds.tsv', comparable: true } }) + '\n',
);
write(readMaker, 'internal/reports/2026-01-02-promotion-3-reds-extra.tsv', 'plan_a\tnot_a_table\n');
// Promotions 2 and 3 published develop; promotion 4 found new reds and did not, so its table (which
// lists the reds it found, here every name the plan run reports) is not a baseline.
write(readMaker, 'internal/reports/2026-01-01-promotion-2.record.json', '{"promotion": 2, "pushed_develop_sha": "2222222222222222222222222222222222222222"}\n');
write(readMaker, 'internal/reports/2026-01-02-promotion-3.record.json', '{"promotion": 3, "pushed_develop_sha": "3333333333333333333333333333333333333333"}\n');
write(readMaker, 'internal/reports/2026-01-03-promotion-4.record.json', '{"promotion": 4}\n');
write(readMaker, 'internal/reports/2026-01-03-promotion-4-reds.tsv', '# not published\nplan_a\tknown_red\nplan_a\tonly_in_older\nplan_a\tbrand_new\nplan_a\tfast_new\n');
// The cheap checks a re-merge runs, as stand-ins: links fail on a page that says so, the reports index
// holds, and a generated table lists the pages under docs/.
write(
    readMaker,
    'scripts/check-doc-links.mjs',
    `import fs from 'node:fs';\n` +
        `const bad = fs.existsSync('docs') && fs.readdirSync('docs').some((n) => fs.readFileSync('docs/' + n, 'utf8').includes('BROKEN-LINK'));\n` +
        `process.exit(bad ? 1 : 0);\n`,
);
write(readMaker, 'scripts/reports-index.mjs', 'process.exit(0);\n');
write(
    readMaker,
    'scripts/gen-table.mjs',
    `import fs from 'node:fs';\n` +
        `const text = JSON.stringify({ docs: fs.existsSync('docs') ? fs.readdirSync('docs').sort() : [] }) + '\\n';\n` +
        `const file = 'test/selection/coverage-table.json';\n` +
        `if (process.argv[2] === 'write') { fs.mkdirSync('test/selection', { recursive: true }); fs.writeFileSync(file, text); }\n` +
        `else process.exit(fs.existsSync(file) && fs.readFileSync(file, 'utf8') === text ? 0 : 1);\n`,
);
write(readMaker, 'test/selection/coverage-table.json', '{"docs":[]}\n');
write(
    readMaker,
    'scripts/generated-files.json',
    JSON.stringify({ generated: [{ file: 'test/selection/coverage-table.json', regenerate: 'node scripts/gen-table.mjs write', check: 'node scripts/gen-table.mjs check' }] }),
);
const readBase = commit(readMaker, 'the tip with a selector and red tables');
git(readMaker, ['push', '--quiet', 'origin', 'integration']);
git(readMaker, ['checkout', '--quiet', '-b', 'lane/code', readBase]);
write(readMaker, 'src/unit.cpp', 'int unit() { return 1; }\n');
commit(readMaker, 'add a unit the build reads');
git(readMaker, ['push', '--quiet', 'origin', 'lane/code']);
execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', readRemote, readSeat]);
identity(readSeat);
git(readSeat, ['fetch', '--quiet', 'origin', 'lane/code:lane/code']);

function runRead(rows, extra = []) {
    fs.writeFileSync(scenario, JSON.stringify(rows));
    for (const file of [readLog, selectLog]) fs.rmSync(file, { force: true });
    const result = spawnSync(
        process.execPath,
        [
            tool, '--seat', readSeat, '--lane', 'lane/code=adds a unit; plan smoke green',
            '--build', 'node -e "process.exit(0)"',
            '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
            '--base', 'origin/integration', ...extra,
        ],
        { encoding: 'utf8', timeout: 120000 },
    );
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    return { status: result.status ?? -1, out };
}

const row = (plan, test, status, tier = 'fast', plan_path = 'test/plans/feat/compile.plan.toml') => ({ plan, test, status, red: isRedStatus(status), tier, plan_path });
const common = path.resolve(readSeat, git(readSeat, ['rev-parse', '--git-common-dir']));
const remoteTip = () => git(readRemote, ['rev-parse', 'integration']);

// The reds are all in the newest table (one under each of its row shapes): the batch is pushed.
const known = runRead(
    [row('plan_a', 'known_red', 'fail'), row('plan_b', 'legacy_red', 'fail'), row('plan_a', 'fine', 'pass'), row('plan_a', 'skipped', 'skip')],
    ['--push'],
);
const knownTip = known.out.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
check('reds that are all in the newest promotion table do not stop the batch: exit 0 and pushed', known.status === 0 && knownTip && remoteTip() === knownTip, known.out);
check(
    'a batch that changes a path the build reads is read through the selector\'s plans and the always-read back end, not the whole layer',
    fs.readFileSync(readLog, 'utf8').trim() === 'test/plans/smoke,test/plans/feat/compile|fvm' && fs.existsSync(selectLog),
    `${fs.existsSync(readLog) ? fs.readFileSync(readLog, 'utf8') : ''}${fs.existsSync(selectLog) ? fs.readFileSync(selectLog, 'utf8') : ''}`,
);
const record = knownTip && fs.existsSync(path.join(common, 'camel-read', knownTip)) ? fs.readFileSync(path.join(common, 'camel-read', knownTip), 'utf8') : '';
check(
    'the reading record is written for the tip: scope, plans, back ends, red count, both tables as baselines, both layers, new=0',
    record.includes('scope=selected\nplans=test/plans/smoke,test/plans/feat/compile\nbackends=fvm\n') &&
        record.includes('reds=2\n') &&
        record.includes('baseline=2026-01-02-promotion-3-reds.tsv') &&
        record.includes('2026-01-03-daily-all-abc123-reds.tsv (comparable=true)\n') &&
        record.includes('tier=fast,slow\nnew=0\n'),
    record,
);

// A promotion that published and whose records are not landed yet: its red table is on its records
// branch (`record/promotion-<n>-<sha>`) and nowhere else. The tables in the seat's own tree stop one
// promotion short, so a batch that read only its tree would compare against the table before last: a
// red the newest promotion already knows -- and listed -- would come back as new. The batch reads the
// newest table where it is, and its answer says which table and where it came from.
fs.rmSync(path.join(common, 'camel-read'), { recursive: true, force: true });
git(readMaker, ['checkout', '--quiet', '-B', 'record/promotion-5-abc123', readBase]);
write(
    readMaker,
    'internal/reports/2026-01-04-promotion-5-reds.tsv',
    '# newest: on the records branch, not on integration yet\nplan_a\tknown_red\nplan_a\tfrom_records_branch\n',
);
write(readMaker, 'internal/reports/2026-01-04-promotion-5.record.json', '{"promotion": 5, "pushed_develop_sha": "5555555555555555555555555555555555555555"}\n');
commit(readMaker, 'selfcheck: the records, on their own branch');
git(readMaker, ['push', '--quiet', 'origin', 'record/promotion-5-abc123']);
git(readMaker, ['checkout', '--quiet', 'lane/code']);
git(readSeat, ['fetch', '--quiet', 'origin', 'record/promotion-5-abc123:refs/remotes/origin/record/promotion-5-abc123']);
const fromBranch = runRead(
    [row('plan_a', 'known_red', 'fail'), row('plan_a', 'from_records_branch', 'fail'), row('plan_a', 'fine', 'pass')],
    ['--base', readBase, '--no-fetch'],
);
const fromBranchTip = fromBranch.out.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
const fromBranchRecord =
    fromBranchTip && fs.existsSync(path.join(common, 'camel-read', fromBranchTip)) ? fs.readFileSync(path.join(common, 'camel-read', fromBranchTip), 'utf8') : '';
check(
    'a red the newest promotion already listed is not new when that promotion\'s records are still on their own branch: the newest table is compared against, and the answer names it and where it came from',
    fromBranch.status === 0 &&
        fromBranch.out.includes('fast red (baseline 2026-01-04-promotion-5-reds.tsv from record/promotion-5-abc123)') &&
        fromBranchRecord.includes(
            'baseline=2026-01-04-promotion-5-reds.tsv (from record/promotion-5-abc123) and 2026-01-03-daily-all-abc123-reds.tsv (comparable=true)\n',
        ) &&
        !fromBranch.out.includes('new red'),
    `${fromBranch.out}${fromBranchRecord}`,
);

// The promotion the batch has just compared against is the newest one, not the one landed in its tree:
// the branch is not merged, so the next run must not keep using it as the newest (the rest of this file
// reads the tables its tree holds).
git(readSeat, ['update-ref', '-d', 'refs/remotes/origin/record/promotion-5-abc123']);
git(readMaker, ['push', '--quiet', 'origin', '--delete', 'record/promotion-5-abc123']);
git(readMaker, ['branch', '--quiet', '-D', 'record/promotion-5-abc123']);

// A records branch that names a newer promotion whose table cannot be read is not a table that is not
// there: the newest comparison is unavailable, which is not "no new red" (a red the tool cannot place
// must not pass). The tool stops and names the branch it could not read.
fs.rmSync(path.join(common, 'camel-read'), { recursive: true, force: true });
git(readMaker, ['checkout', '--quiet', '-B', 'record/promotion-6-empty', readBase]);
write(readMaker, 'internal/reports/2026-01-04-promotion-6-reds-extra.tsv', '# not a table name: the promotion names 6 and holds no table for it\nplan_a\tknown_red\n');
commit(readMaker, 'selfcheck: a records branch with no table in it');
git(readMaker, ['push', '--quiet', 'origin', 'record/promotion-6-empty']);
git(readMaker, ['checkout', '--quiet', 'lane/code']);
git(readSeat, ['fetch', '--quiet', 'origin', 'record/promotion-6-empty:refs/remotes/origin/record/promotion-6-empty']);
const unreadable = runRead([row('plan_a', 'known_red', 'fail')], ['--base', readBase, '--no-fetch']);
check(
    'the newest promotion\'s table being unreadable stops the tool rather than being read as "no new red"',
    unreadable.status === 2 && /the newest promotion's red table cannot be read/.test(unreadable.out) && /record\/promotion-6-empty/.test(unreadable.out),
    unreadable.out,
);
git(readSeat, ['update-ref', '-d', 'refs/remotes/origin/record/promotion-6-empty']);
git(readMaker, ['push', '--quiet', 'origin', '--delete', 'record/promotion-6-empty']);
git(readMaker, ['branch', '--quiet', '-D', 'record/promotion-6-empty']);

// One red the newest table does not list, and one that only the older table lists: both are new.
// The tool pushes nothing, writes no record, prints each with its plan, and exits 5.
const heldBefore = remoteTip();
fs.rmSync(path.join(common, 'camel-read'), { recursive: true, force: true });
const held = runRead(
    [row('plan_a', 'known_red', 'fail'), row('plan_a', 'brand_new', 'fail'), row('plan_a', 'only_in_older', 'fail'), row('plan_a', 'fine', 'pass')],
    ['--base', readBase, '--no-fetch'],
);
check('a red the newest table does not list stops the tool with its own exit code (5)', held.status === 5, held.out);
check(
    'every new red is printed with its plan, one per line, and a known red is not',
    held.out.includes('new red  plan_a  brand_new\n') && held.out.includes('new red  plan_a  only_in_older\n') && !held.out.includes('new red  plan_a  known_red'),
    held.out,
);
check(
    'a batch with new reds pushes nothing and leaves no reading record',
    remoteTip() === heldBefore && !fs.existsSync(path.join(common, 'camel-read')) && /pushed\s+no \(new reds\)/.test(held.out),
    held.out,
);

// A plan file named as a target runs its slow cases too. The reading asks for both layers, and each
// red is compared with the table that measures its layer: the fast entries with the promotion's
// table, the slow ones with the daily all-layer table, which is the only one with a slow row. A slow
// red the daily table does not list is new -- the promotion's silence about it says nothing -- and a
// slow red it lists is known.
fs.rmSync(path.join(common, 'camel-read'), { recursive: true, force: true });
const slow = runRead(
    [row('plan_a', 'known_red', 'fail'), row('plan_a', 'slow_new', 'fail', 'slow'), row('plan_a', 'slow_ok', 'pass', 'slow')],
    ['--base', readBase, '--no-fetch'],
);
check(
    'a slow-tier red the daily table does not list is new: exit 5, named, and no reading record',
    slow.status === 5 && slow.out.includes('new red  plan_a  slow_new\n') && !fs.existsSync(path.join(common, 'camel-read')),
    slow.out,
);
const slowKnown = runRead([row('plan_a', 'known_red', 'fail'), row('plan_a', 'slow_known', 'fail', 'slow')], ['--base', readBase, '--no-fetch']);
const slowKnownTip = slowKnown.out.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
const slowKnownRecord = slowKnownTip && fs.existsSync(path.join(common, 'camel-read', slowKnownTip)) ? fs.readFileSync(path.join(common, 'camel-read', slowKnownTip), 'utf8') : '';
check(
    'a slow-tier red the daily table lists is known: exit 0, and the record says both layers and both tables',
    slowKnown.status === 0 &&
        slowKnownRecord.includes('reds=2\n') &&
        slowKnownRecord.includes('tier=fast,slow\n') &&
        /^baseline=.*2026-01-02-promotion-3-reds\.tsv.*2026-01-03-daily-all-abc123-reds\.tsv \(comparable=true\)/m.test(slowKnownRecord),
    `${slowKnown.out}${slowKnownRecord}`,
);
const mixed = runRead([row('plan_a', 'slow_new', 'fail', 'slow'), row('plan_a', 'fast_new', 'fail', 'fast')], ['--base', readBase, '--no-fetch']);
check(
    'a fast red and a slow red outside their own tables are both new, and both are named',
    mixed.status === 5 && mixed.out.includes('new red  plan_a  fast_new\n') && mixed.out.includes('new red  plan_a  slow_new\n'),
    mixed.out,
);
// A red outside the table on a case whose plan declares it flaky is printed and recorded, and does
// not stop the batch; beside it, a red on a case that declares nothing is still new.
const flakyOnly = runRead([{ ...row('plan_a', 'sometimes', 'fail'), flaky: 'the scheduler crash (backlog row)' }], ['--base', readBase, '--no-fetch']);
const flakyTip = flakyOnly.out.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
const flakyRecord = flakyTip && fs.existsSync(path.join(common, 'camel-read', flakyTip)) ? fs.readFileSync(path.join(common, 'camel-read', flakyTip), 'utf8') : '';
check(
    'a red on a case declared flaky is named as flaky and recorded, and the batch is not stopped by it',
    flakyOnly.status === 0 &&
        flakyOnly.out.includes('flaky red  plan_a  sometimes  (the scheduler crash (backlog row))\n') &&
        !flakyOnly.out.includes('new red') &&
        flakyRecord.includes('flaky=plan_a/sometimes\nnew=0\n'),
    `${flakyOnly.out}${flakyRecord}`,
);
// A flaky case that passed on its second attempt is green: it is not printed as a red and the
// record does not count it.
const flakyPassed = runRead([{ ...row('plan_a', 'sometimes', 'flaky'), flaky: 'the scheduler crash (backlog row)' }], ['--base', readBase, '--no-fetch']);
const flakyPassedTip = flakyPassed.out.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
const flakyPassedRecord = flakyPassedTip && fs.existsSync(path.join(common, 'camel-read', flakyPassedTip)) ? fs.readFileSync(path.join(common, 'camel-read', flakyPassedTip), 'utf8') : '';
check(
    'a flaky case that passed on its second attempt is not a red',
    flakyPassed.status === 0 && !flakyPassed.out.includes('flaky red') && flakyPassedRecord.includes('reds=0\n'),
    `${flakyPassed.out}${flakyPassedRecord}`,
);
const flakyBeside = runRead(
    [{ ...row('plan_a', 'sometimes', 'fail'), flaky: 'the scheduler crash (backlog row)' }, row('plan_a', 'fast_new', 'fail')],
    ['--base', readBase, '--no-fetch'],
);
check(
    'beside a flaky red, a red on a case that declares nothing is new and stops the batch',
    flakyBeside.status === 5 && flakyBeside.out.includes('new red  plan_a  fast_new\n') && !flakyBeside.out.includes('new red  plan_a  sometimes'),
    flakyBeside.out,
);

// Integration moves while the batch builds. The build stub pushes a commit to the remote from the
// maker's clone, so the batch's first push is refused; a page the build does not read is merged onto
// the batch and the second push lands, while a change the build reads stops the batch.
function laneFrom(name, file, text) {
    git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
    git(readMaker, ['checkout', '--quiet', '-B', name, 'origin/integration']);
    write(readMaker, file, text);
    commit(readMaker, `selfcheck: ${file} arrives with its unit`);
    git(readMaker, ['push', '--quiet', '--force', 'origin', name]);
    git(readSeat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
}
const arrivalStub = path.join(readRoot, 'stub-arrival.mjs');
fs.writeFileSync(
    arrivalStub,
    `import { execFileSync } from 'node:child_process';\nimport fs from 'node:fs';\nimport path from 'node:path';\n` +
        `const [dir, rels] = process.argv.slice(2);\n` +
        `const g = (...a) => execFileSync('git', ['-C', dir, ...a], { encoding: 'utf8' });\n` +
        `g('fetch', '--quiet', 'origin', 'integration');\n` +
        `g('checkout', '--quiet', '-B', 'arrival', 'origin/integration');\n` +
        `for (const rel of rels.split(',')) {\n` +
        `  fs.mkdirSync(path.dirname(path.join(dir, rel)), { recursive: true });\n` +
        `  fs.writeFileSync(path.join(dir, rel), rel.includes('broken') ? 'BROKEN-LINK\\n' : 'arrived ' + Date.now() + '\\n');\n` +
        `}\n` +
        // An arrival that adds a page regenerates the table that lists the pages, as its author would.
        `if (rels.includes('docs/')) execFileSync(process.execPath, ['scripts/gen-table.mjs', 'write'], { cwd: dir });\n` +
        `g('add', '-A'); g('commit', '--quiet', '-m', 'arrival');\n` +
        `g('push', '--quiet', 'origin', 'HEAD:integration');\n` +
        // The build record camel-remote writes for the commit it built, which the hook asks for.
        `const here = (...a) => execFileSync('git', a, { encoding: 'utf8' }).trim();\n` +
        `const common = path.resolve(here('rev-parse', '--git-common-dir'));\n` +
        `fs.mkdirSync(path.join(common, 'camel-built'), { recursive: true });\n` +
        `fs.writeFileSync(path.join(common, 'camel-built', here('rev-parse', 'HEAD')), 'BUILD_EXIT=0\\n');\n`,
);
// The arrival cases push through the repository's own pre-push hook (it reads the build-input list
// from its own checkout when the pushed one has none), so the merge's shape, its trailer and the
// records it carries are judged by the same hook integration is pushed through.
git(readSeat, ['config', 'core.hooksPath', path.join(here, '..', '..', 'scripts', 'hooks')]);
function runArrival(lane, arrival, extra = []) {
    fs.writeFileSync(scenario, JSON.stringify([row('plan_a', 'known_red', 'fail')]));
    const result = spawnSync(
        process.execPath,
        [
            tool, '--seat', readSeat, '--lane', `${lane}=adds a unit; plan smoke green`,
            '--build', `node "${arrivalStub}" "${readMaker}" ${arrival}`,
            '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
            '--base', 'origin/integration', '--push', ...extra,
        ],
        { encoding: 'utf8', timeout: 120000 },
    );
    return { status: result.status ?? -1, out: `${result.stdout ?? ''}${result.stderr ?? ''}` };
}
laneFrom('lane/docs-arrives', 'src/second.cpp', 'int second() { return 2; }\n');
const docsArrive = runArrival('lane/docs-arrives', 'internal/page.md', ['--whole']);
const docsTip = remoteTip();
check(
    'a page that arrives while the batch is read: the batch is merged onto the new tip, the hook takes it, and it lands',
    docsArrive.status === 0 &&
        /pushed\s+yes/.test(docsArrive.out) &&
        /re-merging over 1 commit\(s\) that touch no build input/.test(docsArrive.out) &&
        git(readRemote, ['log', '-1', '--format=%(trailers:key=Lane-Reading,valueonly)', 'integration']).trim().startsWith('built and read at') &&
        git(readRemote, ['cat-file', '-e', `${docsTip}:internal/page.md`]) === '' &&
        git(readRemote, ['cat-file', '-e', `${docsTip}:src/second.cpp`]) === '',
    docsArrive.out,
);
const carried = fs.existsSync(path.join(common, 'camel-read', docsTip)) ? fs.readFileSync(path.join(common, 'camel-read', docsTip), 'utf8') : '';
check(
    'the reading recorded for the batch is carried to the merge that landed, and says where it was taken',
    carried.includes('new=0\n') && /carried-from=[0-9a-f]{40}\n/.test(carried) && fs.existsSync(path.join(common, 'camel-built', docsTip)),
    carried,
);
check(
    'the summary of the batch\'s reading is carried to the merge that landed as well',
    fs.existsSync(path.join(common, 'camel-read', `${docsTip}.summary.json`)),
    docsTip,
);
laneFrom('lane/source-arrives', 'src/third.cpp', 'int third() { return 3; }\n');
const sourceBefore = remoteTip();
const sourceArrive = runArrival('lane/source-arrives', 'src/arrived.cpp');
check(
    'a change the build reads that arrives meanwhile stops the batch: nothing of the batch is pushed',
    sourceArrive.status === 3 &&
        sourceArrive.out.includes('with a change a reading depends on; run the batch again from the new tip') &&
        !git(readRemote, ['log', '--format=%s', `${sourceBefore}..integration`]).includes('lane/source-arrives'),
    sourceArrive.out,
);

// Pages and the table generated from them arrive together: the batch (which holds a page of its own, so
// the table on the merged tree is stale) is merged on, the table is regenerated in the landing merge,
// the cheap checks pass, and it is pushed without a new reading.
laneFrom('lane/pages', 'docs/lane.md', 'the batch page\n');
const pagesArrive = runArrival('lane/pages', 'docs/guide.md,internal/note.md', ['--whole']);
const pagesTip = remoteTip();
check(
    'pages and their generated table arrive meanwhile: the batch is merged on, the table regenerated, the checks pass, it lands',
    pagesArrive.status === 0 &&
        /pushed\s+yes/.test(pagesArrive.out) &&
        /re-merging over 1 commit\(s\)/.test(pagesArrive.out) &&
        git(readRemote, ['show', `${pagesTip}:test/selection/coverage-table.json`]).includes('"guide.md","lane.md"'),
    pagesArrive.out,
);
// A page that breaks the link check stops it.
laneFrom('lane/links', 'docs/mine.md', 'the batch page\n');
const linksBefore = remoteTip();
const linksArrive = runArrival('lane/links', 'docs/broken.md');
check(
    'a page that arrives meanwhile and fails the link check: the push is refused and nothing of the batch lands',
    linksArrive.status === 3 &&
        linksArrive.out.includes('fails a cheap check') &&
        !git(readRemote, ['log', '--format=%s', `${linksBefore}..integration`]).includes('lane/links'),
    linksArrive.out,
);
// A plan that arrives meanwhile is a change the reading depends on.
laneFrom('lane/plans', 'src/fourth.cpp', 'int fourth() { return 4; }\n');
const plansArrive = runArrival('lane/plans', 'test/plans/arrived.toml');
check(
    'a plan that arrives meanwhile stops the batch as before',
    plansArrive.status === 3 && plansArrive.out.includes('with a change a reading depends on'),
    plansArrive.out,
);

// A page that arrives meanwhile and conflicts with the batch's own change to it is refused, not forced.
// A batch of pages and records builds nothing and reads nothing, so nothing of the batch runs while it
// runs: the arrival is pushed before the batch starts, the batch's push from the moved tip is refused,
// and the re-merge it would need conflicts -- which is a refusal, not a force.
laneFrom('lane/conflict', 'internal/contested.md', 'the batch side\n');
const conflictBefore = remoteTip();
const conflictArrival = spawnSync(process.execPath, [arrivalStub, readMaker, 'internal/contested.md'], { encoding: 'utf8', timeout: 60000 });
const conflictPush = spawnSync(
    process.execPath,
    [
        tool, '--seat', readSeat, '--lane', 'lane/conflict=adds a unit; plan smoke green',
        '--build', 'node -e 0', '--base', 'origin/integration', '--no-fetch', '--push',
    ],
    { encoding: 'utf8', timeout: 120000 },
);
const conflictArrive = { status: conflictPush.status ?? -1, out: `${conflictPush.stdout ?? ''}${conflictPush.stderr ?? ''}` };
check(
    'a page that arrives meanwhile and conflicts with the batch: the push is refused and nothing of the batch lands',
    conflictArrival.status === 0 &&
        conflictArrive.status === 3 &&
        conflictArrive.out.includes('the batch does not merge onto') &&
        !git(readRemote, ['log', '--format=%s', `${conflictBefore}..integration`]).includes('lane/conflict'),
    `${conflictArrival.stdout || ''}${conflictArrival.stderr || ''}\n${conflictArrive.stdout || ''}${conflictArrive.stderr || ''}`,
);

// A batch that changes cases and no path the build reads is read through the plans the selector maps
// it to, asked against the tip the batch started from.
laneFrom('lane/cases-only', 'test/cases/new_case.cml', 'func main() { println(1) }\n');
for (const file of [readLog, selectLog]) fs.rmSync(file, { force: true });
fs.writeFileSync(scenario, JSON.stringify([row('plan_a', 'known_red', 'fail')]));
const casesBase = git(readRemote, ['rev-parse', 'integration']);
const casesOnly = spawnSync(
    process.execPath,
    [
        tool, '--seat', readSeat, '--lane', 'lane/cases-only=adds a case; its plan green',
        '--build', 'node -e "process.exit(0)"',
        '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
        '--base', 'origin/integration',
    ],
    { encoding: 'utf8', timeout: 120000 },
);
check(
    'a batch that changes only cases is read through the selector\'s plans, relative to the seat, asked against its starting tip',
    (casesOnly.status ?? -1) === 0 &&
        fs.existsSync(readLog) && fs.readFileSync(readLog, 'utf8').trim() === 'test/plans/smoke,test/plans/feat/compile|fvm' &&
        fs.existsSync(selectLog) && fs.readFileSync(selectLog, 'utf8').trim() === `--changed --list base=${casesBase}`,
    `${casesOnly.stdout ?? ''}${casesOnly.stderr ?? ''}${fs.existsSync(selectLog) ? fs.readFileSync(selectLog, 'utf8') : ''}`,
);

// Stacked batches: batch N is built and read but not pushed; batch N+1 is built and read on N's tip
// and pushes only once integration contains it. The build stub records the build as camel-remote
// does, so both pushes go through the repository's own pre-push hook.
const builtStub = path.join(readRoot, 'stub-built.mjs');
fs.writeFileSync(
    builtStub,
    `import { execFileSync } from 'node:child_process';\nimport fs from 'node:fs';\nimport path from 'node:path';\n` +
        `const here = (...a) => execFileSync('git', a, { encoding: 'utf8' }).trim();\n` +
        `const common = path.resolve(here('rev-parse', '--git-common-dir'));\n` +
        `fs.mkdirSync(path.join(common, 'camel-built'), { recursive: true });\n` +
        `fs.writeFileSync(path.join(common, 'camel-built', here('rev-parse', 'HEAD')), 'BUILD_EXIT=0\\n');\n`,
);
const runStack = (lane, extra) => {
    fs.writeFileSync(scenario, JSON.stringify([row('plan_a', 'known_red', 'fail')]));
    const result = spawnSync(
        process.execPath,
        [
            tool, '--seat', readSeat, '--lane', `${lane}=adds a unit; plan smoke green`,
            '--build', `node "${builtStub}"`,
            '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
            '--base', 'origin/integration', ...extra,
        ],
        { encoding: 'utf8', timeout: 120000 },
    );
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
    return { status: result.status ?? -1, out, result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null };
};
laneFrom('lane/stack-first', 'src/stack_first.cpp', 'int stack_first() { return 1; }\n');
const stackFirst = runStack('lane/stack-first', []);
const firstTip = stackFirst.result && stackFirst.result.tip;
laneFrom('lane/stack-second', 'src/stack_second.cpp', 'int stack_second() { return 2; }\n');
const beforeStack = remoteTip();
const notYet = runStack('lane/stack-second', ['--stack-on', firstTip || 'missing', '--push', '--stack-wait', '2', '--stack-poll', '1']);
check(
    'a stacked batch whose base has not landed waits, then pushes nothing and exits 6',
    stackFirst.status === 0 && Boolean(firstTip) && notYet.status === 6 && remoteTip() === beforeStack &&
        notYet.out.includes('did not reach integration within 2 s'),
    `${stackFirst.out}${notYet.out}`,
);
const firstLanded = spawnSync('git', ['-C', readSeat, 'push', 'origin', `${firstTip}:refs/heads/integration`], { encoding: 'utf8' });
const stacked = runStack('lane/stack-second', ['--stack-on', firstTip || 'missing', '--push', '--stack-wait', '30', '--stack-poll', '1']);
const stackedTip = remoteTip();
check(
    'once the batch under it is on integration, the stacked batch pushes on top of it through the hook',
    firstLanded.status === 0 && stacked.status === 0 && /pushed\s+yes/.test(stacked.out) &&
        git(readRemote, ['rev-parse', `${stackedTip}^1`]) === firstTip &&
        git(readRemote, ['cat-file', '-e', `${stackedTip}:src/stack_second.cpp`]) === '' &&
        stacked.result && stacked.result.stackedOn === firstTip,
    `${firstLanded.stdout ?? ''}${firstLanded.stderr ?? ''}${stacked.out}`,
);

// A lane whose added lines carry a process trace is dropped before the build, with the line the
// repository's own checker found; a clean lane beside it is merged. The seat gets the checker the
// way a real one has it: as a file of the integration tip.
git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
git(readMaker, ['checkout', '--quiet', '-B', 'with-checker', 'origin/integration']);
write(readMaker, 'scripts/check-process-traces.mjs', fs.readFileSync(path.resolve(here, '..', '..', 'scripts', 'check-process-traces.mjs'), 'utf8'));
commit(readMaker, 'the tip carries the process-trace checker');
git(readMaker, ['push', '--quiet', 'origin', 'with-checker:integration']);
// The branch name is joined here so that this file holds no lane name of its own.
laneFrom('lane/traced', 'src/trace.cpp', `// see ${'lane'}/some-branch for why\nint traced() { return 1; }\n`);
laneFrom('lane/untraced', 'src/untraced.cpp', 'int untraced() { return 1; }\n');
const traced = spawnSync(
    process.execPath,
    [
        tool, '--seat', readSeat,
        '--lane', 'lane/traced=adds a unit with a comment naming a lane',
        '--lane', 'lane/untraced=adds a unit with no comment',
        '--build', `node "${builtStub}"`,
        '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
        '--base', 'origin/integration',
    ],
    { encoding: 'utf8', timeout: 120000 },
);
const tracedOut = `${traced.stdout ?? ''}${traced.stderr ?? ''}`;
const tracedLine = tracedOut.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
const tracedResult = tracedLine ? JSON.parse(tracedLine.slice('MERGE_BATCH_RESULT '.length)) : null;
const tracedSkip = tracedResult && tracedResult.skipped.find((one) => one.branch === 'lane/traced');
check(
    'a lane whose added lines carry a process trace is skipped before the build with the hook\'s reason and the line, and the clean lane is merged',
    (traced.status ?? -1) === 0 && tracedResult && names(tracedResult.merged) === 'lane/untraced' &&
        tracedSkip && tracedSkip.reason.includes('process traces, which the pre-push hook refuses') &&
        /src[\\/]trace\.cpp:1/.test(tracedSkip.reason) && !tracedOut.includes('could not read'),
    tracedOut,
);
const tracedTip = tracedOut.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
const tracedSummary = tracedTip ? path.join(common, 'camel-read', `${tracedTip}.summary.json`) : '';
check(
    'a reading of the selected plans leaves no summary beside its record: only a whole-layer reading can stand in for a promotion\'s',
    tracedTip && fs.existsSync(path.join(common, 'camel-read', tracedTip)) && !fs.existsSync(tracedSummary),
    tracedOut,
);

// --whole reads the whole layer on every back end, records scope=whole, and keeps the summary.
laneFrom('lane/whole', 'src/whole.cpp', 'int whole() { return 1; }\n');
for (const file of [readLog, selectLog]) fs.rmSync(file, { force: true });
fs.writeFileSync(scenario, JSON.stringify([row('plan_a', 'known_red', 'fail')]));
const wholeRun = spawnSync(
    process.execPath,
    [
        tool, '--seat', readSeat, '--lane', 'lane/whole=adds a unit',
        '--build', `node "${builtStub}"`,
        '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
        '--base', 'origin/integration', '--whole',
    ],
    { encoding: 'utf8', timeout: 120000 },
);
const wholeOut = `${wholeRun.stdout ?? ''}${wholeRun.stderr ?? ''}`;
const wholeTip = wholeOut.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
const wholeRecord = wholeTip && fs.existsSync(path.join(common, 'camel-read', wholeTip)) ? fs.readFileSync(path.join(common, 'camel-read', wholeTip), 'utf8') : '';
check(
    '--whole reads test/plans on the batch\'s back ends, records scope=whole and keeps the summary for a promotion',
    wholeRun.status === 0 && fs.readFileSync(readLog, 'utf8').trim() === 'test/plans|fvm' && !fs.existsSync(selectLog) &&
        wholeRecord.startsWith('scope=whole\nplans=test/plans\nbackends=fvm\n') &&
        fs.existsSync(path.join(common, 'camel-read', `${wholeTip}.summary.json`)),
    `${wholeOut}${wholeRecord}`,
);

// A batch that touches the source of a back end reads that back end as well: the list is the selector's
// own answer, handed to the plan run unchanged and written into the record.
laneFrom('lane/jit-source', 'src/stdlib/std/fvm/jit/touched.cpp', 'int touched() { return 1; }\n');
process.env.STUB_BACKENDS = 'fvm,jit';
for (const file of [readLog, selectLog]) fs.rmSync(file, { force: true });
const jitRun = spawnSync(
    process.execPath,
    [
        tool, '--seat', readSeat, '--lane', 'lane/jit-source=changes the jit',
        '--build', `node "${builtStub}"`,
        '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
        '--base', 'origin/integration',
    ],
    { encoding: 'utf8', timeout: 120000 },
);
delete process.env.STUB_BACKENDS;
const jitOut = `${jitRun.stdout ?? ''}${jitRun.stderr ?? ''}`;
const jitTip = jitOut.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
const jitRecord = jitTip && fs.existsSync(path.join(common, 'camel-read', jitTip)) ? fs.readFileSync(path.join(common, 'camel-read', jitTip), 'utf8') : '';
check(
    'the back ends the selector names for the batch reach the plan run and the record',
    jitRun.status === 0 && fs.readFileSync(readLog, 'utf8').trim().endsWith('|fvm,jit') && jitRecord.includes('backends=fvm,jit\n'),
    `${jitOut}${jitRecord}`,
);

// The selection file's own answer: the always-read back ends, plus one for each source group touched.
const { backendsForChanges } = await import('../runner.mjs');
const always = backendsForChanges(['src/kernel/core/mm/gc.cpp']);
const withJit = backendsForChanges(['src/stdlib/std/fvm/jit/emit.cpp']);
const withPrl = backendsForChanges(['src/stdlib/std/prl/pool.cpp', 'test/cases/x.cml']);
check(
    'a change to no back end source reads fvm; one under the jit or the parallel scheduler adds that back end',
    always?.join() === 'fvm' && withJit?.join() === 'fvm,jit' && withPrl?.join() === 'fvm,prl',
    JSON.stringify([always, withJit, withPrl]),
);

// A lane handed in on the integration tip it was read on: the merge has the lane tip's tree, the
// lane's own record (camel-read/<sha>.lane) names that tree, and the batch builds and reads nothing.
// The record is written the way the runner writes it; what varies is what the batch must decide.
const { writeLaneRecord } = await import('../../scripts/lib/own-reading.mjs');
const sameBuildLog = path.join(readRoot, 'same-builds.log');
const sameBuildStub = path.join(readRoot, 'stub-same-build.mjs');
// Counts its builds, and records each as camel-remote does so the pushes go through the pre-push hook.
fs.writeFileSync(
    sameBuildStub,
    `import { execFileSync } from 'node:child_process';\nimport fs from 'node:fs';\nimport path from 'node:path';\n` +
        `fs.appendFileSync(${JSON.stringify(sameBuildLog)}, 'build\\n');\n` +
        `const here = (...a) => execFileSync('git', a, { encoding: 'utf8' }).trim();\n` +
        `const common = path.resolve(here('rev-parse', '--git-common-dir'));\n` +
        `fs.mkdirSync(path.join(common, 'camel-built'), { recursive: true });\n` +
        `fs.writeFileSync(path.join(common, 'camel-built', here('rev-parse', 'HEAD')), 'BUILD_EXIT=0\\n');\n`,
);
function sameLane(name, from) {
    git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
    git(readMaker, ['checkout', '--quiet', '-B', name, from ?? 'origin/integration']);
    write(readMaker, `src/${name.replace('/', '_')}.cpp`, 'int f() { return 1; }\n');
    commit(readMaker, 'selfcheck: one source file and the record of its reading');
    git(readMaker, ['push', '--quiet', '--force', 'origin', name]);
    git(readSeat, ['fetch', '--quiet', 'origin', `+${name}:${name}`]);
    return git(readSeat, ['rev-parse', name]);
}
function sameRecord(sha, over = {}, built = true) {
    writeLaneRecord(common, {
        commit: sha,
        tree: git(readSeat, ['rev-parse', `${sha}^{tree}`]),
        mode: 'named',
        base: '',
        cases: 'whole',
        dirty: 0,
        plans: ['test/plans/smoke', 'test/plans/feat'],
        backends: ['fvm', 'nvm'],
        tier: 'fast,slow',
        total: 10,
        pass: 9,
        fail: 1,
        reds: [{ plan: 'plan_a', test: 'known_red', plan_path: 'test/plans/feat/compile.plan.toml', flaky: '' }],
        ...over,
    });
    fs.mkdirSync(path.join(common, 'camel-built'), { recursive: true });
    if (built) fs.writeFileSync(path.join(common, 'camel-built', sha), 'release 2026-01-01T00:00:00Z\n');
}
function runSame(name, sha) {
    fs.writeFileSync(scenario, JSON.stringify([row('plan_a', 'known_red', 'fail'), row('plan_a', 'fine', 'pass')]));
    for (const file of [readLog, selectLog, sameBuildLog]) fs.rmSync(file, { force: true });
    const result = spawnSync(
        process.execPath,
        [
            tool, '--seat', readSeat, '--lane', `${name}@${sha}=adds a unit; plans green`,
            '--build', `node "${sameBuildStub}"`,
            '--read', `node "${readStub}" "{seat}" {plans} "{backends}"`,
            '--base', 'origin/integration', '--push',
        ],
        { encoding: 'utf8', timeout: 120000 },
    );
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    const tip = out.split('\n').find((one) => one.startsWith('  tip '))?.trim().split(/\s+/)[1];
    const builds = fs.existsSync(sameBuildLog) ? fs.readFileSync(sameBuildLog, 'utf8').split('\n').filter(Boolean).length : 0;
    return { status: result.status ?? -1, out, tip, builds, read: fs.existsSync(readLog) };
}

const sameA = sameLane('lane/same-a');
sameRecord(sameA);
const sameBefore = remoteTip();
const sameRun = runSame('lane/same-a', sameA);
const sameTree = git(readSeat, ['rev-parse', `${sameA}^{tree}`]);
check(
    'a lane whose merge has its own tip\'s tree, read on that tree with a record that covers the merge, is neither built nor read again and is pushed',
    sameRun.status === 0 && sameRun.builds === 0 && !sameRun.read && sameRun.tip && remoteTip() === sameRun.tip && remoteTip() !== sameBefore,
    sameRun.out,
);
check(
    'the summary says the reading is the lane\'s own on that tree, and the merge tree is the lane tip\'s',
    sameRun.out.includes(`the lane's own, on the same tree ${sameTree}`) && git(readSeat, ['rev-parse', `${sameRun.tip}^{tree}`]) === sameTree,
    sameRun.out,
);
const sameRead = fs.existsSync(path.join(common, 'camel-read', sameRun.tip ?? 'none')) ? fs.readFileSync(path.join(common, 'camel-read', sameRun.tip), 'utf8') : '';
const sameBuilt = fs.existsSync(path.join(common, 'camel-built', sameRun.tip ?? 'none')) ? fs.readFileSync(path.join(common, 'camel-built', sameRun.tip), 'utf8') : '';
check(
    'the build and reading records the hook asks for are written on the merge commit, naming where they came from',
    sameRead.includes(
        'baseline=2026-01-02-promotion-3-reds.tsv (from the seat tree) and 2026-01-03-daily-all-abc123-reds.tsv (comparable=true)\n',
    ) && sameRead.includes(`same-tree-as=${sameA}\n`) && sameRead.includes('new=0\n') && sameBuilt.includes(`carried-from=${sameA}\n`),
    `${sameRead}${sameBuilt}`,
);

// The record read fewer plans than the merge's selection names: the merge is built and read as before.
const sameB = sameLane('lane/same-b');
sameRecord(sameB, { plans: ['test/plans/smoke'] });
const shortRun = runSame('lane/same-b', sameB);
check(
    'a record whose plans do not cover the merge\'s selection is not used: the merge is built and read, and the line says what was missing',
    shortRun.status === 0 && shortRun.builds === 1 && shortRun.read && shortRun.out.includes('the lane\'s own reading is not used (it did not read test/plans/feat/compile)'),
    shortRun.out,
);
const sameC = sameLane('lane/same-c');
sameRecord(sameC, { backends: ['nvm'] });
const backendRun = runSame('lane/same-c', sameC);
check(
    'a record that read other back ends than the merge reads is not used',
    backendRun.status === 0 && backendRun.builds === 1 && backendRun.read && backendRun.out.includes('it did not read the back end(s) fvm'),
    backendRun.out,
);
const sameD = sameLane('lane/same-d');
sameRecord(sameD, { cases: 'narrowed', mode: 'changed', base: 'origin/integration' });
const narrowRun = runSame('lane/same-d', sameD);
check(
    'a record of a case list that ran only some cases of the plans is not used',
    narrowRun.status === 0 && narrowRun.builds === 1 && narrowRun.read && narrowRun.out.includes('it ran only some cases'),
    narrowRun.out,
);
const sameE = sameLane('lane/same-e');
sameRecord(sameE, { tier: 'slow' });
const tierRun = runSame('lane/same-e', sameE);
check(
    'a record of another layer is not used',
    tierRun.status === 0 && tierRun.builds === 1 && tierRun.read && tierRun.out.includes('it read the slow layer'),
    tierRun.out,
);
const sameF = sameLane('lane/same-f');
sameRecord(sameF, {}, false);
const unbuiltRun = runSame('lane/same-f', sameF);
check(
    'a batch that reaches the build with no build record for the lane tip is built and read',
    unbuiltRun.status === 0 && unbuiltRun.builds === 1 && unbuiltRun.read && unbuiltRun.out.includes('no build record stands for the lane tip'),
    unbuiltRun.out,
);

// The selection `node scripts/test.js --as-merge` reads is the one the merge seat asks for: the plans
// `--changed --list` names and the back ends `--list-backends` names, for the same base.
{
    const repo = path.resolve(here, '..', '..');
    const env = { ...process.env, CAMEL_TEST_BASE: 'HEAD~1' };
    const ask = (...args) => spawnSync(process.execPath, [path.join(repo, 'scripts', 'test.js'), ...args], { cwd: repo, env, encoding: 'utf8' });
    const asMerge = ask('--as-merge', '--list');
    const plans = ask('--changed', '--list');
    const backends = ask('--changed', '--list-backends');
    const lines = (text) => text.split(/\r?\n/).map((one) => one.trim()).filter(Boolean);
    // The selector's plans, and the AST record's plan when a .cml the record covers changed: the merge seat's own function.
    const { selectedPlans } = await import('../../scripts/lib/merge-selection.mjs');
    const wantPlans = selectedPlans(repo, git(repo, ['rev-parse', 'HEAD~1']));
    const wantBackends = lines(backends.stdout).filter((one) => !one.startsWith('['));
    const gotLines = lines(asMerge.stdout);
    const gotBackends = gotLines.filter((one) => one.startsWith('backends: ')).map((one) => one.slice('backends: '.length));
    check(
        '--as-merge selects the plans and the back ends the merge seat asks for, item for item',
        asMerge.status === 0 && plans.status === 0 && backends.status === 0 &&
            JSON.stringify(gotLines.filter((one) => !one.startsWith('backends: '))) === JSON.stringify([...new Set(wantPlans)]) &&
            gotBackends[0] === (wantBackends[0]?.startsWith('(') ? 'all' : [...new Set(wantBackends)].join(',')),
        `${asMerge.stdout}${asMerge.stderr}|${plans.stdout}|${backends.stdout}`,
    );
}
{
    const repo = path.resolve(here, '..', '..');
    const unknown = spawnSync(process.execPath, [path.join(repo, 'scripts', 'test.js'), '--as-merge', '--list'], {
        cwd: repo,
        env: { ...process.env, CAMEL_TEST_BASE: 'no-such-integration-tip' },
        encoding: 'utf8',
    });
    check(
        '--as-merge with a base it cannot read says to fetch and rebase, and selects nothing',
        unknown.status === 2 && unknown.stderr.includes('fetch it and rebase onto it first') && unknown.stdout.trim() === '',
        `${unknown.stdout}${unknown.stderr}`,
    );
}
// A record written by an --as-merge run (mode=merge, its base the tip it was rebased on) is read like any other.
const sameMerge = sameLane('lane/same-merge');
sameRecord(sameMerge, { mode: 'merge', base: git(readSeat, ['rev-parse', 'origin/integration']) });
const mergeModeRun = runSame('lane/same-merge', sameMerge);
check(
    'a record written by an --as-merge run takes the fast path when the tree is the same',
    mergeModeRun.status === 0 && mergeModeRun.builds === 0 && !mergeModeRun.read && mergeModeRun.out.includes("the lane's own, on the same tree"),
    mergeModeRun.out,
);

const sameDirty = sameLane('lane/same-dirty');
sameRecord(sameDirty, { dirty: 14 });
const dirtyRun = runSame('lane/same-dirty', sameDirty);
check(
    'a record of a checkout that was not clean when the run began is not used, and the line says so',
    dirtyRun.status === 0 && dirtyRun.builds === 1 && dirtyRun.read && dirtyRun.out.includes('was not clean when the run began (dirty=14)'),
    dirtyRun.out,
);

// The merge's tree is not the lane tip's: integration gained a page after the lane was cut.
git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
const staleFromTip = git(readMaker, ['rev-parse', 'origin/integration']);
const sameG = sameLane('lane/same-g', staleFromTip);
sameRecord(sameG);
git(readMaker, ['checkout', '--quiet', '-B', 'integration', 'origin/integration']);
write(readMaker, 'src/moved.cpp', 'int moved() { return 1; }\n');
commit(readMaker, 'integration gains a source file');
git(readMaker, ['push', '--quiet', 'origin', 'integration']);
const staleRun = runSame('lane/same-g', sameG);
check(
    'a lane whose merge does not have its own tip\'s tree is built and read, and its record is not used',
    staleRun.status === 0 && staleRun.builds === 1 && staleRun.read && staleRun.out.includes('is not the lane tip\'s') && !staleRun.out.includes('the lane\'s own, on the same tree'),
    staleRun.out,
);

// Integration moved after the lane was read: the merge tree differs from the lane's by what arrived.
// Pages and records that no build, case or tool reads leave the reading standing; anything they do
// read does not.
function movedAfter(file, text) {
    git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
    git(readMaker, ['checkout', '--quiet', '-B', 'integration', 'origin/integration']);
    write(readMaker, file, text);
    commit(readMaker, `integration gains ${file}`);
    git(readMaker, ['push', '--quiet', 'origin', 'integration']);
}
const pageLane = sameLane('lane/same-page');
sameRecord(pageLane);
movedAfter('internal/note.md', 'a record that landed after the lane was read\n');
const pageRun = runSame('lane/same-page', pageLane);
check(
    'a merge that differs from the lane\'s tree only in internal records uses the lane\'s reading, says so, and is pushed',
    pageRun.status === 0 && pageRun.builds === 0 && !pageRun.read && pageRun.tip && remoteTip() === pageRun.tip &&
        pageRun.out.includes(`the lane's own, tree ${git(readSeat, ['rev-parse', `${pageLane}^{tree}`])}; the merge adds only pages and records`),
    pageRun.out,
);
const srcLane = sameLane('lane/same-src');
sameRecord(srcLane);
movedAfter('src/arrived.cpp', 'int arrived() { return 2; }\n');
const srcRun = runSame('lane/same-src', srcLane);
check(
    'a merge that differs from the lane\'s tree in a source file is built and read as usual',
    srcRun.status === 0 && srcRun.builds === 1 && srcRun.read && srcRun.out.includes('the difference reaches the build (src/arrived.cpp)'),
    srcRun.out,
);
const toolLane = sameLane('lane/same-tool');
sameRecord(toolLane);
movedAfter('scripts/arrived-tool.mjs', 'export {}\n');
const toolRun = runSame('lane/same-tool', toolLane);
check(
    'a merge that differs from the lane\'s tree in a script is built and read as usual',
    toolRun.status === 0 && toolRun.builds === 1 && toolRun.read && toolRun.out.includes('the difference reaches the cases or the tools (scripts/arrived-tool.mjs)'),
    toolRun.out,
);

// The AST record covers every `.cml` outside internal/, so a lane that only adds one under benchmarks/
// changes what the cases read; a text file there, or a `.cml` under internal/, changes nothing a reading reads.
{
    const scope = await import('../../scripts/lib/reading-scope.mjs');
    check(
        'a .cml outside internal/ is in the AST record\'s scope wherever it lives; a .txt, internal/ and a skipped directory are not',
        scope.inAstScope('benchmarks/rq3/x.cml') && scope.inAstScope('src/stdlib/std.cml') && !scope.inAstScope('benchmarks/x.txt') &&
            !scope.inAstScope('internal/x.cml') && !scope.inAstScope('out/x.cml') && !scope.inAstScope('benchmarks/out_lr1/x.cml'),
        '',
    );
    check(
        'adding benchmarks/x.cml reaches the cases and is not a cheap arrival; benchmarks/x.txt and internal/x.cml reach nothing',
        scope.reachesCases(['benchmarks/x.cml']) && scope.arrivalClass(['benchmarks/x.cml']) === 'read' &&
            !scope.reachesCases(['benchmarks/x.txt']) && !scope.reachesCases(['internal/x.cml']) && scope.arrivalClass(['internal/x.cml']) === 'cheap',
        `${scope.arrivalClass(['benchmarks/x.cml'])} ${scope.arrivalClass(['benchmarks/x.txt'])} ${scope.arrivalClass(['internal/x.cml'])}`,
    );
}
function fileLane(name, rel, text = 'let x = 1\n') {
    git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
    git(readMaker, ['checkout', '--quiet', '-B', name, 'origin/integration']);
    write(readMaker, rel, text);
    commit(readMaker, `add ${rel}`);
    git(readMaker, ['push', '--quiet', '--force', 'origin', name]);
    git(readSeat, ['fetch', '--quiet', 'origin', `+${name}:${name}`]);
    return git(readSeat, ['rev-parse', name]);
}
const astLane = fileLane('lane/ast-cml', 'benchmarks/rq3/x.cml');
const astRun = runSame('lane/ast-cml', astLane);
check(
    'a lane that only adds benchmarks/x.cml is read (which plans is the selector\'s answer, held by selection-ast-scope.test.mjs)',
    astRun.status === 0 && astRun.read && !astRun.out.includes('not needed'),
    `${astRun.out}${fs.existsSync(readLog) ? fs.readFileSync(readLog, 'utf8') : ''}`,
);
const txtLane = fileLane('lane/ast-txt', 'benchmarks/rq3/x.txt');
const txtRun = runSame('lane/ast-txt', txtLane);
check(
    'a lane that only adds benchmarks/x.txt is judged as before: no reading',
    txtRun.status === 0 && !txtRun.read && txtRun.out.includes('not needed'),
    txtRun.out,
);
const intLane = fileLane('lane/ast-internal', 'internal/notes/x.cml');
const intRun = runSame('lane/ast-internal', intLane);
check(
    'a lane that only adds internal/x.cml is judged as before: no reading',
    intRun.status === 0 && !intRun.read && intRun.out.includes('not needed'),
    intRun.out,
);
// The ratchet on plan files is read as a delta: what the merged tree has that the batch's starting tip does
// not. The stand-in check prints a finding for every plan file holding MISSING_KIND, in the real check's
// --report-only format, and works on the checkout --root names.
movedAfter(
    'test/tools/check-plan-fields.mjs',
    [
        "import fs from 'node:fs';",
        "import path from 'node:path';",
        "const at = process.argv.indexOf('--root');",
        "const root = at > 0 ? process.argv[at + 1] : process.cwd();",
        'const walk = (d) => fs.readdirSync(d, { withFileTypes: true }).flatMap((e) => (e.isDirectory() ? walk(path.join(d, e.name)) : [path.join(d, e.name)]));',
        "const dir = path.join(root, 'test', 'plans');",
        "const bad = fs.existsSync(dir) ? walk(dir).filter((f) => fs.readFileSync(f, 'utf8').includes('MISSING_KIND')) : [];",
        "for (const file of bad.sort()) console.log('plan-field ' + path.relative(root, file).split(path.sep).join('/') + ':2 entry [<none>] kind-unread kind (no kind)');",
        "console.log('plan-fields fields=31 findings=' + bad.length + ' mode=report');",
        '',
    ].join('\n'),
);
const badPlan = fileLane('lane/plan-bad', 'test/plans/probe/bad.plan.toml', 'name = "x"\nMISSING_KIND\n');
const badBefore = remoteTip();
const badRun = runSame('lane/plan-bad', badPlan);
check(
    'a batch that adds a finding the starting tip does not have (0 -> 1) is stopped before the push',
    badRun.status === 2 && remoteTip() === badBefore && badRun.out.includes('the plan-field check found 1 entry the batch adds') && badRun.out.includes('test/plans/probe/bad.plan.toml'),
    badRun.out,
);
const goodPlan = fileLane('lane/plan-good', 'test/plans/probe/good.plan.toml', 'name = "x"\n');
const goodRun = runSame('lane/plan-good', goodPlan);
check('a batch that changes a plan and adds no finding goes through, with the delta read', goodRun.status === 0 && goodRun.out.includes('0 finding(s) the batch adds'), goodRun.out);

// The tip carries two findings of its own (nobody's batch): a batch that changes another plan adds none.
git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
git(readMaker, ['checkout', '--quiet', '-B', 'integration', 'origin/integration']);
write(readMaker, 'test/plans/probe/old-one.plan.toml', 'name = "x"\nMISSING_KIND\n');
write(readMaker, 'test/plans/probe/old-two.plan.toml', 'name = "x"\nMISSING_KIND\n');
commit(readMaker, 'the tip carries two findings');
git(readMaker, ['push', '--quiet', 'origin', 'integration']);
const stillTwo = fileLane('lane/plan-two', 'test/plans/probe/other.plan.toml', 'name = "x"\n');
const stillTwoRun = runSame('lane/plan-two', stillTwo);
check('2 findings on the tip and 2 after the batch: not the batch\'s, it goes through', stillTwoRun.status === 0 && stillTwoRun.out.includes('0 finding(s) the batch adds'), stillTwoRun.out);
git(readMaker, ['fetch', '--quiet', 'origin', 'integration']);
git(readMaker, ['checkout', '--quiet', '-B', 'lane/plan-fix', 'origin/integration']);
fs.rmSync(path.join(readMaker, 'test/plans/probe/old-one.plan.toml'));
commit(readMaker, 'fix one of the findings');
git(readMaker, ['push', '--quiet', '--force', 'origin', 'lane/plan-fix']);
git(readSeat, ['fetch', '--quiet', 'origin', '+lane/plan-fix:lane/plan-fix']);
const fixRun = runSame('lane/plan-fix', git(readSeat, ['rev-parse', 'lane/plan-fix']));
check('2 findings on the tip and 1 after the batch fixes one: goes through', fixRun.status === 0 && fixRun.out.includes('0 finding(s) the batch adds'), fixRun.out);
const worseLane = fileLane('lane/plan-worse', 'test/plans/probe/bad3.plan.toml', 'name = "x"\nMISSING_KIND\n');
const worseBefore = remoteTip();
const worseRun = runSame('lane/plan-worse', worseLane);
check('1 finding on the tip and 2 after the batch: the one it adds stops it', worseRun.status === 2 && remoteTip() === worseBefore && worseRun.out.includes('found 1 entry the batch adds'), worseRun.out);

// A red in the lane's own reading that the newest promotion does not list stops the merge as a read of its own would.
const sameH = sameLane('lane/same-h');
sameRecord(sameH, { reds: [{ plan: 'plan_a', test: 'brand_new', plan_path: 'test/plans/feat/compile.plan.toml', flaky: '' }] });
const redBefore = remoteTip();
const redRun = runSame('lane/same-h', sameH);
check(
    'a new red in the lane\'s own reading is printed with its plan, exits 5, builds nothing and pushes nothing',
    redRun.status === 5 && redRun.builds === 0 && !redRun.read && remoteTip() === redBefore && redRun.out.includes('new red  plan_a  brand_new\n') && /pushed\s+no \(new reds\)/.test(redRun.out) &&
        !fs.existsSync(path.join(common, 'camel-read', redRun.tip ?? 'none')),
    redRun.out,
);

// A summary.json fetched back from another machine carries the record of the tree its run read;
// scripts/own-reading.mjs writes it into this repository's git directory, and refuses one whose
// commit or tree is not this repository's.
{
    const cli = path.resolve(here, '..', '..', 'scripts', 'own-reading.mjs');
    const fetchedSummary = path.join(readRoot, 'fetched-summary.json');
    const recordOf = (over) => ({
        commit: sameA, tree: sameTree, mode: 'named', base: '', cases: 'whole', dirty: 0, plans: ['test/plans/smoke'],
        backends: null, tier: 'fast', total: 1, pass: 1, fail: 0, reds: [], ...over,
    });
    const viaCli = (reading_record) => {
        fs.writeFileSync(fetchedSummary, JSON.stringify({ reading_record }));
        return spawnSync(process.execPath, [cli, fetchedSummary, '--repo', readSeat], { encoding: 'utf8' });
    };
    fs.rmSync(path.join(common, 'camel-read', `${sameA}.lane`), { force: true });
    const written = viaCli(recordOf({}));
    check(
        'a fetched summary\'s reading record is written into the repository\'s git directory under the commit it names',
        written.status === 0 && fs.existsSync(path.join(common, 'camel-read', `${sameA}.lane`)),
        `${written.stdout}${written.stderr}`,
    );
    const wrongTree = viaCli(recordOf({ tree: sameB ? git(readSeat, ['rev-parse', `${sameB}^{tree}`]) : '0'.repeat(40) }));
    check('a record whose tree is not the commit\'s tree here is refused', wrongTree.status === 1, `${wrongTree.stdout}${wrongTree.stderr}`);
    const none = viaCli(null);
    check('a summary with no reading record writes nothing and says so', none.status === 1 && none.stderr.includes('no reading_record'), `${none.stdout}${none.stderr}`);
}

fs.rmSync(readRoot, { recursive: true, force: true });

// --- the files a lane adds must reach the merged result -----------------------------
// Each scenario is its own remote. Reverting a lane's merge on integration and merging the lane's
// newer tip leaves the files the first merge added deleted; the tool must stop and name them, and
// must let a deletion by a later lane of the same batch through, naming that lane.
function addedScenario(tag, prepare, baseFiles = { 'base.txt': 'base\n' }) {
    const dir = path.join(root, `added-${tag}`);
    const bare = path.join(dir, 'remote.git');
    const work = path.join(dir, 'maker');
    const seatDir = path.join(dir, 'seat');
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', bare]);
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', work]);
    identity(work);
    git(work, ['remote', 'add', 'origin', bare]);
    for (const [rel, text] of Object.entries(baseFiles)) write(work, rel, text);
    commit(work, 'integration tip');
    const branches = prepare(work);
    git(work, ['push', '--quiet', 'origin', '--all']);
    execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', bare, seatDir]);
    identity(seatDir);
    for (const name of branches) git(seatDir, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
    fs.rmSync(buildLog, { force: true });
    const laneArgs = branches.flatMap((name) => ['--lane', `${name}=adds files`]);
    const result = spawnSync(process.execPath, [tool, '--seat', seatDir, ...laneArgs, '--build', `node "${buildStub}"`], { encoding: 'utf8' });
    return {
        status: result.status ?? -1,
        out: `${result.stdout ?? ''}${result.stderr ?? ''}`,
        built: fs.existsSync(buildLog),
    };
}
function laneOn(work, name, from, files, note) {
    git(work, ['checkout', '--quiet', '-b', name, from]);
    for (const [rel, text] of Object.entries(files)) write(work, rel, text);
    return commit(work, note);
}

const addedPlain = addedScenario('plain', (work) => {
    laneOn(work, 'lane/adds', 'integration', { 'new.txt': 'new\n' }, 'add new.txt');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds'];
});
check('a lane that adds a file merges and passes the added-files check', addedPlain.status === 0 && addedPlain.out.includes('merged    1'), addedPlain.out);

const addedReverted = addedScenario('reverted', (work) => {
    const v1 = laneOn(work, 'lane/adds', 'integration', { 'new.txt': 'new\n' }, 'add new.txt');
    git(work, ['checkout', '--quiet', 'integration']);
    git(work, ['merge', '--quiet', '--no-ff', '-m', 'merge the lane', v1]);
    git(work, ['revert', '--quiet', '--no-edit', '-m', '1', 'HEAD']);
    git(work, ['checkout', '--quiet', 'lane/adds']);
    write(work, 'newer.txt', 'newer\n');
    commit(work, 'the lane goes on');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds'];
});
check(
    'a lane merged again after its merge was reverted stops the tool before the build, naming the lane and the vanished file',
    addedReverted.status === 2 &&
        !addedReverted.built &&
        addedReverted.out.includes('lane/adds: new.txt') &&
        addedReverted.out.includes('reverted') &&
        addedReverted.out.includes('nothing was built or pushed'),
    addedReverted.out,
);

const addedDeleted = addedScenario('deleted', (work) => {
    const a = laneOn(work, 'lane/adds', 'integration', { 'gone.txt': 'gone\n' }, 'add gone.txt');
    git(work, ['checkout', '--quiet', '-b', 'lane/removes', a]);
    git(work, ['rm', '--quiet', 'gone.txt']);
    git(work, ['commit', '--quiet', '-m', 'delete gone.txt']);
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds', 'lane/removes'];
});
check(
    'a file a later lane of the batch deletes on purpose passes, and the report names that lane',
    addedDeleted.status === 0 && addedDeleted.out.includes('gone.txt, added by lane/adds, is deleted on purpose by lane/removes'),
    addedDeleted.out,
);

// --- generated files: the integration side on conflict, regenerated once at the end ---
// The fake generator writes generated.txt as "files: <names of inputs/*>"; every lane regenerates it from
// its own tree, so two lanes that both add a source conflict on it. The generator logs each call
// outside the tree, and fails when a file named FAIL is in the tree.
const genLog = path.join(root, 'gen.log');
const genScript =
    `import fs from 'node:fs';\n` +
    `const mode = process.argv[2];\n` +
    `fs.appendFileSync(${JSON.stringify(genLog)}, mode + '\\n');\n` +
    `if (fs.existsSync('FAIL')) process.exit(3);\n` +
    `const names = fs.existsSync('inputs') ? fs.readdirSync('inputs').sort().map((n) => n.replace('.txt', '')) : [];\n` +
    `const text = 'files: ' + names.join(' ') + '\\n';\n` +
    `if (mode === 'write') fs.writeFileSync('generated.txt', text);\n` +
    `else process.exit(fs.readFileSync('generated.txt', 'utf8') === text ? 0 : 1);\n`;
const generatedBase = {
    'gen.mjs': genScript,
    'generated.txt': 'files: \n',
    'other.txt': 'other\n',
    'scripts/generated-files.json': JSON.stringify({
        generated: [{ file: 'generated.txt', regenerate: 'node gen.mjs write', check: 'node gen.mjs check' }],
    }),
};
function generatedLane(work, name, extra = {}) {
    const short = name.replace('lane/', '');
    return laneOn(work, name, 'integration', { [`inputs/${short}.txt`]: 'x\n', 'generated.txt': `files: ${short}\n`, ...extra }, `${name} adds a source`);
}
function generatedScenario(tag, prepare) {
    fs.rmSync(genLog, { force: true });
    const outcome = addedScenario(tag, prepare, generatedBase);
    const calls = fs.existsSync(genLog) ? fs.readFileSync(genLog, 'utf8').split('\n').filter(Boolean) : [];
    return { ...outcome, calls, seatDir: path.join(root, `added-${tag}`, 'seat') };
}

const genTwo = generatedScenario('gen-two', (work) => {
    generatedLane(work, 'lane/a');
    git(work, ['checkout', '--quiet', 'integration']);
    generatedLane(work, 'lane/b');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/a', 'lane/b'];
});
check('two lanes that both changed a generated file are both merged', genTwo.status === 0 && genTwo.out.includes('merged    2') && genTwo.out.includes('skipped   0'), genTwo.out);
check('the file is checked, regenerated once for the batch, and checked again on the tree that is pushed', genTwo.calls.join(',') === 'check,write,check,check', genTwo.calls.join(','));

// Two listed files that one command writes and checks: the step walks the entries and runs that check
// for each of them, and a current file is not rewritten, so the batch pays two checks and no write;
// the gate before the push runs the same two checks again on the tree it sends.
const genSharedBase = {
    ...generatedBase,
    'generated2.txt': 'second\n',
    'scripts/generated-files.json': JSON.stringify({
        generated: [
            { file: 'generated.txt', regenerate: 'node gen.mjs write', check: 'node gen.mjs check' },
            { file: 'generated2.txt', regenerate: 'node gen.mjs write', check: 'node gen.mjs check' },
        ],
    }),
};
fs.rmSync(genLog, { force: true });
const genShared = addedScenario(
    'gen-shared',
    (work) => {
        laneOn(work, 'lane/a', 'integration', { 'inputs/a.txt': 'x\n', 'generated.txt': 'files: a\n', 'generated2.txt': 'second, a\n' }, 'lane/a adds a source');
        git(work, ['checkout', '--quiet', 'integration']);
        return ['lane/a'];
    },
    genSharedBase,
);
const sharedCalls = fs.existsSync(genLog) ? fs.readFileSync(genLog, 'utf8').split('\n').filter(Boolean) : [];
check('files that share one command are each checked by it, and neither is rewritten', genShared.status === 0 && sharedCalls.join(',') === 'check,check,check,check', `${genShared.out}\n${sharedCalls.join(',')}`);
const genTip = git(genTwo.seatDir, ['rev-parse', 'HEAD']);
check(
    'the tree holds the regenerated file, with both lanes sources',
    fs.readFileSync(path.join(genTwo.seatDir, 'generated.txt'), 'utf8') === 'files: a b\n',
    fs.readFileSync(path.join(genTwo.seatDir, 'generated.txt'), 'utf8'),
);
check(
    'the regeneration is one merge commit with a Lane-Reading trailer',
    git(genTwo.seatDir, ['rev-list', '--parents', '-n', '1', genTip]).split(' ').length === 3 &&
        git(genTwo.seatDir, ['log', '-n', '1', '--format=%s', genTip]) === 'generated files checked and regenerated on the merged tree' &&
        git(genTwo.seatDir, ['log', '-n', '1', '--format=%(trailers:key=Lane-Reading,valueonly)', genTip]).trim() !== '',
    git(genTwo.seatDir, ['log', '-n', '1', '--format=%B', genTip]),
);

const genMixed = generatedScenario('gen-mixed', (work) => {
    generatedLane(work, 'lane/x', { 'other.txt': 'other, lane edit\n' });
    git(work, ['checkout', '--quiet', 'integration']);
    write(work, 'other.txt', 'other, integration edit\n');
    write(work, 'generated.txt', 'files: integration\n');
    commit(work, 'integration edits both files');
    return ['lane/x'];
});
check(
    'a lane that conflicts in a listed file and in an unlisted one is skipped, naming both files',
    genMixed.status === 0 &&
        genMixed.out.includes('merged    0') &&
        genMixed.out.includes('textual conflict in generated.txt, other.txt') &&
        genMixed.calls.length === 0,
    genMixed.out,
);

const genFail = generatedScenario('gen-fail', (work) => {
    generatedLane(work, 'lane/a', { FAIL: 'x\n' });
    git(work, ['checkout', '--quiet', 'integration']);
    generatedLane(work, 'lane/b');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/a', 'lane/b'];
});
check(
    'a failing regeneration stops the tool, names the file and the command, and pushes nothing',
    genFail.status === 2 &&
        genFail.out.includes('regenerate of generated.txt failed') &&
        genFail.out.includes('node gen.mjs write') &&
        !genFail.out.includes('merge-batch summary'),
    genFail.out,
);

// A lane's own commit that changes only generated files, or only records in the reports or
// work-item directories, stops the lane before the build, with the commit's hash and title.
const noiseGenerated = generatedScenario('noise-gen', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/noisy', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    commit(work, 'the real change');
    write(work, 'generated.txt', 'files: regenerated by the lane\n');
    commit(work, 'regenerate the table on the lane');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/noisy'];
});
const noiseGenSha = git(noiseGenerated.seatDir, ['log', '-1', '--format=%h', 'lane/noisy']);
check(
    'a lane with a commit that changes only a generated file is skipped before the build, naming the commit and its title',
    noiseGenerated.status === 0 && noiseGenerated.out.includes('merged    0') && !noiseGenerated.built &&
        noiseGenerated.out.includes('regenerate the table on the lane') && noiseGenerated.out.includes(noiseGenSha),
    noiseGenerated.out,
);
const noiseRecords = addedScenario('noise-records', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/records', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    commit(work, 'the real change');
    write(work, 'internal/reports/reading.md', 'a reading\n');
    write(work, 'internal/work/x/history.md', 'a record\n');
    commit(work, 'write the reading page');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/records'];
});
check(
    'a lane with a commit that changes only files under internal/reports/ and internal/work/ is skipped, naming the commit and its title',
    noiseRecords.status === 0 && noiseRecords.out.includes('merged    0') && !noiseRecords.built && noiseRecords.out.includes('write the reading page'),
    noiseRecords.out,
);
// A commit that mixes such files with code is not noise: the lane merges. Another lane's commit that
// came in by a merge, and is only a record, is not the lane's own commit.
const noiseMixed = generatedScenario('noise-mixed', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/mixed', 'integration']);
    write(work, 'src/real.cpp', 'int real() {}\n');
    write(work, 'generated.txt', 'files: mixed\n');
    write(work, 'internal/reports/note.md', 'a note\n');
    commit(work, 'code beside a generated file and a record');
    git(work, ['checkout', '--quiet', '-b', 'side', 'integration']);
    write(work, 'internal/reports/other.md', 'a record of someone else\n');
    commit(work, 'someone else records a reading');
    git(work, ['checkout', '--quiet', 'lane/mixed']);
    write(work, 'more.txt', 'more\n');
    commit(work, 'more code');
    git(work, ['merge', '--quiet', '--no-ff', '-m', 'merge side into the lane', 'side']);
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/mixed'];
});
check(
    'a mixed commit does not stop the lane, and a record that came in by a merge is not read as the lane\'s own',
    noiseMixed.out.includes('build (1 merge(s))') && !noiseMixed.out.includes('change only generated files'),
    noiseMixed.out,
);

// A lane that touches no code (pages, reports, records) is delivered as it is, however its commits are
// cut: the check judges only a lane that reaches the build, the cases or the tools.
const noiseDocs = addedScenario('noise-docs', (work) => {
    git(work, ['checkout', '--quiet', '-b', 'lane/report', 'integration']);
    write(work, 'internal/reports/page.md', 'a page\n');
    commit(work, 'reports: the page');
    write(work, 'internal/work/x/history.md', 'a record\n');
    commit(work, 'work: the record of the page');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/report'];
});
check(
    'a lane of only reports and records, with record-only commits, is merged as it is',
    noiseDocs.status === 0 && noiseDocs.out.includes('merged    1') && !noiseDocs.out.includes('change only generated files'),
    noiseDocs.out,
);

// --- the seat is read as a committed tree, or the batch does not start ------
// A batch names a commit and reads that commit: a path no commit holds is read by the build and the
// plan run while the push carries only the commits. The readings below are the guard's contract -- a
// dirty seat stops it before the build and the list names every path, whatever kind of path it is; a
// clean seat starts as before; and ignored build output is not a dirty seat.
function guardScenario(tag, prepare) {
    const dir = path.join(root, `guard-${tag}`);
    const bare = path.join(dir, 'remote.git');
    const work = path.join(dir, 'maker');
    const seatDir = path.join(dir, 'seat');
    execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', bare]);
    execFileSync('git', ['init', '--quiet', '--initial-branch=integration', work]);
    identity(work);
    git(work, ['remote', 'add', 'origin', bare]);
    write(work, 'base.txt', 'base\n');
    // The repository's own arrangement: the build and the test output are ignored, and they exist in
    // the seat after a build whether or not anyone committed anything.
    write(work, '.gitignore', 'out/\ntest/results/\n');
    commit(work, 'integration tip');
    const branches = prepare(work);
    git(work, ['push', '--quiet', 'origin', '--all']);
    execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', bare, seatDir]);
    identity(seatDir);
    for (const name of branches) git(seatDir, ['fetch', '--quiet', 'origin', `${name}:${name}`]);
    const laneArgs = branches.flatMap((name) => ['--lane', `${name}=adds files`]);
    return {
        seat: seatDir,
        run: () => {
            fs.rmSync(buildLog, { force: true });
            const result = spawnSync(process.execPath, [tool, '--seat', seatDir, ...laneArgs, '--build', `node "${buildStub}"`], {
                encoding: 'utf8',
            });
            return {
                status: result.status ?? -1,
                out: `${result.stdout ?? ''}${result.stderr ?? ''}`,
                builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
            };
        },
    };
}

const guarded = guardScenario('seat', (work) => {
    laneOn(work, 'lane/adds', 'integration', { 'new.txt': 'new\n' }, 'add new.txt');
    git(work, ['checkout', '--quiet', 'integration']);
    return ['lane/adds'];
});

write(guarded.seat, 'uncommitted-note.txt', 'a note nobody committed\n');
const dirtyUntracked = guarded.run();
check(
    'an untracked file stops the batch before the build, and the diagnosis names the file',
    dirtyUntracked.status === 2 &&
        dirtyUntracked.builds === 0 &&
        dirtyUntracked.out.includes('reads only committed trees') &&
        dirtyUntracked.out.includes('uncommitted-note.txt') &&
        !dirtyUntracked.out.includes('merged    1'),
    dirtyUntracked.out,
);

fs.rmSync(path.join(guarded.seat, 'uncommitted-note.txt'));
fs.appendFileSync(path.join(guarded.seat, 'base.txt'), 'edited in the seat\n');
const dirtyTracked = guarded.run();
check(
    'an edit to a tracked file stops it as well, with the file in the list and the reason stated',
    dirtyTracked.status === 2 &&
        dirtyTracked.builds === 0 &&
        dirtyTracked.out.includes('reads only committed trees') &&
        dirtyTracked.out.includes('base.txt'),
    dirtyTracked.out,
);
git(guarded.seat, ['checkout', '--', 'base.txt']);

// A record a seat holds but has not committed is the same kind of path: the batch reads the commit,
// so the records a seat writes before a batch are committed first.
write(guarded.seat, 'internal/work/item/history.md', 'a record written in the seat\n');
const dirtyRecord = guarded.run();
check(
    'a record the seat has not committed stops it too, so the seat commits its records before a batch',
    dirtyRecord.status === 2 &&
        dirtyRecord.builds === 0 &&
        dirtyRecord.out.includes('reads only committed trees') &&
        dirtyRecord.out.includes('internal/work/item/history.md'),
    dirtyRecord.out,
);
fs.rmSync(path.join(guarded.seat, 'internal'), { recursive: true, force: true });

// The build's own output is not work: it exists after every build and the seat is still clean.
write(guarded.seat, 'out/latest/build-info.json', '{}\n');
write(guarded.seat, 'test/results/run/summary.json', '{}\n');
const ignoredOnly = guarded.run();
check(
    'ignored build output is not a dirty seat: the batch starts and merges the lane',
    ignoredOnly.status === 0 && ignoredOnly.out.includes('merged    1') && !ignoredOnly.out.includes('reads only committed trees'),
    ignoredOnly.out,
);

const afterClean = guarded.run();
check(
    'with every path committed or gone, the seat reads as before',
    afterClean.status === 0 && !afterClean.out.includes('reads only committed trees'),
    afterClean.out,
);

if (!process.env.KEEP_TMP) fs.rmSync(root, { recursive: true, force: true });

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
}
console.log(`merge-batch: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
