#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// The two import orders of the same two units, read off the build's own unit numbers line.
//
// A unit's block moves when the units are built in another order; what a load needs is the part
// that must not move: the digest of the ids relative to the block's base, and the program number
// of the units built before any module code. The two orders are compiled here and the readings
// are compared directly, so neither is checked against a value the other order wrote.

import fs from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { fileURLToPath } from 'node:url'
import { spawnSync } from '../../../scripts/lib/child-process.mjs'

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', '..')
const CASES = path.join(ROOT, 'test', 'cases', 'modules', 'module_cache_order')
const HOME = process.env.CAMEL_HOME || path.join(ROOT, 'out', 'latest')
const CAMEL = path.join(HOME, 'bin', process.platform === 'win32' ? 'camel.exe' : 'camel')
const PROGRAM_LEVEL_UNITS = ['prelude', 'types']

function assert(condition, message) {
    if (!condition) throw new Error(message)
}

function numbersOf(file, cacheDir) {
    const program = path.join(CASES, file)
    const run = spawnSync(CAMEL, ['-vv', '--cache-dir', cacheDir, program, 'std::nop'], {
        env: { ...process.env, CAMEL_HOME: HOME },
        encoding: 'utf8',
        timeout: 120000,
        maxBuffer: 16 * 1024 * 1024,
    })
    if (run.error) throw new Error(`could not run ${CAMEL}: ${run.error.message}`)
    if (run.status !== 0) {
        throw new Error(`the build failed on ${file} (exit ${run.status}):\n${run.stderr || ''}${run.stdout || ''}`)
    }
    const line = String(run.stderr || '')
        .split('\n')
        .find((text) => text.includes('UnitNumbers'))
    if (!line) throw new Error(`the build of ${file} printed no UnitNumbers line`)
    const parts = line.slice(line.indexOf('UnitNumbers') + 'UnitNumbers'.length).trim().split(';')
    const head = /^graphs (\d+) owned (\d+) nested (\d+) segments (\d+)$/.exec(parts[0].trim())
    if (!head) throw new Error(`the unit numbers line does not start with its counts: ${parts[0]}`)
    const numbers = {
        graphs: Number(head[1]),
        owned: Number(head[2]),
        nested: Number(head[3]),
        segments: Number(head[4]),
        units: {},
    }
    for (const part of parts.slice(1)) {
        const fields = /^(\S+) graphs (\d+) base (\d+) span (\d+) contiguous ([01]) rel ([0-9a-f]{16})$/.exec(part.trim())
        if (!fields) throw new Error(`a unit of the unit numbers line does not have the shape this test reads: ${part}`)
        numbers.units[fields[1]] = {
            graphs: Number(fields[2]),
            base: Number(fields[3]),
            span: Number(fields[4]),
            contiguous: Number(fields[5]),
            rel: fields[6],
        }
    }
    return numbers
}

function checkOne(name, numbers) {
    assert(numbers.graphs > 0, `${name}: the program holds no graph`)
    assert(numbers.segments >= 2, `${name}: ${numbers.segments} segment(s) is not a multi-unit program`)
    assert(
        numbers.nested === 0,
        `${name}: ${numbers.nested} graph(s) belong to no unit; every graph has to be owned by one`,
    )
    assert(
        numbers.owned === numbers.graphs,
        `${name}: owned ${numbers.owned} is not the ${numbers.graphs} graph(s) of the program`,
    )
    const names = Object.keys(numbers.units)
    assert(
        names.length === numbers.segments,
        `${name}: ${numbers.segments} segment(s), ${names.length} named unit(s)`,
    )
    for (const unit of names) {
        const one = numbers.units[unit]
        assert(one.graphs > 0, `${name}: unit ${unit} owns no graph`)
        assert(one.contiguous === 1, `${name}: unit ${unit}'s ids are not contiguous`)
        assert(one.span === one.graphs, `${name}: unit ${unit}'s span ${one.span} is not its ${one.graphs} graph(s)`)
        assert(
            Number.isInteger(one.base) && one.base >= 1,
            `${name}: unit ${unit} starts at base ${one.base}; a graph id starts at 1`,
        )
    }
    const blocks = names
        .map((unit) => ({ unit, base: numbers.units[unit].base, span: numbers.units[unit].span }))
        .sort((left, right) => left.base - right.base)
    for (let at = 1; at < blocks.length; at++) {
        const previous = blocks[at - 1]
        const current = blocks[at]
        assert(
            current.base >= previous.base + previous.span,
            `${name}: ${current.unit} starts at ${current.base}, inside ${previous.unit}'s block ` +
                `${previous.base}..${previous.base + previous.span - 1}`,
        )
    }
}

