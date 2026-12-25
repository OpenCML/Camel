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
 * So the runner asks the host which cards are idle and gives the child exactly one of them. Idle
 * is `memory.used` below `FREE_MEMORY_MIB`: a card with a tenant's weights on it is not idle at
 * any utilisation, and a card nobody has opened holds a few MiB of driver state at most.
 *
 * The rule that must not bend: only a selection that finds no idle card SKIPS the test. Once a
 * card is chosen the test runs and fails like any other test, because an out-of-memory error
 * after a card was chosen is the code under test's and a skip there would be a red turned green.
 * A host that lists no card at all is not that case either: nothing is occupied, the test simply
 * has no device to be given, and it runs as it always did (the caller decides what that means).
 *
 * `nvidia-smi` is asked one card at a time rather than through a CUDA query of our own: the
 * runner is a node process, and the reading must be of the machine's own accounting, not of
 * what a build without the CUDA back end can see.
 */

import { spawn } from '../../scripts/lib/child-process.mjs'
import os from 'node:os'
import { pathToFileURL } from 'node:url'

/** A card with less than this much memory in use is idle enough to take a context of ours. */
export const FREE_MEMORY_MIB = 1024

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
const COMPUTE_APPS_ARGS = [
    '--query-compute-apps=gpu_uuid,pid,process_name,used_memory',
    '--format=csv,noheader,nounits'
]
const PS_ARGS = ['-ww', '-o', 'pid=,user=,lstart=,args=']
const PROBE_TIMEOUT_MS = 20000
const COMMAND_PREFIX_CHARS = 160

/**
 * The cards of an `nvidia-smi --query-gpu=index,uuid,memory.used,memory.total,name` listing, in
 * ordinal order. A line whose fields are not numbers is dropped rather than guessed at: some
 * drivers print `[N/A]` for a card they cannot read, and a card whose memory is unreadable cannot
 * be called idle.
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

/**
 * The threshold in use. `CAMEL_TEST_GPU_FREE_MIB` moves it, which is how a host with idle cards
 * can be made to answer "none are idle" without touching the code: the skip state is one a person
 * should be able to see a plan report, and a skip that cannot be reproduced on purpose is a skip
 * nobody has read.
 */
export function freeMemoryLimitMib(env = process.env) {
    const raw = Number(env.CAMEL_TEST_GPU_FREE_MIB)
    return Number.isFinite(raw) && raw >= 0 ? raw : FREE_MEMORY_MIB
}

/** Ask the host for its cards: `{ cards }`, or `{ cards: [], error }` where it cannot answer. */
export function probeCards({ spawnImpl = spawn, env = process.env } = {}) {
    // `CAMEL_TEST_GPU_CARDS` is the listing to read instead of asking a driver. It exists for the
    // runner's own self-test, which must see both answers -- one idle card and none -- on a host
    // that has whatever cards it has; a listing that says a card is idle only leads the test to
    // run and fail, so it cannot turn a red green.
    if (typeof env.CAMEL_TEST_GPU_CARDS === 'string') {
        return Promise.resolve({ cards: parseCards(env.CAMEL_TEST_GPU_CARDS), error: null })
    }
    return captureCommand(NVIDIA_SMI, QUERY_ARGS, { spawnImpl }).then(
        ({ stdout, stderr, code, error }) => {
            // No `nvidia-smi` on this host, or no permission to run it: there is no answer, and
            // the caller must not read that as "the cards are busy".
            if (error) return { cards: [], error }
            if (code !== 0) {
                const detail = stderr.trim().split(/\r?\n/)[0]
                return { cards: [], error: detail || `${NVIDIA_SMI} exited ${code}` }
            }
            return { cards: parseCards(stdout), error: null }
        }
    )
}

/**
 * The compute processes `nvidia-smi --query-compute-apps=gpu_uuid,pid,process_name,used_memory`
 * lists, one entry per process. The process name is everything between the pid and the memory
 * figure, so a name that contains a comma stays whole. A line without a positive pid is dropped:
 * a process this tool cannot name is not one it can trace to a person.
 */
export function parseComputeApps(text) {
    const apps = []
    for (const raw of String(text).split(/\r?\n/)) {
        const line = raw.trim()
        if (!line) continue
        const fields = line.split(',').map((field) => field.trim())
        if (fields.length < 4) continue
        const pid = Number(fields[1])
        if (!Number.isInteger(pid) || pid <= 0) continue
        apps.push({
            gpuUuid: fields[0],
            pid,
            processName: fields.slice(2, -1).join(', '),
            usedMemory: fields[fields.length - 1]
        })
    }
    return apps
}

