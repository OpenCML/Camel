// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `scripts/merge-batch.mjs` must stop a lane that would undo the tree's newer content, and must not
 * stop one that leaves it alone.
 *
 * The fixture is one bare remote, a maker and a seat. Every lane changes `internal/work/` records only,
 * so the batch needs neither a build nor a plan run (a stub build is passed all the same, and must not
 * be reached).
 *
 * The behind lane: the tip takes the lane's line of a page *and* changes the page's footer, so a merge
 *   keeps the tip's whole version. The lane also adds a record of its own. It lands, a `behind:` line
 *   names the page, and the page keeps the tip's version.
 * The same-content lane: it adds an entry record with exactly the text the tip already has:
 *   `changes nothing`, a plain skip.
 * The crossed lane: a page both sides took from the same branch, which the tip changed again; it lands.
 * The overwriting lane: the lane and the tip each merged the same two branches, which changed one page's
 *   head and footer, and the lane then rewrote both lines, so a merge takes the lane's page whole and
 *   the tip's two lines are gone. It is skipped with a `would revert:` line naming the page, and lands
 *   only with `--allow-revert`, with the line still printed.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const tool = path.resolve(here, '..', '..', 'scripts', 'merge-batch.mjs');

// The scratch repositories are the whole world of this file: a base in the caller's environment would
// make `--changed` answer about a tree they never had.
delete process.env.CAMEL_TEST_BASE;

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '');
}

function showed(dir, args) {
    const run = spawnSync('git', ['-C', dir, ...args], { encoding: 'utf8' });
    return { ok: run.status === 0, out: run.stdout ?? '', err: run.stderr ?? '' };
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
    git(dir, ['config', 'user.name', 'merge-batch revert test']);
    git(dir, ['config', 'user.email', 'merge-batch-revert@example.invalid']);
    git(dir, ['config', 'core.autocrlf', 'false']);
    git(dir, ['config', 'commit.gpgsign', 'false']);
}

const root = fs.mkdtempSync(path.join(os.tmpdir(), 'merge-batch-revert-'));
const remote = path.join(root, 'remote.git');
const maker = path.join(root, 'maker');
const seat = path.join(root, 'seat');
const buildStub = path.join(root, 'stub-build.mjs');
const buildLog = path.join(root, 'builds.log');

fs.writeFileSync(
    buildStub,
    `import fs from 'node:fs';\n` +
        `fs.appendFileSync(${JSON.stringify(buildLog)}, 'build\\n');\n` +
        `process.exit(0);\n`,
);

const page = (head, foot) => `${head}\nmiddle\nmiddle\nmiddle\n${foot}\n`;

execFileSync('git', ['init', '--quiet', '--bare', '--initial-branch=integration', remote]);
execFileSync('git', ['init', '--quiet', '--initial-branch=integration', maker]);
identity(maker);
git(maker, ['remote', 'add', 'origin', remote]);
write(maker, 'internal/work/page.md', page('old', 'footer'));
write(maker, 'internal/work/wide.md', page('wide', 'footer'));
write(maker, 'internal/work/both.md', page('head', 'footer'));
const root0 = commit(maker, 'the integration tip the lanes branched from');
git(maker, ['push', '--quiet', 'origin', 'integration']);

// The behind lane: its version of the page, and one record of its own.
git(maker, ['checkout', '--quiet', '-b', 'lane/behind', root0]);
write(maker, 'internal/work/page.md', page('old lane', 'footer'));
write(maker, 'internal/work/extra.md', 'extra\n');
const behindSha = commit(maker, 'records: say the lane line and add the extra record');
git(maker, ['push', '--quiet', 'origin', 'lane/behind']);

// The tip moves on with the lane's line *and* a decision of its own on the same page, so the tip's
// version of that file contains the lane's and adds a later change elsewhere in it.
git(maker, ['checkout', '--quiet', 'integration']);
write(maker, 'internal/work/page.md', page('old lane', 'footer with the decision'));
write(maker, 'internal/work/entry.md', 'entry\n');
commit(maker, 'records: the lane line and the decision; a new entry');
git(maker, ['push', '--quiet', 'origin', 'integration']);

// The same-content lane: the same entry the tip already carries, from the same base.
git(maker, ['checkout', '--quiet', '-b', 'lane/same', root0]);
write(maker, 'internal/work/entry.md', 'entry\n');
commit(maker, 'records: add the entry');
git(maker, ['push', '--quiet', 'origin', 'lane/same']);