function main() {
    const scratch = process.env.CAMEL_TEST_TMPDIR || fs.mkdtempSync(path.join(os.tmpdir(), 'camel-module-cache-load-'))
    const cacheAb = path.join(scratch, 'ab-cache')
    const cacheBa = path.join(scratch, 'ba-cache')
    fs.mkdirSync(cacheAb, { recursive: true })
    fs.mkdirSync(cacheBa, { recursive: true })
    try {
        const ab = numbersOf('main_ab.cml', cacheAb)
        const ba = numbersOf('main_ba.cml', cacheBa)
        checkOne('main_ab', ab)
        checkOne('main_ba', ba)

        const abNames = Object.keys(ab.units).sort()
        const baNames = Object.keys(ba.units).sort()
        const shared = abNames.filter((unit) => baNames.includes(unit))
        const onlyAb = abNames.filter((unit) => !baNames.includes(unit))
        const onlyBa = baNames.filter((unit) => !abNames.includes(unit))
        assert(
            shared.length >= 3,
            `the two orders share only ${shared.length} unit(s): [${shared.join(', ')}]`,
        )
        assert(
            onlyAb.length === 1 && onlyBa.length === 1,
            `the orders differ in [${onlyAb.join(', ')}] and [${onlyBa.join(', ')}]; only the entry unit may differ`,
        )
        assert(
            onlyAb[0] === 'main_ab' && onlyBa[0] === 'main_ba',
            `the units the orders do not share are [${onlyAb.join(', ')}] and [${onlyBa.join(', ')}]`,
        )
        for (const unit of shared) {
            const one = ab.units[unit]
            const two = ba.units[unit]
            assert(
                one.graphs === two.graphs && one.span === two.span,
                `${unit}: ${one.graphs} graph(s) in ${one.span} id(s) one order and ` +
                    `${two.graphs} in ${two.span} the other`,
            )
            assert(
                one.rel === two.rel,
                `${unit}: rel ${one.rel} in one order and ${two.rel} in the other; the digest of the ids ` +
                    `relative to the base must not depend on the build order`,
            )
        }
        assert(
            ab.units.main_ab.rel === ba.units.main_ba.rel,
            `the entry unit's digest is ${ab.units.main_ab.rel} in main_ab and ${ba.units.main_ba.rel} in main_ba; ` +
                `the same entry source has the same numbers in both orders`,
        )
        const programLevel = PROGRAM_LEVEL_UNITS.filter((unit) => shared.includes(unit))
        assert(programLevel.includes('prelude'), 'the prelude is missing from an order')
        for (const unit of programLevel) {
            assert(
                ab.units[unit].base === ba.units[unit].base,
                `${unit}: base ${ab.units[unit].base} in one order and ${ba.units[unit].base} in the other; ` +
                    `the units built before any module code keep the program's numbering`,
            )
        }
        for (const unit of ['order_a', 'order_b']) {
            assert(ab.units[unit] && ba.units[unit], `unit ${unit} is missing from an order`)
            assert(
                ab.units[unit].base !== ba.units[unit].base,
                `${unit}: base ${ab.units[unit].base} in both orders; the two orders build it at a ` +
                    `different point, so its block has to move`,
            )
        }
        assert(
            ab.units.order_a.base < ab.units.order_b.base,
            `main_ab builds order_a at ${ab.units.order_a.base} and order_b at ${ab.units.order_b.base}; ` +
                `it imports order_a first`,
        )
        assert(
            ba.units.order_b.base < ba.units.order_a.base,
            `main_ba builds order_b at ${ba.units.order_b.base} and order_a at ${ba.units.order_a.base}; ` +
                `it imports order_b first`,
        )
        console.log(
            `load criteria: both orders own every graph (nested 0), agree on ${shared.length + 1} unit digests, ` +
                `keep the program-level bases, and move the two module blocks`,
        )
        console.log(
            `bases: prelude ${ab.units.prelude.base}; order_a ${ab.units.order_a.base} -> ${ba.units.order_a.base}; ` +
                `order_b ${ab.units.order_b.base} -> ${ba.units.order_b.base}`,
        )
    } finally {
        if (!process.env.CAMEL_TEST_TMPDIR) fs.rmSync(scratch, { recursive: true, force: true })
    }
}

try {
    main()
} catch (error) {
    console.error(error && error.stack ? error.stack : String(error))
    process.exit(1)
}
