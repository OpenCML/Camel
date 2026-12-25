// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

// What a busy host says about the processes holding its cards. The probe is given the same
// fake listings the runner's self-test uses, so this is read without a GPU and without running
// nvidia-smi or ps: the point under test is what the tool makes of those answers, not what this
// host happens to be running.
import os from 'node:os'

import { chooseFreeDevice, FREE_MEMORY_MIB } from '../../free-device.mjs'

const CARD_0 = '0, GPU-00000000-0000-0000-0000-000000000001, 20000, 24576, NVIDIA GeForce RTX 3090'
const CARD_1 = '1, GPU-00000000-0000-0000-0000-000000000002, 19000, 24576, NVIDIA GeForce RTX 3090'
const CARD_2 = '2, GPU-00000000-0000-0000-0000-000000000003, 12, 24576, NVIDIA GeForce RTX 3090'
const BUSY_CARDS = [CARD_0, CARD_1].join('\n')
const BUSY_APPS = [
    'GPU-00000000-0000-0000-0000-000000000001, 4242, /home/tenant/env/bin/python, 5784',
    'GPU-00000000-0000-0000-0000-000000000002, 5150, train_ce.py, 1562',
].join('\n')
const LONG_COMMAND = `/usr/bin/python3.10 ${'/home/own/long-argument '.repeat(12)}end-of-command`
const BUSY_PS = [
    '4242 tenant Fri Dec 25 07:37:22 2026 python /home/tenant/private.py --token tenant-secret',
    `5150 ${os.userInfo().username} Fri Dec 25 07:32:03 2026 ${LONG_COMMAND}`,
].join('\n')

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

check('the idle threshold is unchanged', FREE_MEMORY_MIB === 1024, `got ${FREE_MEMORY_MIB}`)

const busy = await chooseFreeDevice({
    env: {
        CAMEL_TEST_GPU_CARDS: BUSY_CARDS,
        CAMEL_TEST_GPU_APPS: BUSY_APPS,
        CAMEL_TEST_GPU_PS: BUSY_PS,
    },
})
check('no idle card still answers busy', busy.kind === 'busy', `kind ${busy.kind}`)
const reason = busy.reason || ''
for (const [name, expected] of [
    ['the existing card listing stays', 'no idle CUDA device: all 2 cards on this host are held by another process'],
    ['the existing card numbers stay', 'card 0 20000/24576 MiB, card 1 19000/24576 MiB'],
    ['the occupant block is introduced', 'Occupying processes:'],
    ['the first card is named', 'card 0 gpu_uuid GPU-00000000-0000-0000-0000-000000000001'],
    ['the first pid is named', 'pid 4242'],
    ['the first process name is named', 'process_name python'],
    ['the first memory reading is named', 'used_memory 5784 MiB'],
    ['the first user is named', 'user tenant'],
    ['the first start time is named', 'started Fri Dec 25 07:37:22 2026'],
    [
        'our own command begins with the command prefix',
        `command /usr/bin/python3.10 /home/own/long-argument`,
    ],
    ['the second pid is named', 'pid 5150'],
    ['the second process name is named', 'process_name train_ce.py'],
    ['the second user is named', `user ${os.userInfo().username}`],
]) {
    includes(name, reason, expected)
}
check('the reason stays one line', !reason.includes('\n'), JSON.stringify(reason))
check('a long command is cut at the prefix', reason.includes('...'), JSON.stringify(reason))
excludes('the long command does not reach its end', reason, 'end-of-command')
excludes('the command line of another account is not printed', reason, 'tenant-secret')
excludes('a path in the process name is not printed', reason, '/home/tenant')
check('both holders are listed', (reason.match(/gpu_uuid /g) || []).length === 2, reason)

const idle = await chooseFreeDevice({
    env: {
        CAMEL_TEST_GPU_CARDS: [CARD_0, CARD_2].join('\n'),
        CAMEL_TEST_GPU_APPS: BUSY_APPS,
        CAMEL_TEST_GPU_PS: BUSY_PS,
    },
})
check('one idle card is still chosen', idle.kind === 'device' && idle.ordinal === 2, `kind ${idle.kind} ordinal ${idle.ordinal}`)
check('an idle host asks for no occupants', idle.reason === undefined, JSON.stringify(idle.reason))

const none = await chooseFreeDevice({
    env: {
        CAMEL_TEST_GPU_CARDS: BUSY_CARDS,
        CAMEL_TEST_GPU_APPS: '',
        CAMEL_TEST_GPU_PS: '',
    },
})
includes('no compute process is reported as such', none.reason || '', 'nvidia-smi reports no compute process')

const unlisted = await chooseFreeDevice({
    env: {
        CAMEL_TEST_GPU_CARDS: BUSY_CARDS,
        CAMEL_TEST_GPU_APPS: BUSY_APPS,
        CAMEL_TEST_GPU_PS: BUSY_PS.split('\n')[0],
    },
})
includes('a missing ps line leaves the card named', unlisted.reason || '', 'pid 5150')
includes('a missing ps line says what is unknown', unlisted.reason || '', 'user/start unknown')

console.log(`free-device occupants self-test: ${passed} passed, ${failed} failed`)
process.exitCode = failed === 0 ? 0 : 1
