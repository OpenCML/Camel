"""A block's body compiles into a program of its own, the block's operator runs it, and the
program it was compiled for keeps its own graphs.

A block is an operator whose implementation is a program: it is compiled by the same compiler and
run by the same VM, and no pass walks into it (graph-editing design 5, design principles 9.12).
This case measures the arrangement on one program, in four readings:

  * `test::block_body` hands the compiler two bodies written as text and compiles each as a program
    of its own: `BLOCK_BODY built <what> graphs=… nodes=…`, and one line per graph of each
    (`BLOCK_BODY graph <what> <graph> nodes=…`);
  * the entry program, read in the same run and by `std::stats`: the graphs and nodes are the ones
    the program had without the pass. The pass prints the counts it saw before and after
    (`BLOCK_BODY entry graphs a -> b nodes c -> d`), so the comparison is in one run;
  * the values two blocks answer through one kernel (`BLOCK_CALL <uri> argument=… value=…`): the
    URI finds the operator through the executor manager (`block` protocol), the operator the call
    stands for names which program of the context's store to run, and the value is the body's own
    arithmetic;
  * the same block run a second time, after its first run is over, so "the program is pinned to the
    context" is a value and not the absence of a crash;
  * the `std::jgir` document of the same pipeline: the graphs it names are the entry program's, and
    the bodies added none of them to it.

The block's own node in the outer graph, its record, and the front end that writes a body are the
steps after this one.
"""
import json
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

EXE, ARGV = camel_from_argv(ROOT)
SOURCE = str(ROOT / "test/cases/loops/captures.cml")
BODY_PASS = "test::block_body"


def invoke(*args):
    return subprocess.run([EXE, *ARGV, *args], cwd=ROOT, capture_output=True, text=True)


def stats(*passes):
    p = invoke(SOURCE, *passes, "std::stats", "std::nop")
    assert p.returncode == 0, p.stderr
    lines = [line for line in p.stdout.splitlines() if line.startswith("GRAPH_STATS ")]
    assert len(lines) == 1, f"expected one GRAPH_STATS line, got {len(lines)}: {p.stdout[:400]}"
    return json.loads(lines[0][len("GRAPH_STATS ") :])


def numbered(line):
    return {name: int(value) for name, value in re.findall(r"(graphs|nodes)=(\d+)", line)}


plain = stats()
with_body = invoke(SOURCE, BODY_PASS, "std::stats", "std::nop")
if with_body.returncode != 0:
    tail = (with_body.stderr or with_body.stdout).strip().splitlines()
    raise AssertionError(f"rc={with_body.returncode} {tail[-1][:200] if tail else 'no output'}")
lines = with_body.stdout.splitlines()
body_lines = [line for line in lines if line.startswith("BLOCK_BODY ")]
call_lines = [line for line in lines if line.startswith("BLOCK_CALL ")]
trait_lines = [line for line in lines if line.startswith("BLOCK_TRAITS ")]
# What the pass said, on this case's own stdout: the plan pins these lines, so the reading is
# checked as text and not only as the numbers the assertions below derive from it.
arrange_lines = [line for line in lines if line.startswith("BLOCK_ARRANGE ")]
cost_lines = [line for line in lines if line.startswith("BLOCK_COST ")]
bits_lines = [line for line in lines if line.startswith("BLOCK_BITS ")]
hash_lines = [line for line in lines if line.startswith("BLOCK_HASH ")]
for line in body_lines + trait_lines + bits_lines + arrange_lines + cost_lines + call_lines + hash_lines:
    print(line)

# Naming a body walks its graphs, and a body with function constants names the same callee again and
# again: the walk caches a graph's canonical form, so the count is linear in the graphs a body names
# and not quadratic in the constants it holds.
#
# The numbers below are thresholds, and here is what they are measured against. Each body names about
# two graphs (its root and its function's), so the linear expectation for the bodies this case builds
# is `2 * bodies` -- around 44 here -- and `computed` is that plus the callees a body reaches. A walk
# with no cache over the same bodies would name a callee once per constant that holds it: hundreds of
# calls for the bodies with function values, and thousands once a body holds several. 400 is an order
# of magnitude above the linear figure and well under the quadratic one; it is not a magic number but
# the boundary between the two shapes. `cached > 0` says the cache is actually reached: `fntwo` names
# one callee from two constants, so at least one answer has to come out of the cache.
#
# The cache is only sound if the form it answers is the form that graph has on its own -- a cached
# answer that borrowed a caller's cycle accounting would name a block after whoever asked first. So
# every body is hashed a second time with the cache switched off, and `verified` counts those pairs
# while `mismatched` counts the disagreements. Both are pinned: a mismatch is a defect in the cache,
# and `verified` is checked against the body count below, so adding a body moves both together.
assert len(hash_lines) == 1, hash_lines
hash_work = re.fullmatch(
    r"BLOCK_HASH computed=(\d+) cached=(\d+) verified=(\d+) mismatched=(\d+)", hash_lines[0]
)
assert hash_work, hash_lines[0]
computed, cached = int(hash_work.group(1)), int(hash_work.group(2))
verified, mismatched = int(hash_work.group(3)), int(hash_work.group(4))
assert mismatched == 0, hash_lines[0]
assert cached > 0, hash_lines[0]
assert computed < 400, hash_lines[0]

