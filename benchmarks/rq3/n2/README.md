# The batching corpus

Eight programs that put the batched answer beside the answer the same function gives when it is
applied to one sample at a time, so that a rule layer which batches a whole array at once is checked
against the loop semantics it has to preserve.

Each program prints three lines:

    batched <values>     the answer of `transforms::vmap(f)` over the whole array
    looped  <values>     the answer of `array::vmap(f)`, which applies `f` once per sample
    maxdiff <number>     the largest elementwise difference between the two answers

A construct the rule layer does not batch stops with a `READING_REFUSAL` line that names the
construct and the operator it could not batch, and a diagnostic that says the same in prose; such a
program ends with a non-zero exit code and prints no answer.

The programs, one construct each:

| program | construct |
|---|---|
| `n2_elementwise.cml` | no branch, no loop: the plain arithmetic baseline |
| `n2_branch_arms_differ.cml` | a per-row condition whose two arms both depend on the row, over samples that take both arms and one that lands on the lower bound |
| `n2_branch_constant_arm.cml` | a per-row condition with a constant arm (`if x > 0.0 then x else 0.0`) |
| `n2_relu_constant_else.cml` | the same shape with the constant written as `x * 0.0` |
| `n2_function_value.cml` | a function value built inside the body and called twice |
| `n2_row_reduction.cml` | a reduction over the row (`max`) inside the function |
| `n2_loop_count_from_row.cml` | a loop whose round count is read from the sample |
| `n2_loop_constant_count.cml` | a loop with a constant round count and an integer counter |

Run one of them with:

    camel n2_elementwise.cml std::fvm

Nothing here is timed. The reading is the number of programs whose two answers agree and the largest
difference among them, together with the constructs that are refused and the diagnostic that names
why.