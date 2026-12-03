// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the pre-push hook asks of a push to `integration`: every merge commit in the pushed range
 * carries a `Lane-Reading:` trailer (`Lane-Reading: docs-only` for a documentation-only merge),
 * and a change to a path the build reads arrives built -- a commit at or above it, before the tip,
 * is recorded under `<git common dir>/camel-built/`, and so is a reading of the plans the batch
 * touched with no red the newest promotion does not list (`camel-read/<sha>`, a line `new=0`).
 * A record that says `new=` with anything else refuses the push; a range that changes no build
 * input needs neither record.
 *
 * The real `scripts/hooks/pre-push` is run over a throwaway repository. Three pushes: two merges
 * that both carry the trailer (allowed, one of them `docs-only`), the same two with the trailer
 * missing from the second (refused, naming that merge and not the first), and a single-parent
 * commit on top (refused by the shape rule). The trailer is read from the commit's own message,
 * so a sentence that merely mentions a reading does not count. A `Lane-Reading:` that is in the
 * message but folded onto a second line is refused with the sentence that names that shape -- the
 * line is there, the trailer parser does not read it -- and not with the "without a trailer" one.
 * Then the build rule: a merge that adds a file under `src/` is refused while nothing records a
 * build, allowed once its commit is recorded,
 * and still allowed with a documentation merge on top of it that was not built itself. The reading
 * rule is the same walk: refused with a build record and no reading, refused with a reading that
 * has new reds, allowed with `new=0`, and a documentation-only range is allowed with neither.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import './git-env.mjs';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const hookScript = path.resolve(here, '..', '..', 'scripts', 'hooks', 'pre-push');
const integration = 'refs/heads/integration';
const url = 'https://example.invalid/Camel.git';

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

function git(dir, args) {
    return execFileSync('git', ['-C', dir, ...args], { encoding: 'utf8' }).replace(/\n+$/, '');
}

function commit(dir, note) {
    git(dir, ['add', '-A']);
    git(dir, ['commit', '--quiet', '--allow-empty', '-m', note]);
    return git(dir, ['rev-parse', 'HEAD']);
}

function merge(dir, branch, message) {
    git(dir, ['merge', '--quiet', '--no-ff', '-m', message, branch]);
    return git(dir, ['rev-parse', 'HEAD']);
}

function hookShell() {
    const onPath = spawnSync('sh', ['-c', 'echo ok'], { encoding: 'utf8' });
    if (onPath.status === 0) return { sh: 'sh', root: '' };
    const execPath = execFileSync('git', ['--exec-path'], { encoding: 'utf8' }).trim();
    const root = path.dirname(path.dirname(path.dirname(execPath)));
    const candidates = [path.join(root, 'usr', 'bin', 'sh.exe'), path.join(root, 'bin', 'sh.exe'), path.join(root, 'usr', 'bin', 'sh')];
    const sh = candidates.find((one) => fs.existsSync(one));
    return sh ? { sh, root } : { reason: `no sh beside git (looked in ${candidates.join(', ')})` };
}

function hookEnv(root) {
    const env = { ...process.env };
    for (const key of Object.keys(env)) {
        if (key.toUpperCase() === 'PATH') delete env[key];
    }
    const dirs = [path.dirname(process.execPath)];
    for (const one of [path.join(root, 'usr', 'bin'), path.join(root, 'mingw64', 'bin')]) {
        if (root && fs.existsSync(one)) dirs.push(one);
    }
    dirs.push(process.env.PATH ?? process.env.Path ?? '');
    env.PATH = dirs.filter(Boolean).join(path.delimiter);
    return env;
}

function pushIntegration(dir, shell, localSha, remoteSha) {
    const run = spawnSync(shell.sh, ['-e', hookScript, 'origin', url], {
        cwd: dir,
        env: hookEnv(shell.root),
        input: `${integration} ${localSha} ${integration} ${remoteSha}\n`,
        encoding: 'utf8',
    });
    return { status: run.status ?? -1, out: `${run.stdout ?? ''}${run.stderr ?? ''}` };
}

const shell = hookShell();
if (shell.reason) {
    console.log(`FAIL  the hook is run over an integration push\n      skipped: ${shell.reason}`);
    console.log('integration-readings: 1 checks, 1 failed');
    process.exit(1);
}

