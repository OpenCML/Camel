// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What the pre-push hook asks of a push to `integration` now that the reading is not one of its
 * conditions: a merge that changes a path the build reads arrives built -- a commit at or above it,
 * before the tip, is recorded under `<git common dir>/camel-built/` -- and it carries no `Lane-Reading`
 * line at all, because the reading is written for the merge seat's reuse and the promotion's
 * comparison, not for this gate. The build rule is unchanged, and a change to a build input with
 * neither a build record nor anything else recorded still refuses.
 *
 * The real `scripts/hooks/pre-push` is run over a throwaway repository, by git's own sh, with the refs
 * a push sends on stdin. Three pushes:
 *
 *   1. a merge that adds a file under `src/`, with its commit recorded as built and no reading line:
 *      allowed (before the reading was dropped from the default this push was refused, and that
 *      refusal is what the change removed);
 *   2. the same merge with a reading line pointing at a record, and no build record: still refused by
 *      the build rule, naming the path the build reads -- the reading no longer stands in for a build;
 *   3. a merge that changes a build input with neither record: still refused.
 *
 * The trailer is read from the commit's own message, so a merge whose message merely mentions a
 * reading is not one that carries it; nothing here pushes, and no remote is contacted.
 *
 * Exit: 0 when every check holds, 1 when one does not.
 */
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync, spawnSync } from '../../scripts/lib/child-process.mjs';

const here = path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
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
    console.log('pre-push-records: 1 checks, 1 failed');
    process.exit(1);
}

// A tip, and a lane that adds a file the build reads; the merges are made by hand so the message and
// the records beside them are the variables under test.
function build(message, under) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'pre-push-records-'));
    git(dir, ['init', '--quiet', '--initial-branch=integration']);
    for (const [key, value] of [['user.name', 'records test'], ['user.email', 'records@example.invalid'], ['core.autocrlf', 'false'], ['commit.gpgsign', 'false']]) {
        git(dir, ['config', key, value]);
    }
    // The work-panel check runs `node <toplevel>/scripts/work.mjs --check`, and this fixture has no
    // panel to read; that rule belongs to `test/tools/work-check.test.mjs`, so the stub is that tool's
    // answer for a tree with nothing in flight.
    fs.mkdirSync(path.join(dir, 'scripts'), { recursive: true });
    fs.writeFileSync(path.join(dir, 'scripts', 'work.mjs'), 'process.exit(0);\n');
    fs.writeFileSync(path.join(dir, 'base.txt'), 'base\n');
    const tip = commit(dir, 'the tip');
    git(dir, ['checkout', '--quiet', '-b', 'lane/code', tip]);
    fs.mkdirSync(path.join(dir, under), { recursive: true });
    fs.writeFileSync(path.join(dir, under, 'unit.cpp'), 'int unit() { return 1; }\n');
    commit(dir, 'lane code');
    git(dir, ['checkout', '--quiet', 'integration']);
    const merged = merge(dir, 'lane/code', message);
    const common = path.resolve(dir, git(dir, ['rev-parse', '--git-common-dir']));
    return { dir, tip, merged, common };
}

// 1. Built, and no reading line at all: allowed.
const built = build('Merge lane/code\n\n- a unit, and no reading line on it', 'src');
fs.mkdirSync(path.join(built.common, 'camel-built'), { recursive: true });
fs.writeFileSync(path.join(built.common, 'camel-built', built.merged), 'Release\n');
const builtOnly = pushIntegration(built.dir, shell, built.merged, built.tip);
check(
    'a built merge that changes a build input needs no Lane-Reading line: the push is allowed',
    builtOnly.status === 0,
    builtOnly.out,
);
check(
    'the allowed push is not allowed with a warning about a missing reading',
    builtOnly.status === 0 && !/Lane-Reading/.test(builtOnly.out),
    builtOnly.out,
);

// 2. A reading, and no build record: still refused by the build rule.
const read = build(`Merge lane/code\n\n- a unit\n\nLane-Reading: camel-read/${'a'.repeat(40)}`, 'src');
fs.mkdirSync(path.join(read.common, 'camel-read'), { recursive: true });
fs.writeFileSync(path.join(read.common, 'camel-read', `${'a'.repeat(40)}`), 'scope=whole\nplans=test/plans/smoke\nreds=0\nnew=0\n');
const readingOnly = pushIntegration(read.dir, shell, read.merged, read.tip);
check(
    'a merge that changes a build input is refused while no build of it is recorded, even with a reading',
    readingOnly.status === 1 && readingOnly.out.includes(read.merged) && readingOnly.out.includes('src/unit.cpp'),
    readingOnly.out,
);
check(
    'that refusal is the build rule, and it does not ask for a reading',
    readingOnly.status === 1 && /which the build reads, and no commit from there to the tip was built/.test(readingOnly.out) && !/Lane-Reading/.test(readingOnly.out),
    readingOnly.out,
);

// 3. Neither record: still refused.
const bare = build('Merge lane/code\n\n- a unit, with no record of either kind', 'src');
const neither = pushIntegration(bare.dir, shell, bare.merged, bare.tip);
check(
    'a merge that changes a build input with neither a build nor a reading recorded is refused',
    neither.status === 1 && neither.out.includes(bare.merged) && neither.out.includes('src/unit.cpp'),
    neither.out,
);

// 4. A documentation merge needs neither record, as before.
const docs = fs.mkdtempSync(path.join(os.tmpdir(), 'pre-push-records-docs-'));
git(docs, ['init', '--quiet', '--initial-branch=integration']);
for (const [key, value] of [['user.name', 'records test'], ['user.email', 'records@example.invalid']]) git(docs, ['config', key, value]);
fs.mkdirSync(path.join(docs, 'scripts'), { recursive: true });
fs.writeFileSync(path.join(docs, 'scripts', 'work.mjs'), 'process.exit(0);\n');
fs.writeFileSync(path.join(docs, 'base.txt'), 'base\n');
const docsTip = commit(docs, 'the tip');
git(docs, ['checkout', '--quiet', '-b', 'lane/page', docsTip]);
fs.writeFileSync(path.join(docs, 'page.md'), 'a page\n');
commit(docs, 'lane page');
git(docs, ['checkout', '--quiet', 'integration']);
const docsMerge = merge(docs, 'lane/page', 'Merge lane/page\n\n- a page');
const onTop = pushIntegration(docs, shell, docsMerge, docsTip);
check('a documentation merge needs no record of either kind', onTop.status === 0, onTop.out);

for (const dir of [built.dir, read.dir, bare.dir, docs]) fs.rmSync(dir, { recursive: true, force: true });

let failed = 0;
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`);
        continue;
    }
    failed += 1;
    console.log(`FAIL  ${one.name}`);
    if (one.detail) {
        for (const line of String(one.detail).split('\n').slice(0, 20)) if (line.trim()) console.log(`      ${line}`);
    }
}
console.log(`pre-push-records: ${checks.length} checks, ${failed} failed`);
process.exit(failed === 0 ? 0 : 1);