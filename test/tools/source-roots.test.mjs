// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// A module may name its links through a list variable the file fills, also conditionally inside a
// `foreach`. The boundary checks read the links from `moduleDeclaration`, so the list is every value
// the variable can take; a variable the file does not fill stays as written, for a check to name.

import assert from 'node:assert/strict'
import { test } from 'node:test'

import { moduleDeclaration } from '../../scripts/lib/source-roots.mjs'

test('links named through a list filled in a foreach are every item the loop walks', () => {
    const text = [
        'set(_links "")',
        'foreach(_module IN ITEMS tensor graph tiles)',
        '    if(CAMEL_TEST_WITH_${_module})',
        '        list(APPEND _links ${_module})',
        '    endif()',
        'endforeach()',
        'add_camel_module(NAME test SOURCES ${_sources} module.cpp LINK_MODULES ${_links} COMPILER)',
    ].join('\n')
    const declared = moduleDeclaration(text)
    assert.equal(declared.name, 'test')
    assert.deepEqual(declared.linkModules, ['tensor', 'graph', 'tiles'])
    assert.ok(declared.flags.has('COMPILER'))
})

test('a variable the file does not fill is left as written', () => {
    assert.deepEqual(moduleDeclaration('add_camel_module(NAME a LINK_MODULES ${unknown} b)').linkModules, ['${unknown}', 'b'])
})