// A tip, and two lanes that each add a file; the merges are made by hand so the message is the
// variable under test.
function build(secondMessage) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'integration-readings-'));
    git(dir, ['init', '--quiet', '--initial-branch=integration']);
    for (const [key, value] of [['user.name', 'readings test'], ['user.email', 'readings@example.invalid'], ['core.autocrlf', 'false'], ['commit.gpgsign', 'false']]) {
        git(dir, ['config', key, value]);
    }
    // The hook also asks the tree doing the push that its item files read --
    // `node <toplevel>/scripts/work.mjs --check --no-fetch` -- and this fixture has no `internal/work/`
    // panel to read. That rule belongs to `test/tools/work-check.test.mjs`, which runs the real tool; here
    // the stub is that tool's answer for a tree with nothing in flight, so these checks stay about the
    // readings rules. Without it the hook refuses every push with "internal/work does not read" and all
    // twenty-two checks fail together, which says nothing about the readings.
    fs.mkdirSync(path.join(dir, 'scripts'), { recursive: true });
    fs.writeFileSync(path.join(dir, 'scripts', 'work.mjs'), 'process.exit(0);\n');
    fs.writeFileSync(path.join(dir, 'base.txt'), 'base\n');
    const tip = commit(dir, 'the tip');
    for (const lane of ['one', 'two']) {
        git(dir, ['checkout', '--quiet', '-b', `lane/${lane}`, tip]);
        fs.writeFileSync(path.join(dir, `${lane}.txt`), `${lane}\n`);
        commit(dir, `lane ${lane}`);
    }
    git(dir, ['checkout', '--quiet', 'integration']);
    const first = merge(dir, 'lane/one', 'Merge lane/one\n\n- lane one\n\nLane-Reading: plan x green');
    const second = merge(dir, 'lane/two', secondMessage);
    return { dir, tip, first, second };
}

const allPresent = build('Merge lane/two\n\n- lane two\n\nLane-Reading: docs-only');
const allowed = pushIntegration(allPresent.dir, shell, allPresent.second, allPresent.tip);
check('two merges that both carry a Lane-Reading trailer (one docs-only) are allowed', allowed.status === 0, allowed.out);

const missing = build('Merge lane/two\n\n- lane two\n\nthe reading is: plan x green');
const refused = pushIntegration(missing.dir, shell, missing.second, missing.tip);
check(
    'a merge without the trailer is refused, and the refusal names that merge and not the one that has it',
    refused.status === 1 && refused.out.includes(missing.second) && !refused.out.includes(missing.first),
    refused.out,
);

// The reading present as a line but folded onto a second one: `Lane-Reading:` is in the message, and
// the trailer parser does not read it. The refusal says which of the two shapes it is, because the
// author of this one has the line already and would look for a missing one.
const folded = build('Merge lane/two\n\n- lane two\n\nLane-Reading: plan x green and\nfurther notes here');
const foldedOut = pushIntegration(folded.dir, shell, folded.second, folded.tip);
check(
    'a folded Lane-Reading line is refused and named as present but not a trailer',
    foldedOut.status === 1 &&
        foldedOut.out.includes(folded.second) &&
        foldedOut.out.includes('the Lane-Reading trailer must be a single line in the last paragraph; it is present but not parseable as a trailer'),
    foldedOut.out,
);
check(
    'a folded Lane-Reading line is not reported as a missing one',
    foldedOut.status === 1 && !/does not say/.test(foldedOut.out) && foldedOut.out.includes('without a Lane-Reading trailer'),
    foldedOut.out,
);

// The shape rule is still in force beside the trailer: a lane commit that is not a merge is refused
// as a lane commit, and the trailer check does not have to say anything about it.
fs.writeFileSync(path.join(allPresent.dir, 'page.md'), 'a page\n');
const page = commit(allPresent.dir, 'a lane commit');
const straight = pushIntegration(allPresent.dir, shell, page, allPresent.tip);
check('a commit that is not a merge is refused as a lane commit that went straight in', straight.status === 1 && straight.out.includes('went straight in'), straight.out);

