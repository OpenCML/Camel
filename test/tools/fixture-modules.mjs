// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * A fixture tree that carries the modules its tools import.
 *
 * A test that runs a shipped tool copies it into a scratch directory and runs it there, so that the
 * tool finds the fixture's root and not this checkout's. A copy that takes the named file alone
 * leaves the tool's imports behind, and the run then dies as a module error that says nothing about
 * the behaviour under test:
 *
 *     Error [ERR_MODULE_NOT_FOUND]: Cannot find module '<fixture>/scripts/lib/child-process.mjs'
 *     imported from <fixture>/scripts/promotion-record.mjs
 *
 * The set of imports is not written down here. It is read out of each file, so a tool that gains an
 * import is carried without an edit here, and a fixture cannot drift from the tree it copies.
 *
 * Both spellings are followed: `from './x.mjs'` and the side-effect `import './x.mjs'`. The second
 * is not decoration -- `test/tools/backend-differential.mjs` imports `./git-env.mjs` for its effect,
 * and a copier that knew only `from '...'` left it behind. A specifier that does not start with `.`
 * (`node:fs`, a package) names something outside the fixture's tree and is not followed.
 */

import fs from 'node:fs';
import path from 'node:path';

const SPECIFIERS = [
    /\bfrom\s*['"](\.[^'"]*)['"]/g,
    /\bimport\s*['"](\.[^'"]*)['"]/g,
    /\brequire\s*\(\s*['"](\.[^'"]*)['"]\s*\)/g,
];

/** The relative specifiers one file names, as written. */
export function relativeSpecifiers(text) {
    const found = [];
    for (const pattern of SPECIFIERS) {
        for (const match of text.matchAll(pattern)) found.push(match[1]);
    }
    return found;
}

/**
 * Copies `startFiles` and everything they import into `destRoot`, laid out as they are under
 * `repoRoot`, and returns the repository-relative paths it wrote.
 *
 * `startFiles` are repository-relative: a fixture's copy of a tool, and any file the fixture needs
 * beside it that imports nothing of its own (a hook script, a shell entry point). A specifier that
 * names no file is skipped rather than fatal: the file whose import it is will report the missing
 * module, which is the reading the test is asking for when it has removed one on purpose.
 */
export function copyWithImports(repoRoot, destRoot, startFiles) {
    const queue = startFiles.map((rel) => path.resolve(repoRoot, rel));
    const seen = new Set();
    const copied = [];
    while (queue.length > 0) {
        const from = queue.shift();
        if (seen.has(from)) continue;
        seen.add(from);
        let stat;
        try {
            stat = fs.statSync(from);
        } catch {
            continue;
        }
        if (!stat.isFile()) continue;
        const dest = path.join(destRoot, path.relative(repoRoot, from));
        fs.mkdirSync(path.dirname(dest), { recursive: true });
        fs.copyFileSync(from, dest);
        copied.push(path.relative(repoRoot, from));
        const text = fs.readFileSync(from, 'utf8');
        for (const spec of relativeSpecifiers(text)) {
            queue.push(path.resolve(path.dirname(from), spec));
        }
    }
    return copied;
}