// The crossed lane: it merged the wide branch into the tip on its own, and so did the tip, which then
// changed the wide branch's page again. The two have two common ancestors, and the page the lane holds
// is the wide branch's, not a writing of the lane.
git(maker, ['checkout', '--quiet', '-b', 'wide', root0]);
write(maker, 'internal/work/wide.md', page('wide, rewritten', 'footer'));
// Older than the other common ancestor, so a reading that takes one ancestor alone takes the other.
process.env.GIT_COMMITTER_DATE = '2020-01-01T00:00:00Z';
commit(maker, 'records: rewrite the wide page');
delete process.env.GIT_COMMITTER_DATE;
git(maker, ['checkout', '--quiet', '-b', 'lane/crossed', 'integration']);
git(maker, ['merge', '--quiet', '--no-ff', '-m', 'the wide branch, merged by the lane', 'wide']);
write(maker, 'internal/work/crossed.md', 'crossed\n');
commit(maker, 'records: add the crossed record');
git(maker, ['push', '--quiet', 'origin', 'lane/crossed']);
git(maker, ['checkout', '--quiet', 'integration']);
git(maker, ['merge', '--quiet', '--no-ff', '-m', 'the wide branch, merged by the tip', 'wide']);
write(maker, 'internal/work/wide.md', page('wide, rewritten', 'footer changed later'));
commit(maker, 'records: change the wide page again');
git(maker, ['push', '--quiet', 'origin', 'integration']);

// The overwriting lane: it and the tip each merge the two branches that changed one page, and the lane
// then rewrites both of the lines they brought.
git(maker, ['checkout', '--quiet', '-b', 'half-head', root0]);
write(maker, 'internal/work/both.md', page('head, decided', 'footer'));
commit(maker, 'records: decide the head');
git(maker, ['checkout', '--quiet', '-b', 'half-foot', root0]);
write(maker, 'internal/work/both.md', page('head', 'footer, decided'));
commit(maker, 'records: decide the footer');
git(maker, ['checkout', '--quiet', '-b', 'lane/over', root0]);
for (const half of ['half-head', 'half-foot']) git(maker, ['merge', '--quiet', '--no-ff', '-m', `${half}, merged by the lane`, half]);
write(maker, 'internal/work/both.md', page('head, the lane\'s', 'footer, the lane\'s'));
commit(maker, 'records: write the page over');
git(maker, ['push', '--quiet', 'origin', 'lane/over']);
git(maker, ['checkout', '--quiet', 'integration']);
for (const half of ['half-head', 'half-foot']) git(maker, ['merge', '--quiet', '--no-ff', '-m', `${half}, merged by the tip`, half]);
git(maker, ['push', '--quiet', 'origin', 'integration']);

execFileSync('git', ['clone', '--quiet', '-c', 'core.autocrlf=false', remote, seat]);
identity(seat);
for (const name of ['lane/behind', 'lane/same', 'lane/crossed', 'lane/over']) git(seat, ['fetch', '--quiet', 'origin', `${name}:${name}`]);

const lanesFile = path.join(root, 'lanes.json');
function run(extra) {
    fs.rmSync(buildLog, { force: true });
    const result = spawnSync(process.execPath, [tool, '--seat', seat, '--lanes', lanesFile, '--build', `node "${buildStub}"`, ...extra], {
        encoding: 'utf8',
    });
    const out = `${result.stdout ?? ''}${result.stderr ?? ''}`;
    const line = out.split('\n').find((one) => one.startsWith('MERGE_BATCH_RESULT '));
    return {
        status: result.status ?? -1,
        out,
        result: line ? JSON.parse(line.slice('MERGE_BATCH_RESULT '.length)) : null,
        builds: fs.existsSync(buildLog) ? fs.readFileSync(buildLog, 'utf8').split('\n').filter(Boolean).length : 0,
    };
}

const remoteTip = () => git(remote, ['rev-parse', 'integration']);
const tipBefore = remoteTip();
const before = git(seat, ['rev-parse', 'HEAD']);
const says = (run, start) => run.out.split('\n').some((one) => one.startsWith(`merge-batch: ${start}`));

