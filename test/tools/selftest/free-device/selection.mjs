// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What the card selector makes of a host's memory figures. The probe is given fake listings, so
// this is read without a GPU and without running nvidia-smi: the point under test is the choice
// and the reason, not what this host happens to be running. Another tenant's pid, user or command
// line is not part of those figures, and the reason must not grow one.
import {
    chooseCardWithMostFree,
    chooseFreeDevice,
    FREE_MEMORY_MIB,
    parseCards,
    remainingMiB
} from '../../free-device.mjs'

const list = (specs) =>
    specs
        .map(
            ([ordinal, used, total]) =>
                `${ordinal}, GPU-00000000-0000-0000-0000-00000000000${ordinal + 1}, ${used}, ${total}, NVIDIA GeForce RTX 3090`
        )
        .join('\n')

// Card 0 is too full, card 1 has the most room while another tenant is using 3 GiB of it, card 2
// has a tenant's 22 GiB on it and still has room, and card 3 is below the bar. The chosen card is
// card 1: another tenant's use is not a reason to leave a card out, its remaining memory is.
const MOST_FREE = list([
    [0, 24000, 24576],
    [1, 3000, 24576],
    [2, 22000, 24576],
    [3, 23000, 24576]
])
const NONE_FREE = list([
    [0, 24000, 24576],
    [1, 23000, 24576],
    [2, 22529, 24576]
])

let passed = 0
let failed = 0
function check(name, ok, detail) {
    if (ok) {
        passed += 1
        return
    }
    failed += 1
    console.log(`FAIL ${name}${detail ? `: ${detail}` : ''}`)
}
function includes(name, text, expected) {
    check(name, text.includes(expected), `expected ${JSON.stringify(expected)} in ${JSON.stringify(text)}`)
}
function excludes(name, text, unexpected) {
    check(name, !text.includes(unexpected), `did not expect ${JSON.stringify(unexpected)} in ${JSON.stringify(text)}`)
}

check('the threshold is 2 GiB of remaining memory', FREE_MEMORY_MIB === 2048, `got ${FREE_MEMORY_MIB}`)

const most = await chooseFreeDevice({ env: { CAMEL_TEST_GPU_CARDS: MOST_FREE } })
check('the card with the most remaining memory is chosen', most.kind === 'device' && most.ordinal === 1, `kind ${most.kind} ordinal ${most.ordinal}`)
check('a card another tenant is using can be chosen when it has room', most.usedMiB === 3000, `used ${most.usedMiB}`)
check('the chosen card reports its remaining memory', remainingMiB(most) === 21576, `remaining ${remainingMiB(most)}`)

// The bar is remaining memory, not memory in use: exactly 2048 MiB left is eligible, one MiB less
// is not, and the eligible one is chosen even though its `used` figure is large.
const boundary = await chooseFreeDevice({
    env: {
        CAMEL_TEST_GPU_CARDS: list([
            [0, 22529, 24576],
            [1, 22528, 24576]
        ])
    }
})
check('exactly the bar is eligible and one MiB under it is not', boundary.kind === 'device' && boundary.ordinal === 1, `kind ${boundary.kind} ordinal ${boundary.ordinal}`)

const tie = await chooseFreeDevice({
    env: {
        CAMEL_TEST_GPU_CARDS: list([
            [0, 19576, 24576],
            [1, 19576, 24576]
        ])
    }
})
check('an ordinal tie goes to the lower card', tie.kind === 'device' && tie.ordinal === 0, `kind ${tie.kind} ordinal ${tie.ordinal}`)

const busy = await chooseFreeDevice({ env: { CAMEL_TEST_GPU_CARDS: NONE_FREE } })
check('no card with enough room still answers busy', busy.kind === 'busy', `kind ${busy.kind}`)
const reason = busy.reason || ''
for (const [name, expected] of [
    ['the skip says the bar it missed', 'no CUDA device has at least 2048 MiB free'],
    ['the first card and its free room are named', 'card 0 24000/24576 MiB (576 MiB free)'],
    ['the second card and its free room are named', 'card 1 23000/24576 MiB (1576 MiB free)'],
    ['the third card and its free room are named', 'card 2 22529/24576 MiB (2047 MiB free)'],
    ['the skip says the test was not run', 'so it is skipped rather than run']
]) {
    includes(name, reason, expected)
}
check('the reason stays one line', !reason.includes('\n'), JSON.stringify(reason))
excludes('the reason names no process block', reason, 'Occupying processes')
excludes('the reason says no card is held by another process', reason, 'held by another process')
excludes('the reason carries no pid', reason, 'pid ')
excludes('the reason carries no user name', reason, 'user ')

// The variable moves the bar and means the same thing there: the least remaining memory a card
// must have. Under a 1024 MiB bar, card 2's 2047 MiB is enough.
const lowerBar = await chooseFreeDevice({
    env: { CAMEL_TEST_GPU_CARDS: NONE_FREE, CAMEL_TEST_GPU_FREE_MIB: '1024' }
})
check('the environment moves the remaining-memory bar', lowerBar.kind === 'device' && lowerBar.ordinal === 2, `kind ${lowerBar.kind} ordinal ${lowerBar.ordinal}`)

// The retry choice leaves the card that just failed out: among the rest it still takes the most
// remaining card. With no other eligible card the answer is busy and says which card was left out.
const retried = await chooseFreeDevice({ env: { CAMEL_TEST_GPU_CARDS: MOST_FREE }, excludeOrdinal: 1 })
check('a retry leaves the failed card out and takes the most remaining of the rest', retried.kind === 'device' && retried.ordinal === 2, `kind ${retried.kind} ordinal ${retried.ordinal}`)
const onlyOne = list([
    [0, 24000, 24576],
    [1, 3000, 24576]
])
const noRetry = await chooseFreeDevice({ env: { CAMEL_TEST_GPU_CARDS: onlyOne }, excludeOrdinal: 1 })
check('a retry with no other eligible card answers busy', noRetry.kind === 'busy', `kind ${noRetry.kind}`)
includes('the retry reason says the failed card was left out', noRetry.reason || '', 'other than card 1, which just ran out of memory')
includes('the retry reason still names the cards', noRetry.reason || '', 'card 0 24000/24576 MiB (576 MiB free)')

const none = await chooseFreeDevice({ env: { CAMEL_TEST_GPU_CARDS: '' } })
check('a host with no card is absent, not busy', none.kind === 'absent', `kind ${none.kind}`)

const chosenByHand = chooseCardWithMostFree(parseCards(MOST_FREE), { limitMiB: 2048 })
check('the pure choice takes the most remaining eligible card', chosenByHand && chosenByHand.ordinal === 1, JSON.stringify(chosenByHand))

console.log(`free-device selection self-test: ${passed} passed, ${failed} failed`)
process.exitCode = failed === 0 ? 0 : 1