// The build rule. The same two merges, the second bringing a file the build reads.
const code = build('Merge lane/two\n\n- lane two\n\nLane-Reading: plan x green');
fs.mkdirSync(path.join(code.dir, 'src'), { recursive: true });
git(code.dir, ['checkout', '--quiet', '-b', 'lane/code', code.second]);
fs.writeFileSync(path.join(code.dir, 'src', 'unit.cpp'), 'int unit() { return 1; }\n');
commit(code.dir, 'lane code');
git(code.dir, ['checkout', '--quiet', 'integration']);
const codeMerge = merge(code.dir, 'lane/code', 'Merge lane/code\n\n- a unit\n\nLane-Reading: plan x green');
const unbuilt = pushIntegration(code.dir, shell, codeMerge, code.tip);
check(
    'a merge that changes a path the build reads is refused while no build of it is recorded, and the refusal names it',
    unbuilt.status === 1 && unbuilt.out.includes(codeMerge) && unbuilt.out.includes('src/unit.cpp'),
    unbuilt.out,
);
const builtDir = path.join(path.resolve(code.dir, git(code.dir, ['rev-parse', '--git-common-dir'])), 'camel-built');
fs.mkdirSync(builtDir, { recursive: true });
fs.writeFileSync(path.join(builtDir, codeMerge), 'Release\n');
const buildOnly = pushIntegration(code.dir, shell, codeMerge, code.tip);
check(
    'a built merge that changes a build input is still refused without a reading, and the refusal says how to produce one',
    buildOnly.status === 1 && buildOnly.out.includes(codeMerge) && buildOnly.out.includes('no new red') && buildOnly.out.includes('merge-batch') && !buildOnly.out.includes('no commit from there to the tip was built'),
    buildOnly.out,
);
const readDir = path.join(path.resolve(code.dir, git(code.dir, ['rev-parse', '--git-common-dir'])), 'camel-read');
fs.mkdirSync(readDir, { recursive: true });
fs.writeFileSync(path.join(readDir, codeMerge), 'plans=test/plans/smoke\nreds=4\nbaseline=2026-01-01-promotion-9-reds.tsv\nnew=2\n');
const redRecord = pushIntegration(code.dir, shell, codeMerge, code.tip);
check(
    'a reading record with new reds is refused, and the refusal names the commit and the count',
    redRecord.status === 1 && redRecord.out.includes(codeMerge) && redRecord.out.includes('new=2'),
    redRecord.out,
);
fs.writeFileSync(path.join(readDir, codeMerge), 'plans=test/plans/smoke\nreds=4\nbaseline=2026-01-01-promotion-9-reds.tsv\nnew=0\n');
const built = pushIntegration(code.dir, shell, codeMerge, code.tip);
check('the same push is allowed once the build and a reading with new=0 of that merge are recorded', built.status === 0, built.out);
git(code.dir, ['checkout', '--quiet', '-b', 'lane/page', codeMerge]);
fs.writeFileSync(path.join(code.dir, 'page.md'), 'a page\n');
commit(code.dir, 'lane page');
git(code.dir, ['checkout', '--quiet', 'integration']);
const pageMerge = merge(code.dir, 'lane/page', 'Merge lane/page\n\n- a page\n\nLane-Reading: docs-only');
const onTop = pushIntegration(code.dir, shell, pageMerge, code.tip);
check('a documentation merge on top of a built and read merge needs neither of its own', onTop.status === 0, onTop.out);

// Lane merges that change a build input and carry no record at all: neither a build nor a reading.
const bare = build('Merge lane/two\n\n- lane two\n\nLane-Reading: plan x green');
git(bare.dir, ['checkout', '--quiet', '-b', 'lane/more-code', bare.second]);
fs.mkdirSync(path.join(bare.dir, 'src'), { recursive: true });
fs.writeFileSync(path.join(bare.dir, 'src', 'more.cpp'), 'int more() { return 2; }\n');
commit(bare.dir, 'lane more code');
git(bare.dir, ['checkout', '--quiet', 'integration']);
const bareMerge = merge(bare.dir, 'lane/more-code', 'Merge lane/more-code\n\n- more code\n\nLane-Reading: plan x green');
const bareBuiltDir = path.join(path.resolve(bare.dir, git(bare.dir, ['rev-parse', '--git-common-dir'])), 'camel-built');
fs.mkdirSync(bareBuiltDir, { recursive: true });
const noReading = pushIntegration(bare.dir, shell, bareMerge, bare.tip);
check('lane merges that change a build input with no record of either kind are refused', noReading.status === 1 && noReading.out.includes(bareMerge) && noReading.out.includes('src/more.cpp'), noReading.out);
fs.writeFileSync(path.join(bareBuiltDir, bareMerge), 'Release\n');
const builtNoReading = pushIntegration(bare.dir, shell, bareMerge, bare.tip);
check('the build record alone does not stand for the reading', builtNoReading.status === 1 && builtNoReading.out.includes('no new red'), builtNoReading.out);

