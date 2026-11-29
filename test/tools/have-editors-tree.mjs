#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Precondition of the tests that assert the editor extension's grammar tables, its manifest and the
// scopes it gives representative programs (`test/plans/feat/tools/grammar.plan.toml`).
//
// The extension is a package of its own and is not part of this tree, so those tests have nothing to
// read here. Without this question they start a script path the tree does not carry, and the run
// reports a module error where it should report coverage it could not take. The probe answers with
// the sentence the skip prints, and that sentence names every file it looked for.
//
// Exit 0 where the four files the tests start are in the tree, 1 elsewhere.

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..')
const NEEDED = [
    'editors/vscode/scripts/check-grammar.mjs',
    'editors/vscode/scripts/check-manifest.mjs',
    'editors/vscode/scripts/tokenize.mjs',
    'editors/vscode/scripts/have-deps.mjs',
]
const missing = NEEDED.filter((rel) => !fs.existsSync(path.join(ROOT, rel)))
if (missing.length === 0) {
    process.exit(0)
}
console.error(
    `this tree does not carry the editor extension (${missing.join(', ')}): the grammar and manifest ` +
        `tests read it from the extension's own repository, and here they have nothing to read`,
)
process.exit(1)