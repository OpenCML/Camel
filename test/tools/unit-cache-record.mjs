// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/**
 * Reading the module cache's container and its record, for the tests that check what a run wrote.
 *
 * A container is the header's text lines, a blank line, the unit's record, and the unit's body.
 * The record is its own binary format (`kRecordMagic`, `kRecordVersion` in `unit_cache.h`): the
 * magic, one little-endian 32-bit version, then the fields in the order `renderUnitRecord` writes
 * them -- every string a little-endian u32 length and its bytes, every count a u32 and every flag
 * one byte holding 0 or 1. `parseRecord` reads those bytes the way `parseUnitRecord` does, so a
 * test asks the record's fields and arrays what a run wrote there.
 *
 * `readContainer` takes the file's bytes as a Buffer or as the one-character-per-byte latin1 string
 * the cache tests already read files with; every field it returns is a view of those bytes, so a
 * test that patches a container in place can write into its Buffer. `renderRecord` writes the
 * record back from the fields `parseRecord` returned, and `replaceRecord` puts it back in its
 * container, so a test can hand a later run a record that differs in exactly one field.
 */

export const RECORD_MAGIC = 'CAMELCMR'
/// Version 2 added each declared graph's result alias and allocation to its effect
/// (`UnitGraphEffect::result` and `allocates`): two opaque byte fields after the freely arranged
/// flag. A version-1 record carries neither. Version 3 added the rule shapes (`shapes`): the
/// fields a `Match<rule>` record is built from.
export const RECORD_VERSION = 3

/**
 * The record's bytes, the way `renderUnitRecord` writes them: the inverse of `parseRecord` for
 * every field it returns. A test that wants a record one compile wrote to be read another way --
 * a field removed, a flag moved -- renders the parsed record and puts it back in its container.
 */
export function renderRecord(record) {
    const parts = []
    const u32 = (value) => {
        const bytes = Buffer.alloc(4)
        bytes.writeUInt32LE(value >>> 0, 0)
        parts.push(bytes)
    }
    const u8 = (value) => parts.push(Buffer.from([value & 0xff]))
    const flag = (value) => u8(value ? 1 : 0)
    const bytesOf = (value) => (Buffer.isBuffer(value) ? value : Buffer.from(String(value), 'utf8'))
    const text = (value) => {
        const bytes = bytesOf(value)
        u32(bytes.length)
        parts.push(bytes)
    }
    parts.push(Buffer.from(RECORD_MAGIC, 'latin1'))
    u32(RECORD_VERSION)
    text(record.unit)
    text(record.interfaceFingerprint)
    text(record.declaredInterfaceFingerprint)
    u32(record.effects.length)
    for (const effect of record.effects) {
        u32(effect.localId)
        flag(effect.exitTypeChanged)
        text(effect.signature)
        text(effect.exitType)
        text(effect.resources)
        flag(effect.freelyArranged)
        text(effect.result)
        text(effect.allocates)
        flag(effect.reachesAtomic)
    }
    u32(record.topLevelSegments)
    u32(record.functionGraphs)
    flag(record.hasBody)
    u32(record.tags.length)
    for (const tag of record.tags) {
        text(tag.ident)
        u8(tag.on)
        flag(tag.exported)
        u32(tag.typeParams.length)
        for (const name of tag.typeParams) text(name)
        u32(tag.functionTypeParams.length)
        for (const name of tag.functionTypeParams) text(name)
        text(tag.when)
        u32(tag.aliases.length)
        for (const alias of tag.aliases) text(alias)
        u32(tag.params.length)
        for (const param of tag.params) {
            text(param.name)
            text(param.type)
            u8(param.kind)
            text(param.valueType)
        }
    }
    u32(record.rules.length)
    for (const rule of record.rules) {
        text(rule.module)
        text(rule.name)
        text(rule.head)
        flag(rule.operatorHead)
        u32(rule.arity)
        u32(rule.operatorUris.length)
        for (const uri of rule.operatorUris) text(uri)
    }
    const shapes = record.shapes ?? []
    u32(shapes.length)
    for (const shape of shapes) {
        text(shape.module)
        text(shape.name)
        text(shape.qualified)
        flag(shape.generic)
        u32(shape.fields.length)
        for (const field of shape.fields) {
            text(field.name)
            u8(field.kind)
            text(field.type)
        }
    }
    u32(record.genericInstances.length)
    for (const instance of record.genericInstances) text(instance)
    u32(record.warnings.length)
    for (const warning of record.warnings) text(warning)
    u32(record.imports.length)
    for (const imported of record.imports) text(imported)
    u32(record.importUnits.length)
    for (const unit of record.importUnits) text(unit)
    text(record.declaredInterface)
    return Buffer.concat(parts)
}

/**
 * A copy of the container with its record replaced by `record`: the header's `record` count is
 * rewritten to the new length, the payload count and the body are kept as they are.
 */
export function replaceRecord(input, record) {
    const bytes = asBytes(input)
    const container = readContainer(bytes)
    const headerEnd = bytes.indexOf(Buffer.from('\n\n', 'latin1'))
    const recordBytes = renderRecord(record)
    const header = bytes
        .subarray(0, headerEnd)
        .toString('latin1')
        .split('\n')
        .map((line) => (line.startsWith('record ') ? `record ${recordBytes.length}` : line))
        .join('\n')
    return Buffer.concat([
        Buffer.from(`${header}\n\n`, 'latin1'),
        recordBytes,
        bytes.subarray(container.bodyStart, container.bodyStart + container.body.length),
    ])
}

