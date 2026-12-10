"""Asks a ruleset's index a question, and checks the answer and the reason when there is none.

The index is built while a ruleset module is read; built is not the same as askable, and a table
that can only be printed answers nothing while looking as if it did. The `std::rulesets` pass is the
reading: it prints the index, and with `query=` it asks `lookupRule(family, head, arity)` -- the
function a transform asks -- and prints the answer. The case pins all three answers:

  found          `rulesets.jvp` has a rule for `-` with one operand: `jvp_neg`, and for `-` with two
                 operands: `jvp_sub`. The two are different primitives (`__neg__` and `__sub__`),
                 which is why the operand count is part of the key.
  no rule        `-` with three operands: the family is there, nothing there takes three.
  no family      a name no ruleset module has.

The two ways of not finding a rule are named apart because the repairs differ (write the rule, or
import the ruleset). The case also checks that a program without the pass prints nothing about
rules, and that the pass hands the program on unchanged.

The transpose and batching families are asked the same way, because they are asked apart: a
differentiating transform reads `rulesets.jvp`, a pullback `rulesets.transpose`, `reinterp<vmap>`
`rulesets.vmap`. Each is asked by its own keys, and the program imports all three.

**No operator is bound to a key by hand any more.** The key a rule is filed under is read off the
operator itself (`camel/core/forward.h#ruleKeyOf`): `:op/add_d` is written `+` with two operands
because that is what `add` means, and `tensor:pick_at` is written `pick_at(...)` because that is
the operator's own name, at whatever count the family filed it under. Eight operators cannot be written
that way, and those eight are the whole of `ruleKeyExceptions()`: `:op/idx_arr` (`xs[i]` is a bracket
form with no token), `tensor:multiply` (`*/2` is already `std:op/mul_d`'s key), and the six axis
reductions, whose URI keeps an identity of the implementation while the one spelling a program writes
is the whole reduction's name with the axis and the flag in `<>` (`sum<axis, keepdims>(xs)`, author's
rule). With
`forward=true` the pass prints those eight lines and the sentence saying how the rest is derived, so an
exception is never silent -- and this case pins both the lines and the rules their keys resolve to.

Nothing in this file counts rules. The two halves of the same fact are checked against each other: the
index a module builds, and the keys the operators derive.

Query the array primitives' keys like any other: `rulesets.vmap` at `mul_tensor` with two operands is
`vmap_rule_mul_tensor`, and at `index_into` with two is `vmap_rule_idx`. A call is a key (`f(a, b)` is
`f` at two operands), which is how an operator with no token of its own -- the product of two arrays,
the element of a row -- is written down.

Usage: python rulesets_lookup.py [--camel PATH]
"""

from __future__ import annotations

import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_ROOT = HERE.parents[3]

