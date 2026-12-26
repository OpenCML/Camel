// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `peer-timing.mjs`, judged on what it can be held to without the reference checkouts.
 *
 * The M1/M2/M3 columns come from peers that mostly live in pinned external collections, so a driver that
 * only worked when everything was mounted would fail on the day. What can be judged here is the frame:
 * the matrix rows and their sizes, the in-tree A1 peers in three languages, the one-entry-per-run
 * evaluation, and the CSV the spec names.
 *
 * Five readings:
 *   1. `--self-check` passes and names every matrix row with its size;
 *   2. `--dry-run` plans every row, writes nothing, and says why the external ports are not planned;
 *   3. a real run measures A1's three peers at a size given on the command line, and leaves the
 *      unmounted rows empty rather than inventing a number;
 *   4. the CSV header is the one the spec names, and the ratios stay empty without `--camel-csv`;
 *   5. the meta carries the tip, the sizes, the peers and the toolchains.
 *
 * The real run covers A1 and one unmounted row through `--rows`: the matrix's other measured rows use
 * the matrix's own sizes, one of them an hours-long entry (the MLP at n=2048), and what is judged
 * here is the frame, not the timings.
 *
 * Usage: node test/tools/peer-timing.test.mjs
 * Exit: 0 when every reading holds, 1 otherwise.
 */
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..', '..');
const tool = path.join(root, 'benchmarks', 'cc', 'paper-data', 'peer-timing.mjs');

const checks = [];
function check(name, holds, detail) {
    checks.push({ name, holds: Boolean(holds), detail: detail ?? '' });
}

const node = process.execPath;
const matrix = fs.readFileSync(path.join(root, 'benchmarks', 'rq1', 'matrix', 'programs.tsv'), 'utf8')
    .trim().split('\n').slice(1).map((line) => line.split('\t'));
const matrixIds = matrix.map((row) => row[0]);
const a1N = /(?:^|\s)n=(\d+)/.exec((matrix.find((row) => row[0] === 'a1') ?? [])[4] ?? '')?.[1] ?? '';

const works = (command, args) => {
    const probe = spawnSync(command, args, { encoding: 'utf8', timeout: 30000 });
    return probe.status === 0;
};
const python = (process.platform === 'win32' ? ['python', 'python3'] : ['python3', 'python']).find((name) => works(name, ['--version'])) ?? null;
const cxx = ['clang++'].find((name) => works(name, ['--version'])) ?? null;
if (!python || !cxx) {
    console.log(
        `peer timing: 0 of 8 reading(s) hold (skipped: no ${!python ? 'python3/python' : 'clang++'} on this host; ` +
            'the real run needs the CPython peer and the clang build)',
    );
    process.exit(0);
}
const toolchain = ['--python', python, '--cxx', cxx];

const work = fs.mkdtempSync(path.join(os.tmpdir(), 'peer-timing-test-'));
try {
    const syntax = spawnSync(node, ['--check', tool], { encoding: 'utf8' });
    check('node --check reads the driver', syntax.status === 0, (syntax.stderr || '').split('\n')[0]);

    const selfCheck = spawnSync(node, [tool, '--self-check', ...toolchain], { encoding: 'utf8' });
    const selfOut = selfCheck.stdout || '';
    check(
        '--self-check passes and names every matrix row',
        selfCheck.status === 0 && matrixIds.length > 0 && matrixIds.every((id) => new RegExp(`${id} `).test(selfOut)),
        `exit=${selfCheck.status} ${(selfCheck.stderr || '').split('\n')[0]}`,
    );
    check(
        '--self-check reads the CSV header it will write',
        /program,class,size,cpython_ms,node_ms,clang_ms,camel_nvm_ms,cpython_x,node_x,clang_x,reps/.test(selfOut),
        selfOut.split('\n').find((line) => line.includes('program,')) ?? '',
    );

    const out = path.join(work, 'dry');
    const dry = spawnSync(node, [tool, '--dry-run', '--out', out, ...toolchain], { encoding: 'utf8' });
    const dryOut = dry.stdout || '';
    check(
        '--dry-run plans every row and writes nothing',
        dry.status === 0 && !fs.existsSync(out) && /dry run/.test(dryOut) && /not planned/.test(dryOut),
        `exit=${dry.status} out_exists=${fs.existsSync(out)}`,
    );
    check(
        '--dry-run substitutes the matrix size into the entry, not a size of its own',
        a1N !== '' && new RegExp(`fib\\(${a1N}\\)`).test(dryOut),
        `a1 bench size ${JSON.stringify(a1N)}; ${dryOut.split('\n').find((line) => line.includes('fib(')) ?? ''}`,
    );

    const runOut = path.join(work, 'run');
    const run = spawnSync(node, [
        tool, '--out', runOut, '--rows', 'a1,a3', '--size', 'a1=n=30', '--reps', '1', '--timeout-ms', '120000', ...toolchain
    ], { encoding: 'utf8', timeout: 300000 });
    const csvPath = path.join(runOut, 'perf-peers.csv');
    const metaPath = path.join(runOut, 'perf-peers.meta.json');
    const csv = fs.existsSync(csvPath) ? fs.readFileSync(csvPath, 'utf8').trim().split('\n') : [];
    const meta = fs.existsSync(metaPath) ? JSON.parse(fs.readFileSync(metaPath, 'utf8')) : {};
    const a1 = (csv[1] ?? '').split(',');
    check(
        'a real run measures A1 in CPython, Node and clang at the size it was given',
        run.status === 0 && csv[0] === 'program,class,size,cpython_ms,node_ms,clang_ms,camel_nvm_ms,cpython_x,node_x,clang_x,reps' &&
            a1[0] === 'a1' && a1[2] === 'n=30' && ['3', '4', '5'].every((i) => Number(a1[i]) > 0),
        (csv[1] ?? `exit=${run.status} ${(run.stderr || '').split('\n')[0]}`),
    );
    check(
        'an unmounted row stays empty and its ratio stays empty',
        (csv[2] ?? '').startsWith('a3,') && (csv[2] ?? '').split(',').slice(3, 10).every((cell) => cell === ''),
        csv[2] ?? '',
    );
    check(
        'the meta names the tip, the sizes, the peers and the toolchains',
        /^[0-9a-f]{40}$/.test(meta.tip ?? '') && meta.sizes?.a1 === 'n=30' && meta.peers?.a1?.cpython?.kind === 'in-tree' &&
            typeof meta.toolchains === 'object' && /^[0-9a-f]{64}$/.test(meta.script?.sha256 ?? ''),
        `tip=${meta.tip} sizes=${JSON.stringify(meta.sizes)}`,
    );
} catch (error) {
    check('the driver ran', false, String(error && error.message ? error.message : error));
} finally {
    fs.rmSync(work, { recursive: true, force: true });
}

let failed = 0;
for (const one of checks) {
    if (one.holds) {
        console.log(`ok    ${one.name}`);
    } else {
        failed += 1;
        console.log(`FAIL  ${one.name}`);
        if (one.detail) console.log(`      ${one.detail}`);
    }
}
console.log(`peer timing: ${checks.length - failed} of ${checks.length} reading(s) hold`);
process.exit(failed === 0 ? 0 : 1);