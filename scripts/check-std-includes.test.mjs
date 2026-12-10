// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `std::remove` is two functions of two headers, and the check has to tell them apart without
 * parsing C++.
 *
 * The defect these cases were written against: `src/tools/camel-cli/cpu_report.cpp` calls
 * `std::remove(temporary.c_str())` -- `<cstdio>`'s one-argument form, with `<cstdio>` included --
 * and the table answered it with `uses std::sort without <algorithm>` and `uses type traits
 * without <type_traits>`, both on that line, asking for two headers the file never uses. The
 * type-traits arm matched a bare `remove` as if it were a trait; every removal trait is spelled
 * `remove_*`, so that arm now names them. A bare `remove` is answered by either `<algorithm>` or
 * `<cstdio>`, because a regular expression cannot count the commas at its own depth.
 *
 * What the rule costs is one miss, and the last case asserts it rather than hiding it: a file that
 * includes `<cstdio>` and writes the three-argument form without `<algorithm>` is not reported.
 * If a later change makes that case report, the residue is gone -- read the header comment of the
 * check and delete the note with it.
 *
 * A fixture directory is passed as the checker's target, so no case needs a build tree and no case
 * writes inside the repository.
 */
import { test } from 'node:test'
import assert from 'node:assert/strict'
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { spawnSync } from './lib/child-process.mjs'

const CHECK = path.join(import.meta.dirname, 'check-std-includes.mjs')

// Writes the named files into a fresh directory and runs the check on it. The directory is outside
// the tree, so the only things read are the fixtures.
const check = (files) => {
    const dir = mkdtempSync(path.join(os.tmpdir(), 'std-includes-'))
    try {
        for (const [name, text] of Object.entries(files)) {
            const file = path.join(dir, name)
            mkdirSync(path.dirname(file), { recursive: true })
            writeFileSync(file, text)
        }
        const run = spawnSync(process.execPath, [CHECK, dir], { encoding: 'utf8' })
        return { status: run.status, stdout: run.stdout, stderr: run.stderr }
    } finally {
        rmSync(dir, { recursive: true, force: true })
    }
}

test('a one-argument std::remove is <cstdio>, so <cstdio> is enough', () => {
    const run = check({ 'probe.cpp': '#include <cstdio>\n\nint probe(const char *p) { return std::remove(p); }\n' })
    assert.equal(run.status, 0, `expected a clean reading, got exit ${run.status}\n${run.stdout}${run.stderr}`)
    assert.doesNotMatch(run.stdout, /uses std::sort/)
    assert.doesNotMatch(run.stdout, /uses type traits/)
})

test('the three-argument std::remove still wants <algorithm>', () => {
    const run = check({
        'probe.cpp':
            '#include <vector>\n\nint probe(std::vector<int> &v) { return static_cast<int>(std::remove(v.begin(), v.end(), 3) - v.begin()); }\n',
    })
    assert.equal(run.status, 1, `expected a finding, got exit ${run.status}\n${run.stdout}${run.stderr}`)
    assert.match(run.stdout, /uses std::remove without <algorithm>/)
})

test('remove_if wants <algorithm>, and <cstdio> does not stand in for it', () => {
    const run = check({
        'probe.cpp':
            '#include <cstdio>\n#include <vector>\n\nint probe(std::vector<int> &v, const char *p) { std::remove(p); return static_cast<int>(std::remove_if(v.begin(), v.end(), [](int x) { return x < 0; }) - v.begin()); }\n',
    })
    assert.equal(run.status, 1, `expected a finding, got exit ${run.status}\n${run.stdout}${run.stderr}`)
    assert.match(run.stdout, /uses std::sort without <algorithm>/)
})

test('the removal traits are still traits, and still want <type_traits>', () => {
    const run = check({ 'probe.cpp': 'int probe() { return std::remove_cv_t<const int>(3); }\n' })
    assert.equal(run.status, 1, `expected a finding, got exit ${run.status}\n${run.stdout}${run.stderr}`)
    assert.match(run.stdout, /uses type traits without <type_traits>/)
})

// The residue of answering a bare `remove` with either header. Asserted so that removing it is a
// decision somebody makes, not a reading that changes under a refactor.
test('the miss this rule keeps: <cstdio> present and the three-argument form without <algorithm>', () => {
    const run = check({
        'probe.cpp':
            '#include <cstdio>\n#include <vector>\n\nint probe(std::vector<int> &v) { return static_cast<int>(std::remove(v.begin(), v.end(), 3) - v.begin()); }\n',
    })
    assert.equal(run.status, 0, `the residue is gone -- update this case and the note in the check\n${run.stdout}${run.stderr}`)
})