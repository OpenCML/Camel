// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * What a run directory keeps per case: the verdict and the timing for a green one, the whole output for
 * a red one, a crash and a reading.
 *
 * The writer follows one list (`caseTextFiles`), so the two properties this file asks for are the two
 * the runner has: a passing case's directory holds `meta.json` and nothing else, and a red case's holds
 * the text that made it red. A run written before this rule kept both for every case, which is how one
 * reading of a few megabytes grew to four gigabytes.
 */
import { test } from 'node:test';
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { caseTextFiles } from './runner-output.mjs';

// The writer's half, reduced to the decision: `meta.json` always, and the files `caseTextFiles` names.
function writeCase(dir, status, result = {}) {
    fs.mkdirSync(dir, { recursive: true });
    fs.writeFileSync(path.join(dir, 'meta.json'), JSON.stringify({ status, wall_ms: result.wallMs ?? 1 }));
    for (const name of caseTextFiles(status, result)) {
        const fromVerification = name.startsWith('verify_');
        const field = name.replace('verify_', '').replace('.txt', '');
        const source = fromVerification ? (result.verification ?? {}) : result;
        fs.writeFileSync(path.join(dir, name), source[field] ?? '');
    }
    return fs.readdirSync(dir).sort();
}

test('a passing case keeps its verdict and its timing, and no text', () => {
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'case-text-pass-'));
    try {
        const files = writeCase(path.join(work, 'pass', 'plan', 'a_case'), 'pass', {
            stdout: 'PASS a_case',
            stderr: '',
            output: 'PASS a_case',
            wallMs: 42,
        });
        assert.deepEqual(files, ['meta.json']);
        const meta = JSON.parse(fs.readFileSync(path.join(work, 'pass', 'plan', 'a_case', 'meta.json'), 'utf8'));
        assert.equal(meta.status, 'pass');
        assert.equal(meta.wall_ms, 42);
    } finally {
        fs.rmSync(work, { recursive: true, force: true });
    }
});

test('a red case keeps its whole output, and so does a crash', () => {
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'case-text-red-'));
    try {
        const red = writeCase(path.join(work, 'fail', 'plan', 'a_case'), 'fail', {
            stdout: 'expected 1, got 2',
            stderr: 'boom',
            output: 'expected 1, got 2\nboom',
            wallMs: 7,
        });
        assert.deepEqual(red, ['meta.json', 'output.txt', 'stderr.txt', 'stdout.txt']);
        const crashed = writeCase(path.join(work, 'fail', 'plan', 'crashed'), 'fail', {
            stdout: '',
            stderr: 'segmentation fault',
            output: 'segmentation fault',
            wallMs: 9,
        });
        assert.ok(crashed.includes('stderr.txt'));
        assert.equal(fs.readFileSync(path.join(work, 'fail', 'plan', 'crashed', 'stderr.txt'), 'utf8'), 'segmentation fault');
    } finally {
        fs.rmSync(work, { recursive: true, force: true });
    }
});

test('a reading keeps its output even when it passes, and a verification comes with it', () => {
    const work = fs.mkdtempSync(path.join(os.tmpdir(), 'case-text-reading-'));
    try {
        const reading = writeCase(path.join(work, 'pass', 'plan', 'a_case'), 'pass', {
            stdout: 'mean 1.5 ms',
            stderr: '',
            output: 'mean 1.5 ms',
            benchmark: { mean_ms: 1.5, ci95_ms: 0.1 },
            wallMs: 30,
        });
        assert.ok(reading.includes('stdout.txt'));
        const verified = writeCase(path.join(work, 'fail', 'plan', 'verified'), 'fail', {
            stdout: 'x',
            stderr: '',
            output: 'x',
            verification: { stdout: 'checked', stderr: '' },
            wallMs: 5,
        });
        assert.ok(verified.includes('verify_stdout.txt'));
        assert.equal(fs.readFileSync(path.join(work, 'fail', 'plan', 'verified', 'verify_stdout.txt'), 'utf8'), 'checked');
    } finally {
        fs.rmSync(work, { recursive: true, force: true });
    }
});

test('the rule is one list: three text files for a red case, two more when it verified', () => {
    assert.deepEqual(caseTextFiles('pass', {}), []);
    // `--keep-output`: a reading that counts failures needs what the passing runs printed too.
    assert.deepEqual(caseTextFiles('pass', {}, { keepOutput: true }), ['stdout.txt', 'stderr.txt', 'output.txt']);
    assert.deepEqual(caseTextFiles('pass', { benchmark: { mean_ms: 1 } }), ['stdout.txt', 'stderr.txt', 'output.txt']);
    assert.deepEqual(caseTextFiles('fail', {}), ['stdout.txt', 'stderr.txt', 'output.txt']);
    assert.deepEqual(caseTextFiles('fail', { verification: {} }), [
        'stdout.txt',
        'stderr.txt',
        'output.txt',
        'verify_stdout.txt',
        'verify_stderr.txt',
    ]);
    assert.deepEqual(caseTextFiles('notcomparable', {}), ['stdout.txt', 'stderr.txt', 'output.txt']);
});