# Twenty-two bodies, each a program of its own: a root graph and the function's graph, in a program
# that is not the one they were compiled for.
built = [line for line in body_lines if line.startswith("BLOCK_BODY built ")]
assert len(built) == 22, f"expected twenty-two bodies to compile, got: {body_lines}"
# One cached-or-not pair per body, read against the body count rather than a number written twice.
assert verified == len(built), hash_lines[0]
bodies = {}
for line in built:
    what = line[len("BLOCK_BODY built ") :].split(" ")[0]
    counts = numbered(line)
    assert counts["graphs"] >= 2, line
    assert counts["nodes"] >= 1, line
    bodies[what] = counts
# A program has a root graph (design principles 2.3), and the graphs of a program are named among
# that program's graphs only: the name is no identity across two programs, so the counts are the
# identity this case uses.
graphs_of = {}
for line in body_lines:
    if not line.startswith("BLOCK_BODY graph "):
        continue
    parts = line[len("BLOCK_BODY graph ") :].split(" ")
    what, graph = parts[0], parts[1]
    graphs_of.setdefault(what, []).append(graph)
for what, counts in bodies.items():
    assert len(graphs_of.get(what, [])) == counts["graphs"], (what, graphs_of.get(what), counts)
    assert "__root__" in graphs_of[what], (what, graphs_of[what])

# The block's operator is named by what its body computes, and its record is what the body does:
# both are read off the body's own graph, not written by this case.
traits = {}
for line in trait_lines:
    match = re.fullmatch(
        r"BLOCK_TRAITS (\S+) uri=(block:[0-9a-f]{16}) pure=(\w+) mayFault=(\w+) "
        r"mayNotTerminate=(\w+) foldable=(\w+) portable=([0-9a-f]{16})",
        line,
    )
    assert match, line
    traits[match.group(1)] = {
        "uri": match.group(2),
        "pure": match.group(3) == "true",
        "portable": match.group(7),
        "mayFault": match.group(4) == "true",
        "mayNotTerminate": match.group(5) == "true",
        "foldable": match.group(6) == "true",
    }
assert set(traits) == set(bodies), (set(traits), set(bodies))
uris = {what: entry["uri"] for what, entry in traits.items()}
# The names the two pair assertions below are about, printed on one line: a red here is read from
# this line without opening the whole transcript, and the hash itself is not pinned when it is
# right (a block's name is a reading of its body, not a constant the case writes down).
print(
    "block_body uris: "
    + " ".join(
        f"{what}={uris[what]}"
        for what in (
            "hot",
            "chill",
            "hot_again",
            "after_call_left",
            "after_call_right",
            "loop_state_left",
            "loop_state_right",
            "fnone",
            "fntwo",
            "fnone_again",
            "fncap",
            "fncap_again",
        )
    )
)
# Four bodies that compute different things are four blocks.
assert len({uris["body"], uris["second"], uris["effectful"], uris["fallible"]}) == 4, uris
# The same body, compiled twice, is one block under one name: a body is compiled as the block's own
# module, so the name of the module that handed it over is not an input of its identity.
assert uris["twin"] == uris["body"], (uris["body"], uris["twin"])
# A constant the walk cannot read as text -- a function value -- is named by what it holds and by
# where the walk meets it, not by the slot an allocator put it in (D-1129-073 ②): the same body
# compiled twice is one block (`fnone` and `fnone_again`), and a second such constant in a second
# place of one body is a second block (`fntwo`). The first half is the defect this pair was written
# for: with the slot in the hash, `fnone` and `fnone_again` were two names, and neither survived a
# second run.
assert uris["fnone"] == uris["fnone_again"], (uris["fnone"], uris["fnone_again"])
assert uris["fntwo"] != uris["fnone"], (uris["fnone"], uris["fntwo"])
assert uris["fnone"] != uris["body"], (uris["body"], uris["fnone"])
# The same body, the same place, a different captured value: a closure is what it captured as well as
# what graph it names, so `fncap` is not `fnone` (the part the first version of the identity left out).
# And the negative control, without which "different" would also be explained by the two bodies
# standing in different places: the same text with the same capture under another function name is
# one block, `fncap_again`.
assert uris["fncap"] != uris["fnone"], (uris["fnone"], uris["fncap"])
assert uris["fncap"] == uris["fncap_again"], (uris["fncap"], uris["fncap_again"])
# The record, read from the body's graphs: arithmetic is pure and cannot fault, printing is not
# pure, and a division can divide by zero.
assert traits["body"]["pure"] and not traits["body"]["mayFault"], traits["body"]
assert not traits["body"]["mayNotTerminate"] and traits["body"]["foldable"], traits["body"]
assert traits["second"]["pure"] and not traits["second"]["mayFault"], traits["second"]
assert not traits["effectful"]["pure"], traits["effectful"]
assert traits["fallible"]["pure"] and traits["fallible"]["mayFault"], traits["fallible"]
# A body that calls itself never returns, and that is a fact of the record now, beside the fault:
# it is not hidden in `foldable`, which goes on saying only that the result may be kept.
assert traits["spin"]["mayNotTerminate"] and traits["spin"]["foldable"], traits["spin"]
# The family layer, asked through its own functions: the block whose body ends is freely arrangeable,
# the block whose body calls itself is not, and the term that fails is the termination one. This is
# the fact store's answer, not the record this case checked above -- and it only says "may not end"
# because the body's graph says so: take the call out of the body and the same line turns over.
arrange = {}
for line in arrange_lines:
    match = re.fullmatch(r"BLOCK_ARRANGE (\S+) family=(.+) all=(\d) terminates=(\d) foldable_field=(\d)", line)
    assert match, line
    arrange[match.group(1)] = {
        "family": match.group(2),
        "all": match.group(3) == "1",
        "terminates": match.group(4) == "1",
        "foldable": match.group(5) == "1",
    }
