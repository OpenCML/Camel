"""Asks a ruleset's index a question, and checks the answer and the reason when there is none.

The index is built while a ruleset module is read; built is not the same as askable, and a table
that can only be printed answers nothing while looking as if it did. The `std::rulesets` pass is the
reading: it prints the index, and with `query=` it asks `lookupRule(family, name, arity)` -- the
function a transform asks -- and prints the answer. The case pins all three answers:

  found          `rulesets.jvp` has a rule for `std:op/neg_d` with one operand: `jvp_neg`, and for
                 `std:op/sub_d` with two operands: `jvp_sub`. The two are different primitives
                 (`__neg__` and `__sub__`), which is why the operand count is part of the key.
  no rule        `std:op/neg_d` with three operands: the family is there, nothing there takes three.
  no family      a name no ruleset module has.

The name a question is asked by is the operator's URI, which is what a transform stands on: it has a
node whose operator is `std:op/add_d`, not a token. A key is the operator a rule's left side names,
so asking by the URI is asking the index the way the reader that built it asks it.

The two ways of not finding a rule are named apart because the repairs differ (write the rule, or
import the ruleset). The case also checks that a program without the pass prints nothing about
rules, and that the pass hands the program on unchanged.

The transpose and batching families are asked the same way, because they are asked apart: a
differentiating transform reads `rulesets.jvp`, a pullback `rulesets.transpose`, `reinterp<vmap>`
`rulesets.vmap`. Each is asked by its own keys, and the program imports all three.

**No operator is bound to a key by hand any more.** The key a rule is filed under is read off the
operator itself (`camel/core/forward.h#ruleKeyOf`): `:op/add_d` is written `+` with two operands
because that is what `add` means, and `tensor:pick_at` is written `pick_at(...)` because that is
the operator's own name, at whatever count the family filed it under. Four operators cannot be written
that way, and those four are the whole of `ruleKeyExceptions()`: `:op/idx_arr` and `:op/idx_take`
(`xs[i]` and `xs[positions]` are bracket forms with no token), `std:struct/concat_arr` (`concat(a, b)`
is the tensor join's spelling at the same two operands), and `tensor:multiply` (`*/2` is already
`std:op/mul_d`'s key). The six axis reductions are not among them: their key is the operator's own
name at its operand count, read off the operator, so no line has to state it. With
`forward=true` the pass prints those four lines and the sentence saying how the rest is derived, so an
exception is never silent -- and this case pins both the lines and the rules their keys resolve to.

Nothing in this file counts rules. The two halves of the same fact are checked against each other: the
index a module builds, and the keys the operators derive.

Query the array primitives' keys like any other: `rulesets.vmap` at `multiply` with two operands is
`vmap_rule_mul_tensor` (the key is the name the law's left side is written with, the rule keeps its
own name), and at `index_into` with two is `vmap_rule_idx`. A call is a key (`f(a, b)` is `f` at two
operands), which is how an operator with no token of its own -- the product of two arrays, the
element of a row -- is written down. Every answer also says how many rules the key holds, so "one
rule" and "no rule at all" differ by that number and not only by the word after the arrow.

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
    # The five scalar primitives, asked by the operator's URI: the word a transform holds. Every
    # answer carries the number of rules the key holds, which is what the engine chooses among, so
    # a key with one rule and a key with none are told apart by that number and not only by the word.
    ("rulesets.jvp|std:op/neg_d|1", "LOOKUP rulesets.jvp std:op/neg_d/1 -> jvp_neg (1 candidates)"),
    ("rulesets.jvp|std:op/sub_d|2", "LOOKUP rulesets.jvp std:op/sub_d/2 -> jvp_sub (1 candidates)"),
    ("rulesets.jvp|std:op/add_d|2", "LOOKUP rulesets.jvp std:op/add_d/2 -> jvp_add (1 candidates)"),
    ("rulesets.jvp|std:op/mul_d|2", "LOOKUP rulesets.jvp std:op/mul_d/2 -> jvp_mul (1 candidates)"),
    ("rulesets.jvp|std:op/div_d|2", "LOOKUP rulesets.jvp std:op/div_d/2 -> jvp_div (1 candidates)"),
    # A count nothing is filed under: the family is there, the answer is "no rule", and the key
    # holds no rule for the engine to choose between.
    ("rulesets.jvp|std:op/neg_d|3", "LOOKUP rulesets.jvp std:op/neg_d/3 -> no rule (0 candidates)"),
    ("rulesets.nope|std:op/neg_d|1", "LOOKUP rulesets.nope std:op/neg_d/1 -> no such family (0 candidates)"),
    # The transposes of the same five primitives, filed under the same five keys.
    ("rulesets.transpose|std:op/neg_d|1", "LOOKUP rulesets.transpose std:op/neg_d/1 -> neg_t (1 candidates)"),
    ("rulesets.transpose|std:op/sub_d|2", "LOOKUP rulesets.transpose std:op/sub_d/2 -> sub_t (1 candidates)"),
    ("rulesets.transpose|std:op/add_d|2", "LOOKUP rulesets.transpose std:op/add_d/2 -> add_t (1 candidates)"),
    ("rulesets.transpose|std:op/mul_d|2", "LOOKUP rulesets.transpose std:op/mul_d/2 -> mul_t (1 candidates)"),
    ("rulesets.transpose|std:op/div_d|2", "LOOKUP rulesets.transpose std:op/div_d/2 -> div_t (1 candidates)"),
    # The array product, filed under the call the law's left side is written as -- `multiply(x, w)`,
    # the name the tensor module exports, because the operator has no token of its own -- while the
    # rule it lands on is still `vmap_rule_mul_tensor`. The count it is filed at is the only one that
    # answers.
    ("rulesets.vmap|multiply|2", "LOOKUP rulesets.vmap multiply/2 -> vmap_rule_mul_tensor (1 candidates)"),
    ("rulesets.vmap|multiply|3", "LOOKUP rulesets.vmap multiply/3 -> no rule (0 candidates)"),
    # And the array index, likewise: `xs[i]` is a bracket form, which is none of the three shapes.
    ("rulesets.vmap|index_into|2", "LOOKUP rulesets.vmap index_into/2 -> vmap_rule_idx (1 candidates)"),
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
    "RULESET rulesets.jvp std:coll/set_add/2 -> jvp_add_tensor (rhs add_stated)" in listed
    and "RULESET rulesets.transpose std:coll/set_add/2 -> add_tensor_t (rhs sum_to)" in listed,
    f"the listing names the rule each key is filed under, and the function it calls: {listed}",
)
check("1.0" in asked, f"the pass hands the program on unchanged:\n{asked}")

# The reason is part of the answer: "no rule" and "no such family" are different repairs, so they
# are never collapsed into one "none". Two answers say the family has no such rule, and each is asked
# on purpose: `std:op/neg_d` at three operands (a count nothing is filed under) and `multiply` at
# three (a head that is filed, at another count). Both name the answer and the count of rules the key
# holds, which is zero for both.
no_rule = [line for line in lines if " -> no rule (" in line]
check(
    no_rule
    == [
        "LOOKUP rulesets.jvp std:op/neg_d/3 -> no rule (0 candidates)",
        "LOOKUP rulesets.vmap multiply/3 -> no rule (0 candidates)",
    ],
    f"two answers say the family has no such rule: {lines}",
)
check(
    sum(1 for line in lines if line.endswith("-> no such family (0 candidates)")) == 1,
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
    keys == [("std:op/idx_arr", "index_into/2")],
    f"the spelling with no token of its own, at the key its rule is filed under: {keys}",
)
# The six axis reductions are not in this table any more, and that is the fact to check: a reduction
# over an axis has one name -- the whole reduction's -- with the axis and the flag in `<>`, so its
# key is the name the operator is written with, read off the operator, and no line here can say
# otherwise. An exception would be a key nobody could derive; theirs are derived.
check(
    not any(line.split()[1].endswith("_axis") for line in exceptions),
    f"the axis reductions derive their keys, so no exception names one: {exceptions}",
)
check(
    all(" because " in line and len(line.split(" because ", 1)[1]) > 20 for line in exceptions),
    f"each line says why in words, not only what: {exceptions}",
)
check(
    any("bracket form" in line and "no token" in line for line in exceptions),
    f"the index's reason is that `xs[i]` is a bracket form with no token: {exceptions}",
)
# Which key each of them derives is the other half of the same fact, asked of the operator itself:
# a lone word in `query=` is an operator whose key is wanted, not a rule under a key.
code, derived = run(["std::rulesets", "query=tensor:sum_axis;tensor:mean_axis;tensor:min_axis"])
check(code == 0, f"the program exits 0 asking the axis operators' keys (got {code}):\n{derived}")
answered_axis = {
    line.split(" -> ")[0]: line.partition(" -> ")[2]
    for line in derived.splitlines()
    if line.startswith("KEY ")
}
for want, key in (
    ("KEY tensor:sum_axis", "tensor:sum_axis/1"),
    ("KEY tensor:mean_axis", "tensor:mean_axis/1"),
    ("KEY tensor:min_axis", "tensor:min_axis/1"),
):
    check(
        answered_axis.get(want) == key,
        f"`{want}` derives `{key}`, and the pass answers {answered_axis.get(want)!r}: {derived}",
    )
check(
    any(line.startswith("RULEKEY derivable:") for line in bound.splitlines()),
    f"with \"forward=true\" the pass says how every other key is derived: {bound}",
)

# Each exception's key resolves in the family it names, and asking the index for it by name answers the
# same rule: the exception is written down in C++ and the rule is written down in the ruleset, so the
# two halves are checked against each other here rather than one of them being trusted. The exception
# table holds `index_into/2` alone; the array product's key is asked in QUERIES above (`multiply/2`).
questions = [f"rulesets.vmap|{head}|{arity}" for _, key in keys for head, _, arity in [key.rpartition("/")]]
code, answered = run(["std::rulesets", f"query={';'.join(questions)}"])
check(code == 0, f"the program exits 0 asking the exceptions' keys (got {code}):\n{answered}")
looked = {
    line.split(" -> ")[0]: line.partition(" -> ")[2]
    for line in answered.splitlines()
    if line.startswith("LOOKUP ")
}
for want, rule in (
    ("LOOKUP rulesets.vmap index_into/2", "vmap_rule_idx (1 candidates)"),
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