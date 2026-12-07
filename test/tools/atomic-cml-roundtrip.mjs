#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * The `atomic` block through `std::cml`: the case is printed as source, the printed source is run, and
 * its output must be the output of the case, with the block still there (`atomic (console) {`).
 *
 * Usage: node atomic-cml-roundtrip.mjs <camel> <case.cml>
 */

import { spawnSync } from '../../scripts/lib/child-process.mjs'
import { mkdtempSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import path from 'node:path'

const [camel, source] = process.argv.slice(2)
const run = (args) => spawnSync(camel, args, { encoding: 'utf8' })
const original = run([source, 'std::nvm'])
const printed = run([source, 'std::cml', 'std::nop'])
const dir = mkdtempSync(path.join(tmpdir(), 'atomic-cml-'))
const file = path.join(dir, 'printed.cml')
writeFileSync(file, printed.stdout)
const again = run([file, 'std::nvm'])
console.log(`atomic block printed: ${printed.stdout.includes('atomic (console) {') ? 'yes' : 'no'}`)
console.log(`same output: ${again.status === 0 && again.stdout === original.stdout ? 'yes' : 'no'}`)
if (again.status !== 0) console.log(printed.stdout + again.stderr)