function asBytes(input) {
    if (Buffer.isBuffer(input)) return input
    if (typeof input === 'string') return Buffer.from(input, 'latin1')
    return Buffer.from(input)
}

/** The container's header fields, and the bytes of its record and its body. */
export function readContainer(input) {
    const bytes = asBytes(input)
    const headerEnd = bytes.indexOf(Buffer.from('\n\n', 'latin1'))
    if (headerEnd < 0) throw new Error('the container has no blank line after its header')
    let version = null
    const fields = {}
    for (const line of bytes.subarray(0, headerEnd).toString('latin1').split('\n')) {
        if (line.length === 0) continue
        if (line.startsWith('CAMELCMC ')) {
            version = Number(line.slice('CAMELCMC '.length))
            continue
        }
        const space = line.indexOf(' ')
        if (space > 0) fields[line.slice(0, space)] = line.slice(space + 1)
    }
    if (version === null || !Number.isInteger(version)) {
        throw new Error('the container has no CAMELCMC header line')
    }
    const recordStart = headerEnd + 2
    const recordBytes = Number(fields.record ?? 0)
    const payloadBytes = Number(fields.payload ?? 0)
    const bodyStart = recordStart + recordBytes
    if (
        !Number.isInteger(recordBytes) ||
        !Number.isInteger(payloadBytes) ||
        recordBytes < 0 ||
        payloadBytes < 0 ||
        bodyStart + payloadBytes > bytes.length
    ) {
        throw new Error(
            `the container is shorter than its counts say (record ${fields.record}, payload ${fields.payload}, ${bytes.length} bytes)`
        )
    }
    return {
        version,
        fields,
        recordStart,
        bodyStart,
        record: bytes.subarray(recordStart, bodyStart),
        body: bytes.subarray(bodyStart, bodyStart + payloadBytes),
    }
}

/** The record's fields and arrays, read the way `parseUnitRecord` reads them. */
export function parseRecord(input) {
    const bytes = asBytes(input)
    let at = 0
    const need = (count) => {
        if (bytes.length - at < count) throw new Error('the record ends before its fields do')
    }
    const u8 = () => {
        need(1)
        return bytes[at++]
    }
    const u32 = () => {
        need(4)
        const value = bytes.readUInt32LE(at)
        at += 4
        return value
    }
    const flag = () => {
        const value = u8()
        if (value > 1) throw new Error(`the record holds the flag ${value}, not 0 or 1`)
        return value === 1
    }
    const stringBytes = () => {
        const length = u32()
        need(length)
        const value = bytes.subarray(at, at + length)
        at += length
        return value
    }
    const text = () => stringBytes().toString('utf8')
    const bytesField = () => Buffer.from(stringBytes())
    const array = (read) => {
        const count = u32()
        if (count > bytes.length - at) throw new Error('the record counts more items than it holds')
        const out = []
        for (let i = 0; i < count; i++) out.push(read())
        return out
    }
    need(RECORD_MAGIC.length)
    const magic = bytes.subarray(at, at + RECORD_MAGIC.length).toString('latin1')
    at += RECORD_MAGIC.length
    if (magic !== RECORD_MAGIC) throw new Error(`the record's magic is ${JSON.stringify(magic)}`)
    const version = u32()
    if (version !== RECORD_VERSION) throw new Error(`the record's version is ${version}`)

    const record = {
        unit: text(),
        interfaceFingerprint: text(),
        declaredInterfaceFingerprint: text(),
    }
    record.effects = array(() => ({
        localId: u32(),
        exitTypeChanged: flag(),
        signature: bytesField(),
        exitType: bytesField(),
        resources: bytesField(),
        freelyArranged: flag(),
        // Where the body's result comes from and what it allocates: two bytes and a flag with
        // the resource's class and name, or empty when the writer recorded neither.
        result: bytesField(),
        allocates: bytesField(),
        reachesAtomic: flag(),
    }))
    record.topLevelSegments = u32()
    record.functionGraphs = u32()
    record.hasBody = flag()
    record.tags = array(() => {
        const tag = {
            ident: text(),
            on: u8(),
            exported: flag(),
            typeParams: array(text),
            functionTypeParams: array(text),
            when: text(),
            aliases: array(text),
        }
        tag.params = array(() => ({
            name: text(),
            type: text(),
            kind: u8(),
            valueType: text(),
        }))
        return tag
    })
    record.rules = array(() => ({
        module: text(),
        name: text(),
        head: text(),
        operatorHead: flag(),
        arity: u32(),
        operatorUris: array(text),
    }))
    // A rule shape: what `Match<rule>` is built from, so a module declared from its record answers
    // the match records of its rules before their text is read.
    record.shapes = array(() => ({
        module: text(),
        name: text(),
        qualified: text(),
        generic: flag(),
        fields: array(() => ({
            name: text(),
            kind: u8(),
            type: text(),
        })),
    }))
    record.genericInstances = array(text)
    record.warnings = array(text)
    record.imports = array(text)
    record.importUnits = array(text)
    record.declaredInterface = bytesField()
    if (at !== bytes.length) throw new Error('the record has bytes after its last field')
    return record
}
