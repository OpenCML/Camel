// The numeric readings of the composition cases: one number per line of stdout, compared with
// the expected list within 1e-9. The entry's name selects the expected list.
import fs from 'node:fs'

const WANT = {
    'compositions.grad_vmap_f': [2, 4, 6],
    'compositions.vmap_grad_f': [2, 4, 6],
    'compositions.jvp_vjp_f': [1, 2, 3],
    'compositions.grad_vjp_g_linear': [2, 2, 2, 2],
}

function fail(message) {
    console.error(message)
    process.exit(1)
}

const payload = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
const want = WANT[payload.test_name]
if (!want) fail(`no expected values are recorded for the entry '${payload.test_name}'`)
const got = payload.normalized.stdout.trim().split('\n').map((s) => Number(s.trim()))
if (got.length !== want.length) fail(`expected ${want.length} values, got ${JSON.stringify(got)}`)
want.forEach((w, i) => {
    if (!(Math.abs(got[i] - w) <= 1e-9)) fail(`element ${i}: got ${got[i]}, want ${w}`)
})
