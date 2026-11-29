# EACH with an effect in its body: no back end runs it

**Phenomenon.** A comprehension whose body writes (`println`, a write to a shared value) compiles,
and then cannot run: the commit that `std::opt` performs refuses the graph. The refusal is not about
the optimizer; it is the ordering invariant of the EACH body.

**Readings.** A program whose comprehension body calls a function that prints, compiled with
`--comprehension each`:

| pipeline | exit | stdout | stderr |
|---|---|---|---|
| none (baseline) | 0 | `round`, `round`, `round`, `count`, `3` | empty |
| `std::opt std::nvm` | 1 | `count`, `3` | `[Error]: 'std::opt' committed a graph whose conflicting effects are not ordered: node 12 of graph 'main' (:io/println), in the body of an EACH of graph 'main', writ…` |
| `std::prl` | 0 | `round`, `round`, `round`, `count`, `3` | empty |

So `std::nvm` and `std::prl` run it (they do not impose an order), and `std::opt` refuses it. The
three rounds do print, so the body is not dropped; the graph is refused.

**Where the rule is stated.** `src/kernel/include/camel/runtime/node_kind.h`, the entry for
`Each` (`GCNodeKind::Each`): a write to a shared resource in an each body leaves two accesses with
no order, and the commit refuses the graph. The refusal itself comes from the effect-order check in
`src/kernel/runtime/resources.cpp` (`orderIncomplete`).

**The question this card asks, and does not answer.** Is this a capability gap or a design choice?
- If it is a choice, then a rule in `docs/design-principles.cn.md` should say that a body with an
  external effect is outside what an EACH may express — the same way the loop's forms are stated
  there.
- If it is a gap, what the EACH lacks is the *order* its body's accesses would need: two accesses to
  one resource, one per round, with no saying which comes first.

**Consequence seen from another answer.** Because such a graph can never be committed, the chain
statement question (`graph::is_chain_statement`, `nodeStandsForItsRegion`, and its compile-side
twin) answers "an Each is not a statement" where the loop's answer (`standsForRegion`) would be the
honest one — an answer that is unreachable rather than right. The three places say so in comments;
they change together when this card is answered.

No change is proposed here.