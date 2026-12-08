# task-295 handoff: the special-value propagation check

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