// --- a lane that would undo the tip's lines is stopped, and nothing is merged ----------------------
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'lane/over' }]));
const refused = run([]);
check('the run finishes without error even though a lane was refused (exit 0)', refused.status === 0, refused.out.slice(0, 4000));
const overSkip = refused.result?.skipped?.find((one) => one.branch === 'lane/over');
check(
    'the overwriting lane is skipped as one that needs a human, naming its file and --allow-revert',
    overSkip?.revert?.includes('internal/work/both.md') &&
        overSkip.reason.includes('would revert 1 file(s): internal/work/both.md') &&
        overSkip.reason.includes('needs a human') &&
        overSkip.reason.includes('--allow-revert'),
    JSON.stringify(refused.result?.skipped ?? null),
);
check('the printed line starts exactly `merge-batch: would revert: <file>`', says(refused, 'would revert: internal/work/both.md'), refused.out.slice(0, 4000));
check('the refused run merges nothing', (refused.result?.merged ?? []).length === 0, JSON.stringify(refused.result?.merged ?? null));
check('the seat is left where it was', git(seat, ['rev-parse', 'HEAD']) === before, git(seat, ['rev-parse', 'HEAD']));

// --- with --allow-revert it lands, and the warning is still printed --------------------------------
const allowed = run(['--allow-revert']);
check('with --allow-revert the overwriting lane is merged', allowed.result?.merged?.some((one) => one.branch === 'lane/over'), allowed.out.slice(0, 4000));
check('the warning line is printed even when the lane is allowed through', says(allowed, 'would revert: internal/work/both.md'), allowed.out.slice(0, 4000));

// --- a lane the tip is ahead of lands by itself, and the page is named -----------------------------
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'lane/behind' }, { branch: 'lane/same' }]));
const landed = run([]);
check('the behind lane is merged without --allow-revert', landed.status === 0 && landed.result?.merged?.some((one) => one.branch === 'lane/behind'), landed.out.slice(0, 4000));
check('the page the merge keeps at the tip\'s version is named', says(landed, 'behind: internal/work/page.md'), landed.out.slice(0, 4000));
check('no `would revert:` line is printed for a merge that undoes nothing', !says(landed, 'would revert:'), landed.out.slice(0, 4000));
const sameSkip = landed.result?.skipped?.find((one) => one.branch === 'lane/same');
check(
    'the lane whose content is already in the tip still says `changes nothing`',
    sameSkip && sameSkip.reason.includes('the merge changes nothing') && (sameSkip.revert ?? []).length === 0,
    JSON.stringify(sameSkip ?? null),
);
const landedTip = landed.result?.tip ?? '';
const mergeShas = git(seat, ['rev-list', '--merges', '--first-parent', `${before}..${landedTip}`])
    .split('\n')
    .filter(Boolean);
check(
    'the merge commit takes the lane\'s commit as its second parent',
    mergeShas.some((sha) => git(seat, ['rev-parse', `${sha}^2`]) === behindSha),
    mergeShas.join(','),
);
check(
    'the lane\'s own record is in the landed tree',
    showed(seat, ['cat-file', '-e', `${landedTip}:internal/work/extra.md`]).ok,
    landedTip,
);
check(
    'the behind page keeps the tip\'s newer version, so the decision is not undone',
    showed(seat, ['show', `${landedTip}:internal/work/page.md`]).out === page('old lane', 'footer with the decision'),
    showed(seat, ['show', `${landedTip}:internal/work/page.md`]).out,
);
check('no build was run: the batch changes no path the build reads', refused.builds + allowed.builds + landed.builds === 0, 'a build ran');
fs.writeFileSync(lanesFile, JSON.stringify([{ branch: 'lane/crossed' }]));
const crossed = run([]);
check('the crossed lane has two common ancestors with the tip', git(seat, ['merge-base', '--all', 'origin/integration', 'lane/crossed']).split('\n').length === 2);
check(
    'a page both sides took from the same branch is not a revert, and the lane lands with the tip\'s later version',
    (crossed.result?.merged ?? []).length === 1 && !crossed.out.includes('would revert:') && git(seat, ['show', 'HEAD:internal/work/wide.md']).includes('footer changed later'),
    crossed.out.slice(0, 4000),
);
check('no run pushes anything without --push', remoteTip() === tipBefore, `${tipBefore} -> ${remoteTip()}`);

if (!process.env.KEEP_TMP) fs.rmSync(root, { recursive: true, force: true });

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 8).join('\n      ')}`);
}
console.log(`merge-batch revert: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
