// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What the merge seat reads when it asks whether a batch needs a build: which changed files the build
// would see, and which of them a generator would.
//
// The question is only worth asking when the reading is complete. A script the walk cannot read, and
// a missing list of generated files, are read here on purpose -- a directory where an entry point
// should be, a tree with no `scripts/generated-files.json` -- because the answer that matters is what
// the seat does with them: every changed file reaches the build, and the reason is said, rather than
// an empty set that skips the compile and prints nothing.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

import { spawnSync } from './child-process.mjs'
import { NOT_LOADED_BY_BUILD, buildTouch, generatorPaths, generatorTouch, scriptClosure } from './build-scope.mjs'

let checks = 0
let failed = 0
function check(name, ok, detail = '') {
    checks += 1
    if (!ok) failed += 1
    console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${ok ? '' : `: ${detail}`}`)
}

const made = []

/** A throwaway tree with the given files; a path ending in '/' is made as a directory. */
function tree(files) {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'build-scope-'))
    made.push(root)
    for (const [rel, text] of Object.entries(files)) {
        const full = path.join(root, rel)
        if (text === null) {
            fs.mkdirSync(full, { recursive: true })
            continue
        }
        fs.mkdirSync(path.dirname(full), { recursive: true })
        fs.writeFileSync(full, text)
    }
    return root
}

const SCRIPT = "import { one } from './lib/used.mjs'\nexport const two = one\n"

// 1. A tree whose scripts can all be read: the closure follows the import, and nothing is unreadable.
{
    const root = tree({
        'scripts/build.js': SCRIPT,
        'scripts/collect-out.js': 'export const collected = 1\n',
        'scripts/diagnostics-catalog.mjs': 'export const catalog = 1\n',
        'scripts/lib/used.mjs': 'export const one = 1\n',
        'internal/collab/note.md': 'not a build input\n',
    })
    const closure = scriptClosure(root, ['scripts/build.js'])
    check(
        'a readable closure follows the import and reports no gap',
        closure.files.has('scripts/build.js') && closure.files.has('scripts/lib/used.mjs') && closure.unreadable.length === 0,
        JSON.stringify({ files: [...closure.files], unreadable: closure.unreadable }),
    )
    const touch = buildTouch(['internal/collab/note.md'], root)
    check(
        'a file no build reads, in a tree read in full: no hit, so the compile may be skipped',
        touch.hits.length === 0 && touch.unreadable.length === 0,
        JSON.stringify(touch),
    )
    const input = buildTouch(['src/stdlib/std.cml'], root)
    check('a build input is a hit whatever the closure says', input.hits.length === 1 && input.hits[0].set === 'build-input', JSON.stringify(input))
}

// 2. An entry point that cannot be read -- a directory where the script should be. What it loads is
//    unknown, so every changed file is taken as reaching the build.
{
    const root = tree({
        'scripts/build.js/': null,
        'scripts/collect-out.js': '',
        'scripts/diagnostics-catalog.mjs': '',
        'internal/collab/note.md': 'not a build input\n',
    })
    const closure = scriptClosure(root, ['scripts/build.js'])
    check(
        'an entry point that cannot be read is named, with the reason',
        closure.unreadable.length === 1 && closure.unreadable[0].file === 'scripts/build.js' && closure.unreadable[0].reason === 'EISDIR',
        JSON.stringify(closure.unreadable),
    )
    const touch = buildTouch(['internal/collab/note.md'], root)
    check(
        'a scope that could not be read makes every changed file a hit',
        touch.hits.length === 1 && touch.hits[0].set === 'scope-unreadable' && touch.unreadable.length === 1,
        JSON.stringify(touch),
    )
}

// 3. The generated-file list that is not there. The scripts that write the generated files are then
//    unknown, so the step runs.
{
    const root = tree({ 'scripts/gen.mjs': 'export const generated = 1\n' })
    const paths = generatorPaths(root)
    check(
        'a missing generated-file list is named, with the reason',
        paths.unreadable.length === 1 && paths.unreadable[0].file === 'scripts/generated-files.json' && paths.unreadable[0].reason === 'ENOENT',
        JSON.stringify(paths.unreadable),
    )
    const touch = generatorTouch(['src/stdlib/std.cml'], root)
    check(
        'an unread list of generated files keeps the generated-file step',
        touch.files.length === 1 && touch.unreadable.length === 1,
        JSON.stringify(touch),
    )
}

// 4. A list that can be read: its own scripts and files are the reading, and the rest is not.
{
    const root = tree({
        'scripts/generated-files.json': JSON.stringify({
            generated: [{ file: 'src/generated/registry.tsv', regenerate: 'node scripts/gen.mjs', check: 'node scripts/gen.mjs --check' }],
        }),
        'scripts/gen.mjs': "import { helper } from './lib/gen-helper.mjs'\n",
        'scripts/lib/gen-helper.mjs': 'export const helper = 1\n',
        'internal/collab/note.md': 'not a generator\n',
    })
    const paths = generatorPaths(root)
    check(
        'a readable list names the script, what it loads, and the file it writes',
        paths.unreadable.length === 0 && paths.files.has('scripts/gen.mjs') && paths.files.has('scripts/lib/gen-helper.mjs') && paths.files.has('src/generated/registry.tsv'),
        JSON.stringify([...paths.files]),
    )
    check(
        'a generator script is a hit and an unrelated file is not',
        generatorTouch(['scripts/lib/gen-helper.mjs'], root).files.length === 1 && generatorTouch(['internal/collab/note.md'], root).files.length === 0,
        JSON.stringify(generatorTouch(['internal/collab/note.md'], root)),
    )
}

// 5. An entry's `inputs` make a changed path a hit, and name the entry it can make stale.
{
    const root = tree({
        'scripts/generated-files.json': JSON.stringify({
            generated: [
                { file: 'golden/hashes.txt', regenerate: 'node scripts/gen.mjs', check: 'node scripts/gen.mjs --check', host: true, inputs: ['**/*.cml'] },
                { file: 'table.json', regenerate: 'node scripts/gen.mjs', check: 'node scripts/gen.mjs --check', inputs: ['test/plans/**'] },
            ],
        }),
        'scripts/gen.mjs': 'export {}\n',
    })
    const added = generatorTouch(['test/cases/each/new_case.cml', 'top.cml'], root)
    check(
        'a changed .cml is a hit on the entry whose inputs name it, at any depth',
        added.files.length === 2 && added.inputHits.length === 2 && added.inputHits.every((one) => one.entry === 'golden/hashes.txt' && one.host === true && one.glob === '**/*.cml'),
        JSON.stringify(added),
    )
    const plan = generatorTouch(['test/plans/feat/parse/plan.json'], root)
    check('a path under a directory glob is a hit on that entry only', plan.inputHits.length === 1 && plan.inputHits[0].entry === 'table.json', JSON.stringify(plan))
    const page = generatorTouch(['docs/guide/intro.md', 'test/plans.txt'], root)
    check('a page and a path outside every glob are not hits', page.files.length === 0 && page.inputHits.length === 0, JSON.stringify(page))
}

// The imports taken out of the build's closure: the command the build runs must not load them, or a
// change to one would skip a compile it can be seen in.
{
    const repo = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
    const hook =
        "import { registerHooks } from 'node:module';" +
        "registerHooks({ load(url, context, next) { process.stderr.write('LOADED ' + url + '\\n'); return next(url, context) } })"
    for (const [script, kept] of Object.entries(NOT_LOADED_BY_BUILD)) {
        const run = spawnSync(process.execPath, ['--import', `data:text/javascript,${encodeURIComponent(hook)}`, script, '--check'], { cwd: repo, encoding: 'utf8' })
        const loaded = run.stderr.split('\n').filter((line) => line.startsWith('LOADED '))
        check(
            `${script} --check, which the build runs, loads none of ${kept.join(', ')}`,
            loaded.some((line) => line.endsWith(script)) && !loaded.some((line) => kept.some((one) => line.endsWith(one))),
            loaded.join(' ') || run.stderr.slice(0, 400),
        )
        check(`and a change to ${kept[0]} is no build script`, buildTouch(kept, repo).hits.length === 0, JSON.stringify(buildTouch(kept, repo)))
    }
}

for (const root of made) fs.rmSync(root, { recursive: true, force: true })

console.log('')
console.log(`build-scope.test: ${checks} checks, ${failed} failed`)
if (failed > 0) process.exit(1)