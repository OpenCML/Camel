// The two rows of one per-function scalar `math` case: the float row and the f32 row, each
// comparing `jvp` and `vjp` with a central finite difference. The entry name carries the function,
// so a row that names another function, repeats a width, or reports a failed comparison fails here.
import fs from 'node:fs'

const payload = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
const input = payload.input ?? payload
const testName = input.test_name ?? payload.test_name
const fn = testName.split('/').pop().split('.')[1]
if (!fn) throw new Error(`no function in the entry name: ${testName}`)
const exitCode = input.exit_code ?? payload.exit_code
if (exitCode !== 0) throw new Error(`the case exited ${exitCode}`)
const stdout = input.normalized?.stdout ?? input.stdout ?? payload.normalized?.stdout ?? ''
const lines = stdout.trimEnd().split('\n')
if (lines.length !== 2) throw new Error(`expected two rows (float and f32), got ${lines.length}: ${JSON.stringify(lines)}`)
const widths = ['float', 'f32']
for (let i = 0; i < 2; i++) {
    const prefix = `math ${fn} ${widths[i]} jvp_ok=true vjp_ok=true `
    if (!lines[i].startsWith(prefix)) throw new Error(`row ${i + 1} is not ${prefix.trim()} for ${fn}: ${lines[i]}`)
}
