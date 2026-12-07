// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The corpus is the directories in `test/tools/corpora.txt`, and a directory that is not there is
 * an error the reading names and stops on.
 *
 * The failure this pins is the silent one: a walk of a directory that has moved returns nothing,
 * and nothing reads exactly like "no diagnostic is mentioned anywhere". A reading that reported a
 * smaller number there would be believed. So the reading is run against a scratch tree whose corpus
 * list names one directory that is not there, and it has to stop, non-zero, with that directory
 * named in what it printed.
 *
 * The scratch tree carries the two files the registry reading needs (`registry.tsv` and the
 * `DiagType` enum in `base.h`) and a corpus of one file; everything else it walks is absent, which
 * is the point.
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { execFileSync } from './lib/child-process.mjs'
import { fileURLToPath } from 'node:url'

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')

function scratchTree(directories) {
    const scratch = fs.mkdtempSync(path.join(os.tmpdir(), 'diagnostics-corpus-'))
    const copy = (relative) => {
        const to = path.join(scratch, relative)
        fs.mkdirSync(path.dirname(to), { recursive: true })
        fs.copyFileSync(path.join(REPO_ROOT, relative), to)
    }
    copy(path.join('src', 'kernel', 'diagnostics', 'registry.tsv'))
    copy(path.join('src', 'kernel', 'include', 'camel', 'core', 'error', 'diagnostics', 'base.h'))
    fs.mkdirSync(path.join(scratch, 'test', 'tools'), { recursive: true })
    fs.writeFileSync(path.join(scratch, 'test', 'tools', 'corpora.txt'), `# the corpus\n${directories.join('\n')}\n`)
    fs.mkdirSync(path.join(scratch, 'test', 'cases'), { recursive: true })
    // One script under the case directory: the reading counts what it read, so the scratch corpus
    // has to hold a file it reads and not only a `.cml` program it does not.
    fs.writeFileSync(path.join(scratch, 'test', 'cases', 'a.mjs'), 'const needle = "SemanticDiag::UnresolvedReference"\n')
    return scratch
}

function runCoverage(scratch) {
    try {
        const stdout = execFileSync(
            process.execPath,
            [path.join(REPO_ROOT, 'scripts', 'diagnostics-catalog.mjs'), '--coverage', '--root', scratch],
            { encoding: 'utf8' }
        )
        return { status: 0, output: stdout }
    } catch (error) {
        return { status: error.status, output: `${error.stdout ?? ''}${error.stderr ?? ''}` }
    }
}

test('a corpus directory that is not there stops the coverage reading and is named', () => {
    const scratch = scratchTree(['test/cases', 'test/nowhere'])
    try {
        const { status, output } = runCoverage(scratch)
        assert.notEqual(status, 0, 'the reading exited 0 with a corpus directory missing')
        assert.match(output, /test\/nowhere/, `the missing directory is not named in:\n${output}`)
    } finally {
        fs.rmSync(scratch, { recursive: true, force: true })
    }
})

test('a corpus that is all there is read', () => {
    const scratch = scratchTree(['test/cases'])
    try {
        const { status, output } = runCoverage(scratch)
        assert.equal(status, 0, `the reading failed with every directory there:\n${output}`)
        assert.match(output, /diagnostic codes mentioned by no test: \d+ of \d+/)
    } finally {
        fs.rmSync(scratch, { recursive: true, force: true })
    }
})