// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Prints the toolchains the cross-language comparison runs on, and the flags it compiles with.
//
// The comparison's readings are only meaningful with the versions beside them, so they are read
// here from the tools themselves rather than written down from memory. Run it on the machine that
// runs the comparison: `node versions.mjs`.

import { execFileSync } from 'node:child_process'

const flags = {
  python: 'no flags: the programs are run as published',
  node: 'no flags: the programs are run as published',
  cpp: '-O2 (the level the published C pages ask for)',
  camel: 'no flags: the program is run by the pass named on the command line',
}

function line(name, args) {
  try {
    const out = execFileSync(args[0], args.slice(1), { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
    return `${name}: ${out.split(/\r?\n/).filter(Boolean)[0]}`
  } catch (error) {
    const said = (error.stderr || '').toString().split(/\r?\n/).filter(Boolean)[0]
    return `${name}: not readable (${said || error.message})`
  }
}

const rows = [
  line('node', ['node', '--version']),
  line('python3', ['python3', '--version']),
  line('g++', ['g++', '--version']),
  line('clang++', ['clang++', '--version']),
]

console.log('CROSSLANG_TOOLCHAINS')
for (const row of rows) console.log(row)
for (const [tool, flag] of Object.entries(flags)) console.log(`flags ${tool}: ${flag}`)
console.log(`platform: ${process.platform} ${process.arch}`)