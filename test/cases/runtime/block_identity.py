"""A block's identity is its content, and not the place it stands in.

`test::block_body` compiles each body as a program of its own and names the block it makes
`block:<16 hex>`, read off that body's canonical form (`camel/runtime/block_form.h`): the
structure alone, no spelling, no creation order. This case pins the two halves of that
sentence on three bodies the pass already builds, so the reading is the record's own name
and not an argument about it:

  * `hot` and `hot_again` are one body text compiled twice, at two places of the pass's
    list: one name (`same=1`). Two positions, one identity -- a name keyed on a node, an
    address or a creation counter would have answered two;
  * `chill` is `hot` with one constant in one branch arm changed: two names
    (`different=1`). The difference is inside a region, so an identity that walked the
    outer records and not the regions would have called them one block.

The two lines are printed for the plan to pin; the exit code is this case's own verdict,
and it is 1 when either half does not hold -- the case cannot pass by printing a story.
"""
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

EXE, ARGV = camel_from_argv(ROOT)
SOURCE = str(ROOT / "test/cases/linear/loops/captures.cml")

run = subprocess.run(
    [EXE, *ARGV, SOURCE, "test::block_body", "std::nop"],
    cwd=ROOT,
    capture_output=True,
    text=True,
)
if run.returncode != 0:
    tail = (run.stderr or run.stdout).strip().splitlines()
    raise AssertionError(f"rc={run.returncode} {tail[-1][:200] if tail else 'no output'}")

uris = {}
for line in run.stdout.splitlines():
    found = re.match(r"BLOCK_TRAITS (\S+) uri=(\S+) ", line)
    if found:
        uris[found.group(1)] = found.group(2)
absent = [what for what in ("hot", "hot_again", "chill") if what not in uris]
if absent:
    raise AssertionError(f"the pass named no block for: {', '.join(absent)}")

hot, again, other = uris["hot"], uris["hot_again"], uris["chill"]
same = int(hot == again)
different = int(hot != other)
print(f"BLOCK_IDENTITY same_content same={same} first={hot} again={again}")
print(f"BLOCK_IDENTITY different_content different={different} first={hot} other={other}")
held = same == 1 and different == 1
print("block_identity: " + ("PASS" if held else "FAIL"))
sys.exit(0 if held else 1)