#!/usr/bin/env node
// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Which card a GPU test runs on, for a test that does not name one itself.
 *
 * A plan that runs "on the device" used to mean device 0, and that is a bet about the host. On a
 * machine many people share, the lowest-numbered card is often the one another tenant has already
 * filled: `cuDevicePrimaryCtxRetain` then answers `CUDA_ERROR_OUT_OF_MEMORY` and the run dies with
 * "CUDA device 0 has no free memory for a context", which reads like a defect in the code under
 * test and is not one. Naming a card by hand (`CUDA_VISIBLE_DEVICES=5`) made the same plan pass,
 * so the plan was not wrong about the code; it was wrong about the host.
 *
 * So the runner asks the host which cards have enough memory left and gives the child the one with
 * the most left. A card is eligible while `memory.total - memory.used` is at least
 * `FREE_MEMORY_MIB` (2 GiB): another tenant may be using a part of it, and the test only needs a
 * card with room for its own work. Among the eligible cards the most remaining wins; an ordinal tie
 * goes to the lower-numbered card so a reading stays repeatable.
 *
 * The rule that must not bend: only a selection that finds no eligible card SKIPS the test. A host
 * that lists no card at all is not that case either: nothing is occupied, the test simply has no
 * device to be given, and it runs as it always did (the caller decides what that means). What
 * happens when a chosen card still refuses the test with a driver out-of-memory is the runner's
 * rule, not this module's; the runner can ask again with `excludeOrdinal` to leave the card that
 * just failed out of the choice.
 *
 * The processes holding a card are not read here. The choice needs only its memory figures, and a
 * plan log must not carry another tenant's pid, user, start time or command line. `nvidia-smi` is
 * asked for the cards rather than through a CUDA query of our own: the runner is a node process,
 * and the reading must be of the machine's own accounting, not of what a build without the CUDA
 * back end can see.
 */

import { spawn } from '../../scripts/lib/child-process.mjs'
import { pathToFileURL } from 'node:url'

/** The least memory a card must have left for this runner to give a test to it. */
export const FREE_MEMORY_MIB = 2048

/**
 * The variable CUDA reads to order the cards, and the one value that makes its ordinals the ones
 * `nvidia-smi` prints. The runner sets both with the chosen card: by default CUDA orders devices
 * fastest-first, which on a host of mixed cards is not PCI order, and then "card 5" would name a
 * different card to CUDA than to the tool the number came from.
 */
export const CUDA_DEVICE_ORDER = 'CUDA_DEVICE_ORDER'
export const PCI_BUS_ID = 'PCI_BUS_ID'

const NVIDIA_SMI = 'nvidia-smi'
const QUERY_ARGS = [
    '--query-gpu=index,uuid,memory.used,memory.total,name',
    '--format=csv,noheader,nounits'
]
const PROBE_TIMEOUT_MS = 20000

/**
 * The cards of an `nvidia-smi --query-gpu=index,uuid,memory.used,memory.total,name` listing, in
 * ordinal order. A line whose fields are not numbers is dropped rather than guessed at: some
 * drivers print `[N/A]` for a card they cannot read, and a card whose memory is unreadable cannot
 * be called free enough.
 */
export function parseCards(text) {
    const cards = []
    for (const raw of String(text).split(/\r?\n/)) {
        const line = raw.trim()
        if (!line) continue
        const fields = line.split(',').map((field) => field.trim())
        if (fields.length < 4) continue
        const ordinal = Number(fields[0])
        const usedMiB = Number(fields[2])
        const totalMiB = Number(fields[3])
        if (!Number.isInteger(ordinal) || ordinal < 0) continue
        if (!Number.isFinite(usedMiB) || usedMiB < 0) continue
        if (!Number.isFinite(totalMiB) || totalMiB <= 0) continue
        cards.push({ ordinal, uuid: fields[1], usedMiB, totalMiB, name: fields.slice(4).join(', ') })
    }
    return cards.sort((left, right) => left.ordinal - right.ordinal)
}

/** How much memory the card has left: total minus what the driver says is in use. */
export function remainingMiB(card) {
    return card.totalMiB - card.usedMiB
}

/**
 * The threshold in use. `CAMEL_TEST_GPU_FREE_MIB` moves it, which is how a host with a card that
 * is free enough can be made to answer "none is" without touching the code: the skip state is one
 * a person should be able to see a plan report, and a skip that cannot be reproduced on purpose is
 * a skip nobody has read. The variable has the same meaning as the constant: the least remaining
 * memory, in MiB, a card must have to be chosen.
 */
export function freeMemoryLimitMib(env = process.env) {
    const raw = Number(env.CAMEL_TEST_GPU_FREE_MIB)
    return Number.isFinite(raw) && raw >= 0 ? raw : FREE_MEMORY_MIB
}

/** Ask the host for its cards: `{ cards }`, or `{ cards: [], error }` where it cannot answer. */
export function probeCards({ spawnImpl = spawn, env = process.env } = {}) {
    // `CAMEL_TEST_GPU_CARDS` is the listing to read instead of asking a driver. It exists for the
    // runner's own self-test, which must see both answers -- a card with room and none -- on a
    // host that has whatever cards it has; a listing that says a card has room only leads the test
    // to run and fail, so it cannot turn a red green.
    if (typeof env.CAMEL_TEST_GPU_CARDS === 'string') {
        return Promise.resolve({ cards: parseCards(env.CAMEL_TEST_GPU_CARDS), error: null })
    }
    return captureCommand(NVIDIA_SMI, QUERY_ARGS, { spawnImpl }).then(
        ({ stdout, stderr, code, error }) => {
            // No `nvidia-smi` on this host, or no permission to run it: there is no answer, and
            // the caller must not read that as "the cards are full".
            if (error) return { cards: [], error }
            if (code !== 0) {
                const detail = stderr.trim().split(/\r?\n/)[0]
                return { cards: [], error: detail || `${NVIDIA_SMI} exited ${code}` }
            }
            return { cards: parseCards(stdout), error: null }
        }
    )
}

