// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The published ledger: commits whose MESSAGE cannot be read because it is already public, and whose
 * added lines are read like any other commit's.
 *
 * The two tools that read commit messages both need this file -- the range tool that runs a merge, and
 * the walk that the push hook calls -- so the reading lives here and neither of them parses it again. A
 * ledger that may name anything is a place to hide a trace: every name is checked to be a commit of the
 * repository the ledger lives in, which is the one whose history it describes (a caller may read another
 * tree and the ledger is still about the history it was written for).
 */
import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from './lib/child-process.mjs';

export function readPublished(file, label) {
    let text;
    try {
        text = fs.readFileSync(file, 'utf8');
    } catch (error) {
        if (error.code === 'ENOENT') return new Map();
        console.log(`${label}: the ledger ${file} could not be read: ${error.message}`);
        process.exit(2);
    }
    const published = new Map();
    for (const [index, raw] of text.split('\n').entries()) {
        const line = raw.replace(/\s+$/, '');
        if (!line.trim() || line.trimStart().startsWith('#')) continue;
        const name = line.trim().split(/\s+/)[0];
        if (!/^[0-9a-f]{40}$/.test(name)) {
            console.log(`${label}: ${file}:${index + 1}: '${name}' is not a full commit object name.`);
            process.exit(2);
        }
        let kind = '';
        try {
            kind = execFileSync('git', ['-C', path.dirname(file), 'cat-file', '-t', name], {
                encoding: 'utf8',
                stdio: ['ignore', 'pipe', 'pipe'],
            }).trim();
        } catch {
            kind = '';
        }
        if (kind !== 'commit') {
            console.log(
                `${label}: ${file}:${index + 1}: '${name}' is not a commit of this repository (it reads as '${kind || 'missing'}').`,
            );
            process.exit(2);
        }
        published.set(name, line.trim().slice(name.length).trim());
    }
    return published;
}