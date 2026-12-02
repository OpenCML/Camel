// Minimal ONNX ModelProto reader for test verification: lists node op types,
// initializer names, graph input/output names, and graph input dims (numbers
// for fixed extents, strings for symbolic ones) without a protobuf library.
import fs from 'fs'

function* fields(buf, start = 0, end = buf.length) {
    let pos = start
    const varint = () => {
        let result = 0n
        let shift = 0n
        for (;;) {
            const byte = buf[pos++]
            result |= BigInt(byte & 0x7f) << shift
            if ((byte & 0x80) === 0) return result
            shift += 7n
        }
    }
    while (pos < end) {
        const key = Number(varint())
        const field = key >> 3
        const wire = key & 7
        if (wire === 0) {
            yield { field, wire, value: varint() }
        } else if (wire === 2) {
            const len = Number(varint())
            yield { field, wire, start: pos, end: pos + len }
            pos += len
        } else if (wire === 1) {
            pos += 8
        } else if (wire === 5) {
            pos += 4
        } else {
            throw new Error(`unsupported wire type ${wire}`)
        }
    }
}

const text = (buf, f) => buf.toString('utf8', f.start, f.end)
const firstString = (buf, f, field) => {
    for (const g of fields(buf, f.start, f.end)) {
        if (g.field === field && g.wire === 2) return text(buf, g)
    }
    return ''
}

/// Dims of a ValueInfoProto: type = 2 -> tensor_type = 1 -> shape = 2 -> dim = 1 (dim_value = 1,
/// dim_param = 2).
const dimsOf = (buf, info) => {
    const dims = []
    const child = (f, field) => {
        for (const g of fields(buf, f.start, f.end)) {
            if (g.field === field && g.wire === 2) return g
        }
        return null
    }
    const type = child(info, 2)
    const tensor = type && child(type, 1)
    const shape = tensor && child(tensor, 2)
    if (!shape) return null
    for (const d of fields(buf, shape.start, shape.end)) {
        if (d.field !== 1 || d.wire !== 2) continue
        let dim = null
        for (const e of fields(buf, d.start, d.end)) {
            if (e.field === 1 && e.wire === 0) dim = Number(e.value)
            if (e.field === 2 && e.wire === 2) dim = text(buf, e)
        }
        dims.push(dim)
    }
    return dims
}

// ModelProto.graph = 7; ModelProto.metadata_props = 14 (key = 1, value = 2);
// GraphProto: node = 1, initializer = 5, input = 11, output = 12;
// NodeProto.op_type = 4; TensorProto.name = 8; ValueInfoProto.name = 1.
export function readOnnxModel(path) {
    const buf = fs.readFileSync(path)
    const model = { ops: [], initializers: [], initializerTypes: [], inputs: [], inputDims: [], outputs: [], outputDims: [], metadata: {} }
    for (const f of fields(buf)) {
        if (f.field === 14 && f.wire === 2) {
            model.metadata[firstString(buf, f, 1)] = firstString(buf, f, 2)
            continue
        }
        if (f.field !== 7 || f.wire !== 2) continue
        for (const g of fields(buf, f.start, f.end)) {
            if (g.wire !== 2) continue
            if (g.field === 1) model.ops.push(firstString(buf, g, 4))
            else if (g.field === 5) {
                model.initializers.push(firstString(buf, g, 8))
                // A TensorProto's data_type (field 1; ONNX: FLOAT = 1, INT64 = 7) separates a
                // baked-in *weight* -- what "weights must be inputs" refuses -- from the int64
                // shape list an operator carries in the graph (ruling 甲 hands `sum_to` its target
                // as a list). Counting both in one budget made that budget about constants rather
                // than about parameters.
                let type = 0
                for (const t of fields(buf, g.start, g.end)) {
                    if (t.field === 1 && t.wire === 0) type = Number(t.value)
                }
                model.initializerTypes.push(type)
            }
            else if (g.field === 11) {
                model.inputs.push(firstString(buf, g, 1))
                model.inputDims.push(dimsOf(buf, g))
            }
            else if (g.field === 12) {
                model.outputs.push(firstString(buf, g, 1))
                model.outputDims.push(dimsOf(buf, g))
            }
        }
    }
    return model
}

/// The numbers an int64 tensor holds. `int64_data` (field 7) is the packed varints of a type that
/// has negatives, and each one travels as a ten-byte two's-complement varint, which is why the bits
/// are widened to 64 before the sign is read; `raw_data` (field 9) is the same numbers as eight
/// bytes each, little-endian, when the writer chose one buffer. Both readings are here because
/// which one a model uses is the writer's choice, not the test's.
const int64Values = (buf, f, packed) => {
    const values = []
    if (!packed) {
        for (let pos = f.start; pos + 8 <= f.end; pos += 8) values.push(Number(buf.readBigInt64LE(pos)))
        return values
    }
    let pos = f.start
    while (pos < f.end) {
        let bits = 0n
        let shift = 0n
        for (;;) {
            const byte = buf[pos++]
            bits |= BigInt(byte & 0x7f) << shift
            if ((byte & 0x80) === 0) break
            shift += 7n
        }
        values.push(Number(BigInt.asIntN(64, bits)))
    }
    return values
}

/// The graph's nodes with the names they take and give, and the int64 tensors they carry, keyed by
/// the initializer's name: what a test needs to read the bounds a Slice was given (its starts, ends,
/// axes and steps) or the axes a Squeeze was given, none of which `readOnnxModel`'s op list can
/// answer. A bound that is not an initializer is a name the graph computes, which is how a test
/// separates a number the model carries from one it works out.
export function readOnnxNodes(path) {
    const buf = fs.readFileSync(path)
    const nodes = []
    const int64s = {}
    for (const f of fields(buf)) {
        if (f.field !== 7 || f.wire !== 2) continue
        for (const g of fields(buf, f.start, f.end)) {
            if (g.wire !== 2) continue
            if (g.field === 1) {
                const inputs = []
                const outputs = []
                for (const i of fields(buf, g.start, g.end)) {
                    if (i.wire !== 2) continue
                    if (i.field === 1) inputs.push(text(buf, i))
                    else if (i.field === 2) outputs.push(text(buf, i))
                }
                nodes.push({ op: firstString(buf, g, 4), inputs, outputs })
            } else if (g.field === 5) {
                const name = firstString(buf, g, 8)
                // TensorProto.data_type is field 2 (field 1 is the dims), and it is read on its own
                // pass because the order of a message's fields is the writer's. ONNX's INT64 is 7.
                let type = 0
                for (const t of fields(buf, g.start, g.end)) {
                    if (t.field === 2 && t.wire === 0) type = Number(t.value)
                }
                if (type !== 7) continue
                for (const t of fields(buf, g.start, g.end)) {
                    if (t.field === 7 && t.wire === 2) int64s[name] = int64Values(buf, t, true)
                    else if (t.field === 9 && t.wire === 2) int64s[name] = int64Values(buf, t, false)
                }
            }
        }
    }
    return { nodes, int64s }
}
