// The numeric readings of the composition cases: one number per line of stdout, compared with
// the expected list within 1e-9. The entry's base name selects the expected list: a test on
// several back ends runs once per back end, and the copy is named `<name>.<backend>`
// (docs/test-plans.md, "One Test On Several Back Ends").
import fs from 'node:fs'

const WANT = {
    'compositions.grad_vmap_f': [2, 4, 6],
    'compositions.grad_vmap_f_loop': [6, 12, 18],
    'compositions.vmap_grad_f': [2, 4, 6],
    'compositions.vmap_grad_f_loop': [6, 12, 18],
    'compositions.jvp_vjp_f': [1, 2, 3],
    'compositions.grad_vjp_g_linear': [2, 2, 2, 2],
}

// The test's own name, or the base name of a back-end copy of it.
function expectedFor(testName) {
    if (Object.hasOwn(WANT, testName)) return WANT[testName]
    const base = Object.keys(WANT).find((name) => testName.startsWith(name + '.'))
    return base === undefined ? undefined : WANT[base]
}

function fail(message) {
    console.error(message)
    process.exit(1)
}

const payload = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
const want = expectedFor(payload.test_name)
if (!want) fail(`no expected values are recorded for the entry '${payload.test_name}'`)
const got = payload.normalized.stdout.trim().split('\n').map((s) => Number(s.trim()))
if (got.length !== want.length) fail(`expected ${want.length} values, got ${JSON.stringify(got)}`)
want.forEach((w, i) => {
    if (!(Math.abs(got[i] - w) <= 1e-9)) fail(`element ${i}: got ${got[i]}, want ${w}`)
})