sys.path.insert(0, str(REPO_ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

PROGRAM = HERE / "rulesets_lookup.cml"
CAMEL, ARGV = camel_from_argv(REPO_ROOT)

QUERIES = [
    ("rulesets.jvp|-|1", "LOOKUP rulesets.jvp -/1 -> jvp_neg"),
    ("rulesets.jvp|-|2", "LOOKUP rulesets.jvp -/2 -> jvp_sub"),
    ("rulesets.jvp|+|2", "LOOKUP rulesets.jvp +/2 -> jvp_add"),
    ("rulesets.jvp|*|2", "LOOKUP rulesets.jvp */2 -> jvp_mul"),
    ("rulesets.jvp|/|2", "LOOKUP rulesets.jvp //2 -> jvp_div"),
    ("rulesets.jvp|-|3", "LOOKUP rulesets.jvp -/3 -> no rule"),
    ("rulesets.nope|-|1", "LOOKUP rulesets.nope -/1 -> no such family"),
    # The transposes of the same five primitives, filed under the same five keys.
    ("rulesets.transpose|-|1", "LOOKUP rulesets.transpose -/1 -> neg_t"),
    ("rulesets.transpose|-|2", "LOOKUP rulesets.transpose -/2 -> sub_t"),
    ("rulesets.transpose|+|2", "LOOKUP rulesets.transpose +/2 -> add_t"),
    ("rulesets.transpose|*|2", "LOOKUP rulesets.transpose */2 -> mul_t"),
    ("rulesets.transpose|/|2", "LOOKUP rulesets.transpose //2 -> div_t"),
    # The array product, filed under a call because the operator has no token of its own.
    ("rulesets.vmap|mul_tensor|2", "LOOKUP rulesets.vmap mul_tensor/2 -> vmap_rule_mul_tensor"),
    ("rulesets.vmap|mul_tensor|3", "LOOKUP rulesets.vmap mul_tensor/3 -> no rule"),
    # And the array index, likewise: `xs[i]` is a bracket form, which is none of the three shapes.
    ("rulesets.vmap|index_into|2", "LOOKUP rulesets.vmap index_into/2 -> vmap_rule_idx"),
]

failures: list[str] = []


def check(ok: bool, what: str) -> None:
    if not ok:
        failures.append(what)


def run(extra: list[str]) -> tuple[int, str]:
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", str(Path(CAMEL).resolve().parents[1]))
    # No environment switch does this any more: what a run prints about rules is what its passes ask
    # for (design principles: a pass is the interface, not an environment variable).
    env.pop("CAMEL_RULESET_LOOKUP", None)
    env.pop("CAMEL_RULESET_INDEX", None)
    proc = subprocess.run(
        [CAMEL, str(PROGRAM), *extra, *ARGV],
        env=env,
        capture_output=True,
        text=True,
        encoding="utf-8",
    )
    return proc.returncode, proc.stdout


code, quiet = run([])
check(code == 0, f"the program exits 0 without the pass (got {code}):\n{quiet}")
check("LOOKUP" not in quiet, f"no pass asks, so nothing is answered:\n{quiet}")
check("RULESET " not in quiet, f"and nothing is listed either:\n{quiet}")
check("1.0" in quiet, f"the program still runs and prints its value:\n{quiet}")

query = ";".join(question for question, _ in QUERIES)
code, asked = run(["std::rulesets", f"query={query}"])
check(code == 0, f"the program exits 0 with the pass (got {code}):\n{asked}")

lines = [line for line in asked.splitlines() if line.startswith("LOOKUP ")]
expected = [want for _, want in QUERIES]
check(lines == expected, f"the answers are {expected}, got {lines}")

# The index itself is listed by the same pass, one line per rule, and the program still runs. Three
# families are in the program: the two scalar ones and the batching family, which is now the largest
# of the three. What the listing is checked against is the *other* half of the same fact -- the three
# binding tables -- and not a number written here: a rule added to a family, or an operator bound to a
# new key, changes both halves, and a count in this file would go red for the one thing that cannot be
# wrong. So every count below is computed from the tables, and every binding is looked up by name.
listed = [line for line in asked.splitlines() if line.startswith("RULESET ")]
check(listed, f"the pass lists the index it built: {asked}")
check(
    "RULESET rulesets.jvp -/1 -> jvp_neg (rhs neg_tangent)" in listed
    and "RULESET rulesets.transpose -/2 -> sub_t (rhs sub_cotangent)" in listed,
    f"the listing names the rule each key is filed under, and the function it calls: {listed}",
)
check("1.0" in asked, f"the pass hands the program on unchanged:\n{asked}")

# The reason is part of the answer: "no rule" and "no such family" are different repairs, so they
# are never collapsed into one "none". Two answers say the family has no such rule, and each is asked
# on purpose: `-` at three operands (a count nothing is filed under) and `mul_tensor` at three (a
# head that is filed, at another count).
no_rule = [line for line in lines if line.endswith("-> no rule")]
check(
    no_rule == ["LOOKUP rulesets.jvp -/3 -> no rule", "LOOKUP rulesets.vmap mul_tensor/3 -> no rule"],
    f"two answers say the family has no such rule: {lines}",
)
check(
    sum(1 for line in lines if line.endswith("-> no such family")) == 1,
    f"exactly one answer says the family is unknown: {lines}",
)

# No per-operator table is left, so what the pass prints is the other half of the same fact: the keys
# that cannot be derived, with the reason each cannot. They are printed on every run of the pass,
# whatever `forward` says, because an exception only visible on request is an exception nobody reads;
# `forward=true` adds the sentence saying how every other key is derived.
code, bound = run(["std::rulesets", "forward=true"])
check(code == 0, f"the program exits 0 asking for the keys (got {code}):\n{bound}")

# The entries are these: five whose reason is a spelling, and the six axis reductions, whose reason
# is that a reduction over an axis has one name -- the whole reduction's -- with the axis and the
# flag in `<>` (author's ruling, 2026-11-05). The pair went three -> two on 2026-11-03: `:op/ltod`
# was the third earlier the same day (it was bound through the table to `float_of_int/1`, because
# `float` at one operand is a spelling every conversion to a double shares), and it is derived now --
# a conversion's key is the destination's spelling the name ends in (`ltod` -> `float`, one
# operand), and the family holds one rule per operand type under it, which the engine dispatches
# between.
# The bracket form is the one URI with three entries: `xs[i]` reads an element, `xs[.., 0]` reads
# along the dimension its third word names, and `xs[positions]` reads many positions at once, so the
# operator's *count* is what tells its keys apart, and every entry is listed here, one per count.
# The slice is the second such URI and it has three: `t[range(a, b, s)]` and the function form
# build one node of five positional words (the value, the axis, the two bounds and the step, a
# bound the source left out being null) and it is the key `slice/5`; the four-word shape a graph
# can hand a transform -- the same node with the step left out -- is listed beside it, and so is
# the forward half's `slice_stated` (nine URIs, eleven lines).
exceptions = [line for line in bound.splitlines() if line.startswith("RULEKEY-EXCEPTION ")]
# No count here: this file's own rule is that nothing in it counts rules (`Nothing in this file counts
# rules`, above). What the two halves let a run judge, line by line, is that every entry says which
# operator's key it is about, under a head the table files rules for, and why the key cannot be
# derived -- an exception about an operator the index does not know would be a line nobody could act
# on. The arity is not required to be in the table: a shape a graph can hand a transform is a key
# without a rule filed at it (the slice's four words are the five-word rule's node with the step left
# out). Which keys they are is the list below.
heads = {
    line.split()[2].rsplit("/", 1)[0]
    for line in bound.splitlines()
    if line.startswith("RULESET ") and "/" in line.split()[2]
}
for line in exceptions:
    parts = line.split()
    check(len(parts) > 5 and parts[2] == "->" and parts[4] == "because",
          f"an exception line is not '<uri> -> <key> because <why>': {line}")
    check(parts[3].rsplit("/", 1)[0] in heads,
          f"the exception names a head the table files no rule under: {line}")
keys = [(line.split()[1], line.split()[3]) for line in exceptions]
check(
    keys
    == [
        ("std:op/idx_arr", "index_into/2"),
        ("std:op/idx_arr", "index_into_axis/3"),
        ("std:op/idx_take", "index_take/2"),
        ("std:op/slice_sub", "slice/5"),
        ("std:op/slice_sub", "slice/4"),
        ("std:op/slice_sub", "slice_stated/6"),
        ("std:struct/concat_arr", "concat_arr/2"),
        ("tensor:argmax_axis", "argmax/1"),
        ("tensor:argmin_axis", "argmin/1"),
        ("tensor:max_axis", "max/1"),
        ("tensor:mean_axis", "mean/1"),
        ("tensor:min_axis", "min/1"),
        ("tensor:multiply", "mul_tensor/2"),
        ("tensor:sum_axis", "sum/1"),
    ],
    f"the spellings with no token of their own and the six axis reductions, at the keys their rules are filed under: {keys}",
)
check(
    all(" because " in line and len(line.split(" because ", 1)[1]) > 20 for line in exceptions),
    f"each line says why in words, not only what: {exceptions}",
)
check(
    any("bracket form" in line and "no token" in line for line in exceptions),
    f"the index's reason is that `xs[i]` is a bracket form with no token: {exceptions}",
)
check(
    any("std:op/mul_d" in line and "already" in line for line in exceptions),
    f"the product's reason is that `*/2` is already the scalar product's key: {exceptions}",
)
check(
    all(
        any(f"{name}<axis, keepdims>(xs)" in line for line in exceptions)
        for name in ("sum", "mean", "max", "min", "argmax", "argmin")
    ),
    f"each axis reduction's reason is the one name it is written with, in `<>`: {exceptions}",
)
check(
    any(line.startswith("RULEKEY derivable:") for line in bound.splitlines()),
    f"with \"forward=true\" the pass says how every other key is derived: {bound}",
)

# Each exception's key resolves in the family it names, and asking the index for it by name answers the
# same rule: the exception is written down in C++ and the rule is written down in the ruleset, so the
# two halves are checked against each other here rather than one of them being trusted.
questions = [f"rulesets.vmap|{head}|{arity}" for _, key in keys for head, _, arity in [key.rpartition("/")]]
code, answered = run(["std::rulesets", f"query={';'.join(questions)}"])
check(code == 0, f"the program exits 0 asking the exceptions' keys (got {code}):\n{answered}")
looked = {
    line.split(" -> ")[0]: line.partition(" -> ")[2]
    for line in answered.splitlines()
    if line.startswith("LOOKUP ")
}
for want, rule in (
    ("LOOKUP rulesets.vmap index_into/2", "vmap_rule_idx"),
    ("LOOKUP rulesets.vmap mul_tensor/2", "vmap_rule_mul_tensor"),
):
    check(
        looked.get(want) == rule,
        f"`{want}` resolves to {rule}, and the index answers {looked.get(want)!r}",
    )

if failures:
    for failure in failures:
        print(f"FAIL: {failure}")
    raise SystemExit(1)
print("ruleset lookup: PASS")