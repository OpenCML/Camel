// Shared readings for the autodiff plan: the one diagnostic a refused gradient of a
// function value prints, and the closed-form array a parameter's gradient takes. A
// case keeps its own file, positions and values; the reading lives here once.

// One [Error] diagnostic at the call that asks for the gradient, in source order: a
// related position is named in a bracket and never as the message's `(at file:line)`.
export function refused(assert, input, file, call, related) {
  const text = input.normalized.output
  const errors = text.split('\n').filter((line) => line.includes('[Error]'))
  assert(errors.length === 1, 'expected one diagnostic: ' + text)
  const name = file + '.cml'
  const at = name.replace(/\./g, '[.]')
  assert(errors[0].includes(`${name}:${call}`) && !new RegExp(`[(]at [^)]*${at}:${related}[)]`).test(text),
    'the diagnostic is not located at its call in source order, or carries the position in the message: ' + text)
  return text
}

// The gradient a program prints as one bracketed number array matches the closed form
// inside 1e-9, and no diagnostic is printed.
export function bracketGradient(assert, input, want) {
  const text = input.normalized.output
  const line = text.trim()
  assert(!text.includes('[Error]') && line.startsWith('[') && line.endsWith(']'), 'no gradient array in the output: ' + text)
  const got = line.slice(1, -1).split(',').map((part) => Number(part.trim()))
  assert(got.length === want.length && want.every((w, i) => Math.abs(got[i] - w) < 1e-9),
    `gradient ${JSON.stringify(got)} is not the closed form ${JSON.stringify(want)}: ${text}`)
}