// A reading record on the tip stands for the merges under it, as the build record does: the lane
// merges beneath it are accepted without records of their own.
fs.writeFileSync(path.join(bare.dir, 'page.md'), 'a page\n');
git(bare.dir, ['checkout', '--quiet', '-b', 'lane/more-page', bareMerge]);
commit(bare.dir, 'lane more page');
git(bare.dir, ['checkout', '--quiet', 'integration']);
const pageOnBare = merge(bare.dir, 'lane/more-page', 'Merge lane/more-page\n\n- a page\n\nLane-Reading: docs-only');
const bareReadDir = path.join(path.resolve(bare.dir, git(bare.dir, ['rev-parse', '--git-common-dir'])), 'camel-read');
fs.mkdirSync(bareReadDir, { recursive: true });
fs.writeFileSync(path.join(bareReadDir, pageOnBare), 'plans=test/plans/smoke\nreds=0\nbaseline=x\nnew=0\n');
const readAtTip = pushIntegration(bare.dir, shell, pageOnBare, bare.tip);
check('a reading with new=0 at the tip stands for the build-input merges under it', readAtTip.status === 0, readAtTip.out);

// --- the record is a run's, and the hook checks that it is ------------------------------
//
// A record may not be a statement. `scripts/read-record.mjs` writes it from the `summary.json` a host
// run left, and stamps the run into it: the id `camel-remote` gave the run, the digest of the
// summary, the path it was fetched to, when it ended. The hook checks the name against the summary
// copied beside the record, and still accepts a record that names no run -- the merge batch's own,
// and every record written before this one -- which is the whole of its old reading.
const writerScript = path.resolve(here, '..', '..', 'scripts', 'read-record.mjs');

function writeRecord(dir, args) {
    const run = spawnSync(process.execPath, [writerScript, '--root', dir, ...args], { encoding: 'utf8' });
    return { status: run.status ?? -1, out: `${run.stdout ?? ''}${run.stderr ?? ''}` };
}

function promotionTable(dir, sha) {
    const reports = path.join(dir, 'internal', 'reports');
    fs.mkdirSync(reports, { recursive: true });
    fs.writeFileSync(path.join(reports, '2026-01-01-promotion-1-reds.tsv'), 'tools.selfchecks\tselfchecks.merge_batch\n');
    fs.writeFileSync(path.join(reports, '2026-01-01-promotion-1.record.json'), JSON.stringify({ pushed_develop_sha: sha }));
}

let runs = 0;
function summaryOf(dir, commitSha, tree, rows = []) {
    runs += 1;
    const run = `20261202_12000${runs}_1234_abcd`;
    const fetched = path.join(dir, 'test', 'results', 'fetched', run);
    fs.mkdirSync(fetched, { recursive: true });
    const file = path.join(fetched, 'summary.json');
    fs.writeFileSync(
        file,
        JSON.stringify({
            generated_at: '2026-12-02T04:00:00.000Z',
            tier: 'fast,slow',
            summary: { total: rows.length, pass: rows.length, fail: 0, skip: 0 },
            test_timings: rows,
            reading_record: {
                commit: commitSha,
                tree,
                mode: 'named',
                base: '',
                dirty: '0',
                cases: 'whole',
                plans: ['test/plans'],
                tier: 'fast,slow',
                total: String(rows.length),
                pass: String(rows.length),
                fail: '0',
                reds: [],
            },
        }),
    );
    return { file, run };
}

const writer = build('Merge lane/two\n\n- lane two\n\nLane-Reading: plan x green');
fs.mkdirSync(path.join(writer.dir, 'src'), { recursive: true });
git(writer.dir, ['checkout', '--quiet', '-b', 'lane/unit', writer.second]);
fs.writeFileSync(path.join(writer.dir, 'src', 'unit.cpp'), 'int unit() { return 1; }\n');
commit(writer.dir, 'lane unit');
git(writer.dir, ['checkout', '--quiet', 'integration']);
const unitMerge = merge(writer.dir, 'lane/unit', 'Merge lane/unit\n\n- a unit\n\nLane-Reading: plan x green');
const unitTree = git(writer.dir, ['rev-parse', `${unitMerge}^{tree}`]);
promotionTable(writer.dir, writer.tip);
const writerBuilt = path.join(path.resolve(writer.dir, git(writer.dir, ['rev-parse', '--git-common-dir'])), 'camel-built');
fs.mkdirSync(writerBuilt, { recursive: true });
fs.writeFileSync(path.join(writerBuilt, unitMerge), 'RelWithDebInfo\n');
const writerRead = path.join(path.resolve(writer.dir, git(writer.dir, ['rev-parse', '--git-common-dir'])), 'camel-read');
const recordFile = path.join(writerRead, unitMerge);

