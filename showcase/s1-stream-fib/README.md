# S1 — a Fibonacci stream

The showcase design's stream row asks for a
program that exercises `T..` and gives the same result under a stream schedule as under a
batch one. This is the smallest program that does: a stream built by the prelude's `unfold`, whose
step carries **two** values (a pair) across the pull.

`fib.cml` is the whole example.

## The stream, term by term

| what the code does | what it means |
|---|---|
| `func fib(limit: int) => int.. sync` | a stream producer: `int..` is a stream of `int`, built once per call |
| `unfold((0, 1), step)` | the stream's state is the pair `(a, b)`, starting from `(0, 1)`; `unfold` asks the step for one element per pull |
| `if p.0 < limit then (p.0, (p.1, p.0 + p.1)) else null` | emit `a` and hand the next state `(b, a + b)`; `null` ends the stream |
| `loop for v in fib(50) do println(v)` | a consumer: an effect-only walk prints the ten elements below 50 |
| `(loop total = 0 for v in fib(50) do total + v)->last_or<0>` | a second call, hence a second stream, summing the same elements; `last_or<0>` reads the final sum |

`loop for v in fib(50) do println(v)` has no state on its head: a stateful loop over a stream is
itself a stream, and runs only when something consumes it, so the effect-only walk is written
without one. A stream is a value, not a handle: each consumption drives its producer again, and
each call to `fib` starts a fresh `unfold` from `(0, 1)`.

## What the reading pins

`test/plans/feat/showcase_s1.plan.toml` pins the whole standard output — the ten Fibonacci numbers
below 50 and their sum, 88 — on all four back ends (`std::nvm`, `std::fvm`, `std::jit`, `std::prl`)
in the fast layer. Two mistakes a lowering can
make are visible in that sequence and nowhere else: dropping one of the two carried values, and
writing the second state before reading what the first one replaced (`s + i` reading the new `i`).
The second mistake does not crash; it prints a different sum.