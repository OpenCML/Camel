// Verification helpers the entries of `modules.onnx` share. Almost every entry reads the model its
// case wrote, counts operator nodes in the file -- a Loop or If inside a subgraph included, which
// the model reader's top-level operator list cannot see -- or reads the refusal a refused export
// printed. What an entry pins stays in its own script; the reading is written once, here.
import fs from 'node:fs'
import path from 'node:path'
import { readOnnxModel, readOnnxNodes } from '../onnx_ops.mjs'

/// The model the run wrote to `${input.test_tmp}/${name}.onnx`, with `count(op)` over its
/// top-level operators.
export function exported(input, name) {
    const model = readOnnxModel(path.join(input.test_tmp, `${name}.onnx`))
    return { model, count: (op) => model.ops.filter((o) => o === op).length }
}

/// The nodes and int64 tensors of `${input.test_tmp}/${name}.onnx`, as `readOnnxNodes` reads them.
export function exportedNodes(input, name) {
    return readOnnxNodes(path.join(input.test_tmp, `${name}.onnx`))
}

/// How many NodeProto op_type strings equal `op` in the model file, subgraphs included. A node's
/// op_type is field 4 (tag 0x22), so this searches for the tag, the one-byte length and the name;
/// `readOnnxModel` lists only the graph's own nodes, and a Loop or If inside a branch or body is
/// not in that list.
export function opCountInFile(input, name, op) {
    const buf = fs.readFileSync(path.join(input.test_tmp, `${name}.onnx`))
    const mark = Buffer.from([0x22, op.length, ...Buffer.from(op, 'ascii')])
    let n = 0
    for (let at = 0; (at = buf.indexOf(mark, at)) !== -1; at += 1) n += 1
    return n
}

/// The single `RuntimeDiag::TranslationRefused` a `--diag-format json` run printed, at the export
/// pass's stage. An entry that asks for the short format pins the diagnostic with
/// `expect_diagnostic_*`; one that asks for JSON has no short line to read, so it checks the
/// document it asked for.
export function translationRefused(input, assert) {
    const diags = JSON.parse(input.normalized.stderr)
    const refused = diags.filter((x) => x.data && x.data.name === 'RuntimeDiag::TranslationRefused')
    assert(refused.length === 1, `expected exactly one TranslationRefused, got ${refused.length} of ${diags.length} diagnostic(s)`)
    const d = refused[0]
    assert(d.data.stage === 'pass:onnx::export_model', `unexpected diagnostic ${d.data.name} at stage ${d.data.stage}`)
    return d
}