/** Runs a read-only probe and answers its text, exit code and first error, never throwing. */
function captureCommand(command, args, { spawnImpl = spawn, timeoutMs = PROBE_TIMEOUT_MS } = {}) {
    return new Promise((resolve) => {
        let child
        try {
            child = spawnImpl(command, args, { stdio: ['ignore', 'pipe', 'pipe'] })
        } catch (error) {
            resolve({ stdout: '', stderr: '', code: null, error: error.message })
            return
        }
        let stdout = ''
        let stderr = ''
        let settled = false
        const finish = (value) => {
            if (settled) return
            settled = true
            clearTimeout(timer)
            resolve(value)
        }
        const timer = setTimeout(() => {
            if (child && typeof child.kill === 'function') child.kill()
            finish({ stdout, stderr, code: null, error: `${command} did not answer within ${timeoutMs} ms` })
        }, timeoutMs)
        if (typeof timer.unref === 'function') timer.unref()
        child.on('error', (error) => {
            finish({ stdout, stderr, code: null, error: error.message })
        })
        if (child.stdout) {
            child.stdout.on('data', (data) => {
                stdout += data.toString()
            })
        }
        if (child.stderr) {
            child.stderr.on('data', (data) => {
                stderr += data.toString()
            })
        }
        child.on('close', (code) => {
            finish({ stdout, stderr, code, error: null })
        })
    })
}

/**
 * The reason a run gives for skipping: every card, its memory figures and the room it has left.
 * A reader sees the host state the choice was made from and the amount the test asked for, and
 * nothing about who else may be using a card.
 */
export function noFreeCardReason(cards, limitMiB, excludeOrdinal = null) {
    const listed = cards
        .map(
            (card) =>
                `card ${card.ordinal} ${card.usedMiB}/${card.totalMiB} MiB ` +
                `(${remainingMiB(card)} MiB free)`
        )
        .join(', ')
    const excluded =
        excludeOrdinal === null || excludeOrdinal === undefined
            ? ''
            : ` other than card ${excludeOrdinal}, which just ran out of memory,`
    return (
        `no CUDA device${excluded} has at least ${limitMiB} MiB free: ${listed}. ` +
        `The test needs a card with enough memory for its own work, so it is skipped rather than ` +
        `run on a card it would have to share too closely`
    )
}

/**
 * The card with the most remaining memory among those eligible: `totalMiB - usedMiB >= limitMiB`,
 * leaving `excludeOrdinal` out when a retry names the card that just failed. A tie goes to the
 * lower ordinal, which is the listing's order. Returns `null` when no card is eligible.
 */
export function chooseCardWithMostFree(cards, { limitMiB = FREE_MEMORY_MIB, excludeOrdinal = null } = {}) {
    const eligible = cards.filter(
        (card) =>
            (excludeOrdinal === null || excludeOrdinal === undefined || card.ordinal !== excludeOrdinal) &&
            remainingMiB(card) >= limitMiB
    )
    if (eligible.length === 0) return null
    return eligible.reduce((best, card) => (remainingMiB(card) > remainingMiB(best) ? card : best))
}

/**
 * The card a test should be given:
 *
 *   `{ kind: 'device', ... }` -- the eligible card with the most remaining memory;
 *   `{ kind: 'busy', reason }` -- the host has cards and none has enough free memory; the test
 *   must skip, and the reason names the cards and their free room;
 *   `{ kind: 'absent', reason }` -- the host answered nothing (no `nvidia-smi`, or no card); the
 *   test runs as it would have, because nothing is occupied and no card is being taken from
 *   anyone.
 *
 * `excludeOrdinal` is for the runner's one retry after a driver out-of-memory: the card that just
 * failed is left out of the choice, and the most remaining among the others is taken. When none of
 * them is eligible the answer is `busy` and the reason says so.
 */
export async function chooseFreeDevice(options = {}) {
    const {
        env = process.env,
        limitMiB = freeMemoryLimitMib(env),
        probe = probeCards,
        spawnImpl = spawn,
        excludeOrdinal = null
    } = options
    const { cards, error } = await probe({ env, spawnImpl })
    if (error) return { kind: 'absent', reason: `${NVIDIA_SMI} could not be asked: ${error}` }
    if (cards.length === 0) return { kind: 'absent', reason: `${NVIDIA_SMI} lists no card` }
    const card = chooseCardWithMostFree(cards, { limitMiB, excludeOrdinal })
    if (!card) {
        return {
            kind: 'busy',
            reason: noFreeCardReason(cards, limitMiB, excludeOrdinal),
            cards
        }
    }
    return { ...card, kind: 'device', cards }
}

/**
 * A person asking the host the same question the runner asks: which card would a GPU test get?
 * Exit 0 with the card, 1 when none has enough free memory (the reason is the one a plan would
 * print), 2 when the host has nothing to offer.
 */
const isMain = process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href
if (isMain) {
    const chosen = await chooseFreeDevice()
    if (chosen.kind === 'device') {
        console.log(
            `card ${chosen.ordinal} has the most free memory ` +
                `(${chosen.usedMiB}/${chosen.totalMiB} MiB, ${remainingMiB(chosen)} MiB free): ${chosen.name}`
        )
        process.exit(0)
    }
    console.log(chosen.reason)
    process.exit(chosen.kind === 'busy' ? 1 : 2)
}
