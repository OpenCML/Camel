// Shared readings for the tiles plans: the lines and rows a run prints, the
// JSON reports its operators print, and the generated JGIR. A case keeps only
// the assertions about its own numbers or graphs.

const NL = '\n'
const split = (text) => text.split(NL).filter(Boolean)

export const stdoutLines = (input) => split(input.normalized.stdout)
export const stderrLines = (input) => split(input.normalized.stderr)
export const outputLines = (input) => split(input.normalized.stdout + input.normalized.stderr)

// The program's own lines: the TILES_ rows are diagnostics beside them.
export const program = (input) => stdoutLines(input).filter((line) => !line.startsWith('TILES_'))

export function rows(input, prefix, { both = false } = {}) {
  return (both ? outputLines(input) : stdoutLines(input))
    .filter((line) => line.startsWith(prefix)).map((line) => JSON.parse(line.slice(prefix.length)))
}

export const placementRows = (input, { both = false } = {}) => rows(input, 'TILES_PLACEMENT ', { both })

export function placement(assert, input, name, { both = false } = {}) {
  const all = placementRows(input, { both })
  const found = all.find((row) => row.graph === name)
  assert(found, `no placement row for ${name}: ${JSON.stringify(all.map((row) => row.graph))}`)
  return found
}

export const residencyRows = (input) => rows(input, 'TILES_RESIDENCY ')

export const jsonLines = (input) => stdoutLines(input).filter((line) => line.startsWith('{')).map((line) => JSON.parse(line))

export const tailJson = (input, count) => input.stdout.trim().split(NL).slice(-count).map((line) => JSON.parse(line))

// The JGIR document a run prints: its own lines and the parsed document. The
// program may print lines after the document, so the end is the line that
// closes the object the document opens (quoted braces are not structure).
export function jgir(input) {
  const lines = input.stdout.trim().split(NL).map((line) => line.trimEnd())
  const start = lines.indexOf('{')
  if (start < 0) return { lines, start, data: undefined }
  const text = lines.slice(start).join(NL)
  let depth = 0
  let quoted = false
  let escaped = false
  let end = -1
  for (let i = 0; i < text.length; i++) {
    const ch = text[i]
    if (quoted) {
      if (escaped) escaped = false
      else if (ch === '\\') escaped = true
      else if (ch === '"') quoted = false
    } else if (ch === '"') {
      quoted = true
    } else if (ch === '{' || ch === '[') {
      depth += 1
    } else if (ch === '}' || ch === ']') {
      depth -= 1
      if (depth === 0) {
        end = i + 1
        break
      }
    }
  }
  if (end < 0) JSON.parse(text)
  return { lines, start, data: JSON.parse(text.slice(0, end)) }
}

export const named = (graphs, name) => graphs.find((graph) => graph.name === name)
export const node = (graph, id) => graph.nodes.find((item) => item.id === id)

// The source nodes of the edges of one kind into a reader, in operand order.
export const operands = (graph, reader, kind) => graph.edges
  .filter((edge) => edge.target === reader.id && edge.kind === kind)
  .sort((a, b) => a.targetIndex - b.targetIndex)
  .map((edge) => node(graph, edge.source))

export function operand(assert, graph, reader, kind, index = 0) {
  const edge = graph.edges.find((item) => item.target === reader.id && item.kind === kind && item.targetIndex === index)
  assert(edge, 'missing ' + kind + ' operand at ' + reader.id)
  return node(graph, edge.source)
}
