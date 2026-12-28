#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `atomic` block through `std::cml`: the case is printed as source, and the body stands after the
 * `do` of the round it belongs to (`do atomic (console) {`), which is the place the source could have
 * written it and the only place the language reads the word now (docs/design/evaluation/concurrency.cn.md 4: `Atomic`
 * 区域只出现在 `EACH` 的体里), so a printer that wrote it anywhere else would write source the parser
 * refuses.
 *
 * The other half of a round trip -- the printed program running the same -- is not read here yet: the
 * printer does not write the statement that reads a loop's value (`println(<each ...>)` and
 * `let r = each ...` then `println(r)` both come out one statement short, which is its own defect and
 * not this word's), so a difference of output would say nothing about the block's place. The plan
 * entry's description names it.
 *
 * Usage: node atomic-cml-roundtrip.mjs <camel> <case.cml>
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { mkdtempSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'

const [camel, source] = process.argv.slice(2)
const run = (args) => spawnSync(camel, args, { encoding: 'utf8' })
const printed = run([source, 'std::cml', 'std::nop'])
console.log(`atomic block printed: ${printed.stdout.includes('do atomic (console) {') ? 'yes' : 'no'}`)
// A printer that refused leaves no source to read, and its reason is on its own stderr rather than in
// the printed text.
if (printed.status !== 0) console.log(`std::cml exited ${printed.status}: ${printed.stderr.trim()}`)
if (!printed.stdout.includes('do atomic (console) {')) console.log(`printed source:\n${printed.stdout}`)