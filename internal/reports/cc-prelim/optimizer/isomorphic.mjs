// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// Compare two GIR DOT files the way the project's own tool does: test/tools/gir-dot.mjs#compareGirDotIsomorphic.
// Usage: node isomorphic.mjs <a.dot> <b.dot>
import { readFileSync } from 'node:fs'
import { compareGirDotIsomorphic } from 'file:///D:/Projects/Camel/test/tools/gir-dot.mjs'

const [a, b] = process.argv.slice(2)
const actual = readFileSync(a, 'utf8')
const expected = readFileSync(b, 'utf8')
let result
try {
    result = compareGirDotIsomorphic(actual, expected)
} catch (e) {
    result = { error: String(e && e.message ? e.message : e) }
}
process.stdout.write(JSON.stringify({ a, b, result }) + '\n')