/**
 * The lines `ps -o pid=,user=,lstart=,args=` prints, by pid. The start time is five fields
 * (`Fri Dec 25 07:37:22 2026`), the command line is everything after them, and a line that does
 * not have that shape is left out rather than read as a person's name or a start time.
 */
export function parseProcesses(text) {
    const processes = new Map()
    for (const raw of String(text).split(/\r?\n/)) {
        const line = raw.trim()
        if (!line) continue
        const match =
            /^(\d+)\s+(\S+)\s+(\S+\s+\S+\s+\d{1,2}\s+\d{2}:\d{2}:\d{2}\s+\d{4})\s*(.*)$/.exec(line)
        if (!match) continue
        processes.set(Number(match[1]), {
            user: match[2],
            started: match[3].replace(/\s+/g, ' '),
            command: match[4]
        })
    }
    return processes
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
 * The compute processes holding the cards, for a host whose `memory.used` says no card is idle.
 * `CAMEL_TEST_GPU_APPS` is the listing to read instead of asking a driver, the way
 * `CAMEL_TEST_GPU_CARDS` replaces the card listing in the runner's own self-test.
 */
export function probeComputeApps({ spawnImpl = spawn, env = process.env } = {}) {
    if (typeof env.CAMEL_TEST_GPU_APPS === 'string') {
        return Promise.resolve({ apps: parseComputeApps(env.CAMEL_TEST_GPU_APPS), error: null })
    }
    return captureCommand(NVIDIA_SMI, COMPUTE_APPS_ARGS, { spawnImpl }).then(
        ({ stdout, stderr, code, error }) => {
            if (error) return { apps: [], error }
            if (code !== 0) {
                const detail = stderr.trim().split(/\r?\n/)[0]
                return { apps: [], error: detail || `${NVIDIA_SMI} exited ${code}` }
            }
            return { apps: parseComputeApps(stdout), error: null }
        }
    )
}

/**
 * The `ps` lines for the pids that hold a card. A process that exited between the two probes
 * simply has no line; the probe reports the `ps` failure beside the lines it did read, so a
 * tenant's card is still named even when its process cannot be described.
 * `CAMEL_TEST_GPU_PS` is the listing to read instead of running `ps`, for the self-test.
 */
export function probeProcesses(pids, { spawnImpl = spawn, env = process.env } = {}) {
    const unique = [...new Set(pids.filter((pid) => Number.isInteger(pid) && pid > 0))]
    if (unique.length === 0) return Promise.resolve({ processes: new Map(), error: null })
    if (typeof env.CAMEL_TEST_GPU_PS === 'string') {
        return Promise.resolve({ processes: parseProcesses(env.CAMEL_TEST_GPU_PS), error: null })
    }
    return captureCommand('ps', [...PS_ARGS, '-p', unique.join(',')], { spawnImpl }).then(
        ({ stdout, stderr, code, error }) => {
            if (error) return { processes: new Map(), error }
            let failure = null
            if (code !== 0) {
                const detail = stderr.trim().split(/\r?\n/)[0]
                failure = detail || `ps exited ${code}`
            }
            return { processes: parseProcesses(stdout), error: failure }
        }
    )
}

/** The command line's beginning: the part a person needs to recognise the process, one line. */
function commandPrefix(command) {
    const line = String(command).replace(/\s+/g, ' ').trim()
    return line.length > COMMAND_PREFIX_CHARS
        ? `${line.slice(0, COMMAND_PREFIX_CHARS)}...`
        : line
}

/**
 * What the busy reason says about the processes a reader has to ask about. One line: the reason
 * is already printed on the `[SKIP]` line, and a reader of a plan log sees one process per card
 * with its gpu uuid, pid, process name, memory, user and start time. The beginning of the command is
 * printed for this account's own processes only: another person's command line may name their files or
 * carry a secret, and a plan log is copied around. The user and the start time are enough to ask.
 */
export function formatOccupants(cards, apps, processes, psError = '', ownUser = os.userInfo().username) {
    const byUuid = new Map(cards.map((card) => [card.uuid, card]))
    const parts = apps.map((app) => {
        const card = byUuid.get(app.gpuUuid)
        const process = processes.get(app.pid)
        const who = process
            ? `user ${process.user}; started ${process.started}` +
              (process.user === ownUser ? `; command ${commandPrefix(process.command)}` : '')
            : 'user/start unknown (ps gave no line for this pid)'
        return (
            `card ${card ? card.ordinal : '?'} gpu_uuid ${app.gpuUuid}: pid ${app.pid} ` +
            `process_name ${app.processName.split('/').pop() || '<none>'} used_memory ${app.usedMemory} MiB; ${who}`
        )
    })
    let text =
        parts.length === 0
            ? 'Occupying processes: nvidia-smi reports no compute process on these cards'
            : `Occupying processes: ${parts.join('; ')}`
    if (psError) text += `; ps: ${psError}`
    return text
}

/** The occupying processes of a busy host, ready to append to the skip reason. */
export async function describeOccupants(cards, { spawnImpl = spawn, env = process.env } = {}) {
    const { apps, error: appsError } = await probeComputeApps({ spawnImpl, env })
    if (appsError) return `Occupying processes could not be listed (${appsError})`
    if (apps.length === 0) {
        return 'Occupying processes: nvidia-smi reports no compute process on these cards'
    }
    const { processes, error: psError } = await probeProcesses(
        apps.map((app) => app.pid),
        { spawnImpl, env }
    )
    return formatOccupants(cards, apps, processes, psError)
}

/** The reason a run gives for skipping: the cards, their numbers, and the bar they missed. */
export function noIdleCardReason(cards, limitMiB, occupants = '') {
    const listed = cards
        .map((card) => `card ${card.ordinal} ${card.usedMiB}/${card.totalMiB} MiB`)
        .join(', ')
    const count =
        cards.length === 1
            ? 'the only card on this host is held by another process'
            : `all ${cards.length} cards on this host are held by another process`
    const base =
        `no idle CUDA device: ${count} ` +
        `(memory.used >= ${limitMiB} MiB each): ${listed}. The test needs a card of its own, so it is ` +
        `skipped rather than run on a card it would have to share`
    return occupants ? `${base}. ${occupants}` : base
}

/**
 * The card a test should be given:
 *
 *   `{ kind: 'device', ... }` -- the lowest-numbered idle card;
 *   `{ kind: 'busy', reason }` -- the host has cards and none is idle; the test must skip, and the
 *   reason names the compute processes holding them (read-only: this asks `nvidia-smi` and `ps`,
 *   it never signals a process);
 *   `{ kind: 'absent', reason }` -- the host answered nothing (no `nvidia-smi`, or no card); the
 *   test runs as it would have, because nothing is occupied and no card is being taken from
 *   anyone.
 */
export async function chooseFreeDevice(options = {}) {
    const {
        env = process.env,
        limitMiB = freeMemoryLimitMib(env),
        probe = probeCards,
        spawnImpl = spawn
    } = options
    const { cards, error } = await probe({ env, spawnImpl })
    if (error) return { kind: 'absent', reason: `${NVIDIA_SMI} could not be asked: ${error}` }
    if (cards.length === 0) return { kind: 'absent', reason: `${NVIDIA_SMI} lists no card` }
    const idle = cards.filter((card) => card.usedMiB < limitMiB)
    if (idle.length === 0) {
        let occupants = ''
        try {
            occupants = await describeOccupants(cards, { env, spawnImpl })
        } catch (failure) {
            // A host can be busy and its holders unreadable; that is not a reason to stop being
            // busy, and the skip still names the cards.
            occupants = `Occupying processes could not be listed (${failure && failure.message ? failure.message : failure})`
        }
        return {
            kind: 'busy',
            reason: noIdleCardReason(cards, limitMiB, occupants),
            cards
        }
    }
    const card = idle[0]
    return { ...card, kind: 'device', cards }
}

/**
 * A person asking the host the same question the runner asks: which card would a GPU test get?
 * Exit 0 with the card, 1 when none is idle (the reason is the one a plan would print), 2 when the
 * host has nothing to offer.
 */
const isMain = process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href
if (isMain) {
    const chosen = await chooseFreeDevice()
    if (chosen.kind === 'device') {
        console.log(
            `card ${chosen.ordinal} is idle (${chosen.usedMiB}/${chosen.totalMiB} MiB): ${chosen.name}`
        )
        process.exit(0)
    }
    console.log(chosen.reason)
    process.exit(chosen.kind === 'busy' ? 1 : 2)
}