const noRun = writeRecord(writer.dir, ['--tip', unitMerge, '--summary', path.join(writer.dir, 'test', 'results', 'fetched', 'missing', 'summary.json')]);
check(
    'the writer refuses a summary that is not a run’s, and names what to pass instead',
    noRun.status === 2 && noRun.out.includes('[read-record]') && noRun.out.includes('no run') && noRun.out.includes('test/results/fetched'),
    noRun.out,
);

const otherTree = summaryOf(writer.dir, unitMerge, '0'.repeat(40));
const refusedTree = writeRecord(writer.dir, ['--tip', unitMerge, '--summary', otherTree.file]);
check(
    'the writer refuses a summary of another tree, naming both trees',
    refusedTree.status === 2 && refusedTree.out.includes('measured the tree') && refusedTree.out.includes(unitTree),
    refusedTree.out,
);

const redSummary = summaryOf(writer.dir, unitMerge, unitTree, [{ plan: 'feat.reader', test: 'reader.new_red.nvm', tier: 'fast', red: true }]);
const refusedRed = writeRecord(writer.dir, ['--tip', unitMerge, '--summary', redSummary.file]);
check(
    'the writer refuses a red the tables it is compared with do not list, and names the red',
    refusedRed.status === 2 && refusedRed.out.includes('feat.reader/reader.new_red.nvm') && !fs.existsSync(recordFile),
    refusedRed.out,
);

const goodSummary = summaryOf(writer.dir, unitMerge, unitTree, [{ plan: 'tools.selfchecks', test: 'selfchecks.merge_batch', tier: 'fast', red: false }]);
const wrote = writeRecord(writer.dir, ['--tip', unitMerge, '--summary', goodSummary.file]);
const recordText = fs.existsSync(recordFile) ? fs.readFileSync(recordFile, 'utf8') : '';
check(
    'the writer writes the record and the summary beside it, naming the run, its digest and its path',
    wrote.status === 0 &&
        recordText.includes('new=0') &&
        recordText.includes(`run=${goodSummary.run}`) &&
        recordText.includes(`summary_path=test/results/fetched/${goodSummary.run}/summary.json`) &&
        fs.existsSync(`${recordFile}.summary.json`),
    `${wrote.out}\n${recordText}`,
);

const fromWriter = pushIntegration(writer.dir, shell, unitMerge, writer.tip);
check('a record written from a run is accepted, with the summary beside it', fromWriter.status === 0, fromWriter.out);

fs.writeFileSync(recordFile, recordText.replace(/^summary=.*$/m, 'summary=0000000000000000'));
const wrongDigest = pushIntegration(writer.dir, shell, unitMerge, writer.tip);
check(
    'a record whose digest is not the summary beside it is refused, and the refusal says so',
    wrongDigest.status === 1 && wrongDigest.out.includes(unitMerge) && wrongDigest.out.includes('not this summary'),
    wrongDigest.out,
);

fs.writeFileSync(recordFile, recordText);
fs.rmSync(`${recordFile}.summary.json`, { force: true });
const noBeside = pushIntegration(writer.dir, shell, unitMerge, writer.tip);
check(
    'a record that names a run with no summary beside it is refused',
    noBeside.status === 1 && noBeside.out.includes('no summary.json of that run stands beside it'),
    noBeside.out,
);

fs.writeFileSync(recordFile, 'plans=test/plans\nreds=0\nbaseline=x\nnew=0\n');
const plainRecord = pushIntegration(writer.dir, shell, unitMerge, writer.tip);
check('a record that names no run is read as it always was', plainRecord.status === 0, plainRecord.out);

fs.rmSync(writer.dir, { recursive: true, force: true });

// A range that changes documents only needs neither record.
const docs = build('Merge lane/two\n\n- lane two\n\nLane-Reading: docs-only');
const docsOnly = pushIntegration(docs.dir, shell, docs.second, docs.tip);
check('a range that changes no build input is allowed with no record of either kind', docsOnly.status === 0, docsOnly.out);

for (const one of [allPresent, missing, folded, code, bare, docs]) fs.rmSync(one.dir, { recursive: true, force: true });

const failed = checks.filter((one) => !one.holds);
for (const one of failed) {
    console.log(`FAIL  ${one.name}`);
    console.log(`      ${one.detail.split('\n').filter(Boolean).slice(0, 6).join('\n      ')}`);
}
console.log(`integration-readings: ${checks.length} checks, ${failed.length} failed`);
process.exit(failed.length === 0 ? 0 : 1);
