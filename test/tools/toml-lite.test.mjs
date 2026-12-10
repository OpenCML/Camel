// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// An empty slot in a plan's array is refused, and the refusal names the file and the line.
//
// `args = [ , "-vv", ...]` shows a hole between two separators, and a reader that drops it runs a
// command line the text does not describe: the entry is green and the two differ without a word.
// The reader refuses the hole and says where it is, which is what repairing the line needs.
import { test } from 'node:test'
import assert from 'node:assert/strict'
import { parseTomlString } from './toml-lite.mjs'

test('an empty array element is refused with the file and the line', () => {
    assert.throws(
        () => parseTomlString('args = [ , "-vv", "${case}", "std::jit"]\n', 'some-plan.toml'),
        /empty array element at some-plan\.toml:1/,
    )
})