assert arrange["body"]["terminates"] and "may not terminate" not in arrange["body"]["family"], arrange
assert not arrange["spin"]["all"] and not arrange["spin"]["terminates"], arrange
assert "may not terminate" in arrange["spin"]["family"], arrange
# The same body with the call taken out: the reading turns over, so the term is the body's and not
# something this fixture wrote. That is the evidence, harder than any assertion about a constant.
assert arrange["stops"]["terminates"] and not arrange["spin"]["terminates"], arrange
assert "may not terminate" not in arrange["stops"]["family"], arrange
assert arrange["body"]["foldable"] and arrange["spin"]["foldable"], arrange
# The cost fact: an operator that states one, one that states nothing, and a stated one whose value
# is the number the silence would have produced. Only the stated bit tells the last two apart, which
# is why the reader returns an answer that can be "not stated".
cost = {}
for line in cost_lines:
    match = re.fullmatch(r"BLOCK_COST (\S+) stated=(\d) value=([\d.]+)", line)
    assert match, line
    cost[match.group(1)] = {"stated": match.group(2) == "1", "value": float(match.group(3))}
assert cost["declared_eight"] == {"stated": True, "value": 8.0}, cost
assert cost["declared_one"] == {"stated": True, "value": 1.0}, cost
assert cost["silent"] == {"stated": False, "value": 1.0}, cost
assert cost["declared_one"]["stated"] != cost["silent"]["stated"], cost
assert not any(traits[what]["mayNotTerminate"] for what in ("body", "second", "effectful", "fallible")), traits
store = int(re.search(r"BLOCK_BODY store blocks=(\d+)", with_body.stdout).group(1))
by_uri = {}
for what, uri in uris.items():
    by_uri.setdefault(uri, []).append(what)
