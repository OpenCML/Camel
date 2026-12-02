#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * `tables/<name>.sh`: the sh entries, generated from the sixteen table scripts beside them.
 *
 * Each `tables/<name>.ps1` is the implementation; its `.sh` hands the whole argument list to it, so a shell
 * can start a table without a second copy of the table. Hand-written, the sixteen headers had drifted -- a
 * `$t` that never expanded and a `\tables` that one escaping layer turned into a tab -- so the wrappers are
 * generated here: the text is one template and the table's name reaches it as a `$`-interpolation that no
 * shell or PowerShell layer reads a second time.
 *
 * The header states what the sh entry does (delegate) and leaves the question of what the *table* needs from
 * the host to `README.md`'s "Where it runs" list, which is the one place that list is written.
 *
 * Usage
 *   node internal/reports/cc-repro/tables/make-sh.mjs           write the sixteen files
 *   node internal/reports/cc-repro/tables/make-sh.mjs --check   compare, write nothing, exit 1 on drift
 */

import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))

/// The whole of one entry: a copyright header, what it does, and the delegation.
const template = (name) => `#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT
#
# ${name}.sh -- the sh entry to tables/${name}.ps1. It hands the whole argument list to that script: one
# implementation, so the two entries cannot drift. Identity is the ps1's -- revision + dirty + footprint (a
# dirty tree is refused, and the exe sha256 is a note beside it, not the identity).
#
# What this table needs from the host, and whether a Linux host can take the reading at all, is stated once in
# README.md ("Where it runs"). This entry adds nothing to that list: it needs \`pwsh\` and hands the arguments on.
#
# Usage: bash internal/reports/cc-repro/tables/${name}.sh [the table's parameters, as ${name}.ps1 takes them]
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)

if ! command -v pwsh >/dev/null 2>&1; then
  echo "[cc-repro] pwsh is not on PATH: the instruments are driven from PowerShell" >&2
  exit 2
fi

exec pwsh -NoProfile -File "$here/${name}.ps1" "$@"
`

/// The tables, from the ps1 files that are not the shared helpers.
const names = fs
    .readdirSync(here)
    .filter((file) => file.endsWith('.ps1') && !file.startsWith('_'))
    .map((file) => file.slice(0, -'.ps1'.length))
    .sort()
/// A `.sh` with no `.ps1` behind it is a wrapper for a table that is not here: the same drift, seen from
/// the other side.
const orphans = fs
    .readdirSync(here)
    .filter((file) => file.endsWith('.sh') && !names.includes(file.slice(0, -'.sh'.length)))

const check = process.argv.includes('--check')
const drifted = []
for (const name of names) {
    const file = path.join(here, `${name}.sh`)
    const want = template(name)
    const have = fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : null
    if (have === want) continue
    drifted.push(`${name}.sh`)
    if (!check) fs.writeFileSync(file, want)
}

for (const file of orphans) drifted.push(`${file} (no ${file.slice(0, -'.sh'.length)}.ps1)`)

if (check) {
    for (const one of drifted) console.log(`make-sh: ${one} is not what the template writes`)
    if (drifted.length > 0) {
        console.log(`make-sh: ${drifted.length} of ${names.length + orphans.length} drift(s); regenerate with`)
        console.log('make-sh:   node internal/reports/cc-repro/tables/make-sh.mjs')
        process.exit(1)
    }
    console.log(`make-sh: ${names.length} file(s) identical to the template`)
    process.exit(0)
}

console.log(`make-sh: wrote ${names.length} file(s)`)
if (drifted.length > 0) console.log(`make-sh: (${drifted.length} rewritten)`)