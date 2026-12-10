> 本页并入旧页 `task-295-special-values-handoff.md`、`task-300-fold-signed-zero.md`（旧名保留，供检索）。

**原文页与行数**：`handoff/task-295-special-values-handoff.md`（46 行，其中正文 45 行） + `handoff/task-300-fold-signed-zero.md`（119 行，其中正文 118 行） = 165 行；本页 177 行 = 各旧页正文照搬 163 行 + 结构 14 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 交接两件

## task-295 handoff: the special-value propagation check —— 旧页 `handoff/task-295-special-values-handoff.md`（46 行，下文原文照搬）
第一件：特殊值传播检查的交接。


## Where the shape was decided (read, not guessed)

`docs/design/release/testing/checking.cn.md` reserves this check and says how it relates to precision:
"精度类命题的**抽样域是有限值** … **特殊值是否被改写保持是另一件事**——两侧在同一位置是否给出同类的特殊值
（`nan` 对 `nan`、`+inf` 对 `+inf`、`-inf` 对 `-inf`、负零保号）——由单独的一条检查判，判据是逐位相等而不是误差，
不并进精度的判决，两个判决各占一行。" The proposition list at the top of the same page names the class:
"不要许可的两侧逐位相等，`reassociate`、`contract` 类在有限值上实数相等、特殊值上逐位相等".

`docs/design/release/operators/properties.cn.md` section 7 says the same from the rule side, and already
names which rules destroy a special value: `float_combine` (same-sign coefficients) needs only
`reassociate`; `float_combine_mixed` carries `#requires(reassociate, no_infs, no_signed_zeros)` because
"系数异号时，抵消可能把无穷变成 NaN、把 -0 变成 +0".

**So the check is the explicit implementation of that proposition, not a second one**: the same inputs on
both sides, bit-exact class equality on `nan` / `+inf` / `-inf` / signed zero, its own verdict, never merged
with a precision verdict.

## What is left (exact shapes)

1. `test/cases/opt/special_values/propagation.cml` — one case whose entry prints one line per observation
   (`nan nan`, `+inf +inf`, `-inf -inf`, `-0.0 -0.0`), plus a **negative control** line: with `x = -0.0`,
   `x * 1.0 + x * -1.0` is `+0.0` while the folded `x * 0.0` is `-0.0`, so a check that compares the sign of
   zero must report a difference there. The control's purpose goes in the case comment, and it has to be
   *observed* by running it -- not asserted from the sentence above.
2. `test/plans/feat/opt/special_values.plan.toml` — `id = "opt.special_values"`, one `[[tests]]` entry per
   verdict: the propagation entry (`expect_stdout_exact` on the class lines) and the control entry, so the
   two verdicts stay separate rows. `args = ["${case}", "<entry>", "std::nvm"]`.
3. Readings: `node scripts/check-std-includes.mjs` (0), `node scripts/guards.mjs` (0), and one remote run of
   that plan -- **`-Clean` first**. Quote `[provenance]`, `[TREE] clean`, `[SUMMARY]`.
4. If cheap, the rule-side statement of the same proposition: the mixed-sign form with only `#[reassociate]`
   granted must not rewrite (its `#requires` refuses). If that needs more than a plan entry, write the
   finding down instead of building it.

## Do not

- Do not touch the precision check, rule semantics, or `softmax_matrix` expectations.
- Do not merge the two verdicts, and do not let a green propagation verdict stand in for a red precision one.
- If a rule turns out to lose a special value, that is a finding: report it, do not fix it here.
- Write scope is `src/stdlib/rewrite`, `test/cases`, `test/plans`.

## Why this page exists

The shape is settled and written down above; what remains is one case, one plan and the readings, and that
wants a session free to read Camel case syntax in the same breath rather than guess it.

## task-300: where a negative zero loses its sign at build time —— 旧页 `handoff/task-300-fold-signed-zero.md`（119 行，下文原文照搬）
第二件：负零在 build 时怎么丢符号的交接。


## Readings taken (each is a run, not an inference)

**Five writings of the same zero**, printed as class (`fold_source.cml`, run at `dd3388736a`):

```
0.0 * -1.0   ->  +0.0      two literals folded
-0.0 * 1.0   ->  +0.0      two literals folded
a * 1.0      ->  -0.0      variable times a literal: computed at run time
a            ->  -0.0      the literal itself
0.0 * a      ->  -0.0      literal times a variable: computed at run time
```

So the run-time multiplication keeps the sign and **only the path that folds two constants into one
loses it**. The rule table of `opt.cml` is not involved.

**The `-0.0` literal keeps its sign end to end** (`-0.0` printed as `-0.0` in an earlier run), so the
float data type stores the sign.

## Where the folding happens

`foldConstantCall` (`src/compile/src/gir/builder_when.cpp#Builder::foldConstantCall`) evaluates the call
at build time; `evaluateCallAtBuildTime` -> `GctConstantEvaluator::evalBuiltinCall` turns the operands
into `literal::Value` and computes there:

- `literalOf(args[i])` -- data -> `literal::Value`;
- `literal::Value::{add, sub, mul, div, mod, pow, negate}` -- the arithmetic;
- `value->toData(type)` -- back to the data of the operand's type.

