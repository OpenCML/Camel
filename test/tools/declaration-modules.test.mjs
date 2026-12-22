// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The declaration modules are enumerated from the program the compiler loads, not from the files a
// directory holds. This is a guard against going back to the directory listing: `declarationModules`
// takes the program as an argument, so a fixture that imports one module must yield that one module,
// whatever `src/stdlib` holds. The zero case is pinned too -- a module that declares nothing stays in
// the set with a count of 0 instead of being dropped or raised over (the engine module `autodiff`).

import { test } from 'node:test'
import assert from 'node:assert/strict'
import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { declarationModules } from '../../scripts/stdlib-declarations.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const LOADED_BY = path.join(ROOT, 'test', 'cases', 'modules', 'stdlib', 'registry_all.cml')

const importedModules = (program) =>
    [
        ...new Set(
            fs
                .readFileSync(program, 'utf8')
                .split('\n')
                .map((line) => line.match(/^\s*import\s+([A-Za-z_]\w*)\s*$/))
                .filter(Boolean)
                .map((match) => match[1]),
        ),
    ].sort()

const declarationsIn = (file) => (fs.readFileSync(file, 'utf8').match(/^\s*export\s+(?:native\s+)?func\s/gm) || []).length

test('a program that imports one module enumerates that one module, not the directory', () => {
    // A fixture program, not the tree's: `src/stdlib` holds thirty-odd `.cml` files, so a listing of the
    // directory would answer with many names. The enumeration is a function of the program's imports.
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'camel-declaration-modules-'))
    const fixture = path.join(dir, 'one_module.cml')
    fs.writeFileSync(fixture, 'import bytes\n\nfunc main() => void {\n}\n')
    try {
        const names = declarationModules(fixture).map((module) => module.name)
        assert.deepEqual(names, ['bytes'], `a program importing bytes yielded ${names.join(', ')}`)
        const fromDirectory = fs.readdirSync(path.join(ROOT, 'src', 'stdlib')).filter((file) => file.endsWith('.cml'))
        assert.ok(
            fromDirectory.length > 1,
            'the directory holds only one declaration file; this fixture cannot tell the two sources apart',
        )
    } finally {
        fs.rmSync(dir, { recursive: true, force: true })
    }
})

test('the tree program yields exactly the modules it imports that have a C++ side', () => {
    const reported = declarationModules().map((module) => module.name).sort()
    const loaded = importedModules(LOADED_BY)
    for (const name of reported) {
        assert.ok(loaded.includes(name), `${name} is reported as a declaration module but no program imports it`)
    }
    // ...and the directory holds names the program does not import (`vjp`, `std`, `prelude`, `opt`):
    // none of them is a module of the compiler, and none of them is enumerated.
    const notModules = fs
        .readdirSync(path.join(ROOT, 'src', 'stdlib'))
        .filter((file) => file.endsWith('.cml'))
        .map((file) => file.slice(0, -'.cml'.length))
        .filter((name) => !loaded.includes(name))
    assert.ok(notModules.length > 0, 'the directory holds no name outside the import list; the two sources agree by accident')
    for (const name of notModules) {
        assert.ok(!reported.includes(name), `${name} is a file in the directory but not a module the compiler loads`)
    }
})

test('a module that declares nothing is reported with 0, not dropped and not thrown over', () => {
    const modules = declarationModules()
    for (const module of modules) {
        assert.ok(fs.existsSync(module.source), `${module.name}: no declaration file at ${module.source}`)
    }
    const counts = new Map(modules.map((module) => [module.name, declarationsIn(module.source)]))
    // `autodiff` is the engine module: its transforms are declared by `vjp` and `transforms`, so its own
    // file declares none. It stays in the set with 0 -- a count of nothing is a fact, not an error.
    assert.ok(counts.has('autodiff'), 'autodiff is not enumerated: the engine module would be invisible to the count')
    assert.equal(counts.get('autodiff'), 0, 'autodiff declares a function now: the comment above is out of date')
    assert.ok(
        modules.some((module) => counts.get(module.name) === 0),
        'no module reports 0 declarations: the zero case is untested',
    )
    for (const [name, count] of counts) {
        assert.ok(Number.isInteger(count) && count >= 0, `${name}: ${count} is not a count`)
    }
})