assert store == len(by_uri), (store, {u: w for u, w in by_uri.items() if len(w) > 1})
# And the same body spelled another way -- another function name, another parameter name -- is the
# same block: a name nobody sees cannot name a block. The other hash disagrees here, and it should:
# that one is the cache key, which has to tell two candidates apart, not the name of a computation.
assert uris["renamed"] == uris["body"], (uris["body"], uris["renamed"])
assert traits["renamed"]["portable"] != traits["body"]["portable"], traits["renamed"]
# Two bodies that differ only in which parameter is subtracted from which are two blocks.
assert uris["mirror"] != uris["diff"], (uris["diff"], uris["mirror"])
assert len({uris[what] for what in ("body", "second", "effectful", "fallible", "spin", "diff", "mirror")}) == 7, uris
# Two bodies whose only difference is *inside a region* are two blocks. The same function name, the
# same branch, the same arms, and one string constant in one arm: the arm's statements are reached
# through the value the arm hands the join, so a name read off the outer nodes alone would call them
# one body.
assert uris["hot"] != uris["chill"], (uris["hot"], uris["chill"])
# And the same source parsed twice is one block: a region is entered at its form ports and at its
# exit, in an order the structure fixes, never in the order its nodes happened to be created.
assert uris["hot"] == uris["hot_again"], (uris["hot"], uris["hot_again"])
# Two bodies that call the same function and differ only in which parameter they read after the
# call are two blocks. Hashing the callee must put the caller's signature back: a node of the
# caller read after the call is one of the caller's parameters, not a node of the callee.
assert uris["after_call_left"] != uris["after_call_right"], (
    uris["after_call_left"],
    uris["after_call_right"],
)
# Two bodies whose only difference is *inside a region* are two blocks, down to which state value
# the region reads: the state values are ports of the region, so the walk has to name each one by
# its position in the region it belongs to. A region port hashed by what its node holds makes the
# two bodies one block.
assert uris["loop_state_left"] != uris["loop_state_right"], (
    uris["loop_state_left"],
    uris["loop_state_right"],
)
# One packing of an operator's traits, read by both hashes that name an operator by them: every bit
# a hash can set comes out of one statement of the layout, and an operator the table does not know
# is the marker no packing can produce. A bit dropped from that one statement is a bit both hashes
# lose together, which is what the two copies of it did not do.
bits = [line for line in bits_lines if line.startswith("BLOCK_BITS stated=")]
assert len(bits) == 1, bits_lines
assert bits[0] == "BLOCK_BITS stated=7f unknown=ff", bits[0]

# The entry program, read in the same run: the numbers it had before the bodies were built are the
# numbers it has after, and they are the numbers of a run without the pass at all.
entry = [line for line in body_lines if line.startswith("BLOCK_BODY entry ")]
assert len(entry) == 1, body_lines
assert "took a graph of the body" not in with_body.stdout, entry[0]
entry_numbers = re.search(r"graphs (\d+) -> (\d+) nodes (\d+) -> (\d+)", entry[0])
assert entry_numbers, entry[0]
before_graphs, after_graphs, before_nodes, after_nodes = (
    int(value) for value in entry_numbers.groups()
)
assert before_graphs == after_graphs, entry[0]
# The entry program gained the block's one node and kept every graph: the bodies' graphs are not
# here, and nothing else moved either.
assert before_nodes == plain["nodes"], (entry[0], plain["nodes"])
assert (after_graphs, after_nodes) == (plain["graphs"], plain["nodes"] + 1), entry[0]

# One kernel, two blocks, and the value each body computes: 41 -> 42, 5 -> 15. The program is not in
# the node's attributes and cannot be read off the call's shape: the two calls have the same shape,
# and what tells the kernel which program to run is the operator the call stands for.
values = {}
for line in call_lines:
    match = re.fullmatch(
        r"BLOCK_CALL (\S+) (\S+) argument=(-?\d+) value=(-?\d+)", line
    )
    assert match, line
    assert match.group(2) == uris[match.group(1)], line
    values.setdefault(match.group(1), []).append(int(match.group(4)))
assert values == {"body": [42, 2], "second": [15]}, values

again = stats(BODY_PASS)
# One node and one operator joined the entry program -- the same thing counted twice, so both rise
# by one. The node stands between two nodes the graph already had, so the chain it joins has one
# link more: one node in a chain is one edge more, which is the same count seen the other way. Its
# argument is a value the graph already had, so no value node joined it. Calls, closures, branches
# and the graphs themselves are untouched.
assert again["nodes"] == plain["nodes"] + 1, (plain["nodes"], again["nodes"])
assert again["opers"] == plain["opers"] + 1, (plain["opers"], again["opers"])
assert again["edges"] == plain["edges"] + 1, (plain["edges"], again["edges"])
for field in ("graphs", "direct_calls", "indirect_calls", "closures", "branches", "loops"):
    assert again[field] == plain[field], (field, plain[field], again[field])
assert again["graph_names"] == plain["graph_names"], (plain["graph_names"], again["graph_names"])

document = invoke(SOURCE, BODY_PASS, "std::jgir", "std::nop")
assert document.returncode == 0, document.stderr
# The pass's own lines come before the document: the document is what starts at the first brace.
start = document.stdout.find("{")
assert start >= 0, document.stdout[:400]
end = document.stdout.rfind("}")
written = json.loads(document.stdout[start : end + 1])
assert len(written["graphs"]) == plain["graphs"], (len(written["graphs"]), plain["graphs"])

print(
    f"block_body: body_graphs={bodies['body']['graphs']} body_nodes={bodies['body']['nodes']} "
    f"blocks={len(bodies)} store={store} block_calls={sum(len(v) for v in values.values())} "
    f"entry_nodes_gained={again['nodes'] - plain['nodes']} "
    f"entry_opers_gained={again['opers'] - plain['opers']}"
)
print("Block body: PASS")