## The conclusion reading 3 was looking for

`src/compile/include/camel/compile/literal.h` says what a `literal::Value` is: "`0.1` is one tenth, not
the double nearest to it" -- it is an **exact decimal value**, and an exact decimal has no signed zero:
zero is zero. So the sign is lost in the representation the *build-time evaluator* computes in, not in
the float data type, not in the fold rule table, and not in the run-time multiply. `toData(float)`
then materializes the exact zero as `+0.0`.

This is the "representation has no sign" answer, one level lower than it was expected: the exact
decimal the evaluator folds in, not the element type.

## What the fix has to answer before it is written

The exactness is deliberate (a decimal literal must mean one tenth, and the type-level arithmetic
depends on it). So the fix is not "compute floats as doubles here": it is to decide which arithmetic is
exact-decimal and which must be IEEE for values of a float element type, and to keep the signed zero
across that boundary. Candidates, in order of how local they are:

1. In `evalBuiltinCall`, when the operand type is a float element type and the operation is one whose
   IEEE result differs only in the sign of zero (`mul`, `div`, `negate`, and `add`/`sub` of two zeros),
   compute the result's sign from the operands' signs in addition to the exact magnitude.
2. Give `literal::Value` a sign for zero and have `toData` keep it; `fromDouble`/`toData` are the two
   ends that would have to agree.

Whichever is chosen, the paired reading is fixed in advance: `0.0 * -1.0` and `-0.0` both print
`-0.0`, the mixed-sign control still shows the sign difference, **and** a differential run (the rules
plan or a fold plan) shows no non-zero result changed, name by name.

## Do not

- Do not touch the cases or the plan of `task-295` (`b5a1197fa0` is frozen and queued).
- Do not pin `+0.0` as an expectation anywhere to make a red go green.
- Do not change the fold rule table; the loss is not there.
## Read-only audit of the flag's propagation (no code changed)

`Value::Rep` has two related fields, `negativeZero` and `imaginaryNegativeZero`, and `toData` reads
them (`toFloating<T>(rational, negativeZero)` returns `-0` when the rational is zero and the flag is
set). Where the flag is *set* today, and where it is dropped:

| function | file:line | keeps the flag? |
|---|---|---|
| `fromRealText` (the literal) | `src/compile/src/literal.cpp:834` | yes -- `negative && rational.num.isZero()`; this is why `-0.0` written in a program keeps its sign |
| `fromDouble` (a value read back as a number) | `:675` | **no** -- the `value == 0.0` arm returns `fromInt64(0)` before the flag is built |
| `negate`, real part | `:1250` | **no** -- the zero arm returns `Rep{result}` with the flag defaulted |
| `negate`, imaginary part | `:1228` | yes, it flips |
| `add` | `:1090` | no -- `Rep{real}` |
| `sub` | `:1100` | no -- `Rep{real}` |
| `mul` | `:1110` | no -- `Rep{rationalMul(a, b)}`; the complex arm goes through `complexRep`, which also defaults it |
| `div` | `:1131` | no -- `Rep{*quotient}` |
| `mod` | `:1161` | no (integers only) |
| `pow` | `:1172` | no |

Footprint if the flag is connected: five functions in one file (`fromDouble` one arm, `add`, `sub`,
`mul`, `div`), the real arm of `negate` one line, and `mod`/`pow` only if the same rule is wanted
there -- some twenty lines in total, **no call sites**: these are `Value` members whose signatures
stay as they are.

The non-zero path is not touched: the flag is set only where the rational is zero, and `toFloating`
reads it only where the rational is zero; the rational of a non-zero value is built exactly as
before. The one place to be careful is `fromDouble`, where the zero arm and the non-finite arm share
one `if` today; they have to become two, and the non-finite arm keeps its present behaviour.

## The two readings of the same value (this is the point to settle)

Design principle 4.x (`docs/design-principles.cn.md:409`) says an operation between literals is
computed at compile time on the **exact** value and rounded once to the target type. An exact real has
no negative zero, so `-0.0 * 1.0` giving `+0.0` is what that principle asks for, while the literal
`-0.0` keeps its sign because it is written that way. **So the fault is not "the fold is wrong": it is
that one value gets two answers depending on whether it was written or computed.**

The two candidates, and what each costs:

1. keep the exact-value reading (fold gives `+0.0`) -- nothing to change in the fold, and the check
   states that a computed zero is a positive zero;
2. make the literal reading the whole language's (a fold keeps the sign) -- the footprint in the
   table above.

A third possibility, which the owner may choose and which is a different change entirely: make the
`-0.0` literal lose its sign too, so that a zero is a zero everywhere. That would change
`fromRealText` and the parser's sign handling, not the fold.

**No patch is prepared for either candidate**: which reading the language takes is a language question
(the owner is being asked), so the code stays as it is.

## Status of `fold_source.cml`

It measures the **phenomenon** (which of five writings keeps the sign), and is not a verdict: what the
test should hold follows from the reading chosen above. Its expectation is left as the strict "all five
are `-0.0`" so the reading stays visible; it must be rewritten to the chosen shape before it is merged.

