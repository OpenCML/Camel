"""Public pass autoloads Tiles and rewrites without probing CUDA or printing logs."""
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[4]
sys.path.insert(0, str(ROOT / 'test' / 'tools'))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is
# this tree's `out/latest/bin/camel`. One rule, in one place:
# test/tools/camel_arg.py. `ARGV` is this process's arguments without the `--camel` pair.
EXE, ARGV = camel_from_argv(ROOT)

env = dict(os.environ, CUDA_VISIBLE_DEVICES="-1")
for name in ("tiles::compile",):
    # `std::jgir` prints the document and hands the graph on; without `std::nop` the program then
    # runs and its own output follows the JSON, which is what `json.loads` below rejects as
    # "Extra data". The case reads the dump, not the program.
    result = subprocess.run([EXE, "--devices", "cpu", str(Path(__file__).with_name("public_pass.cml")), name, "std::jgir", "std::nop"],
                            cwd=ROOT, env=env, capture_output=True, text=True)
    assert result.returncode == 0, result.stderr
    # A program that writes a placement fact (this one marks its device units `#on(tiles::gpu(0))`) gets the
    # pass's `TILES_` report lines on stdout beside the JSON, the same lines the region case reads.
    # They are dropped here; what is parsed is the graph document.
    report = [line for line in result.stdout.splitlines() if not line.startswith("TILES_")]
    data = json.loads("\n".join(report))
    nodes = [node for graph in data["graphs"] for node in graph["nodes"]]
    # Statements remain on the host's sync chain even when their values also travel by data edges.
    # Only the regions of the tagged functions are outlined: chain, detour (split in two at the
    # `#on(host)` escape), shared_values and constant_axis. One assertion for the three counts, so a
    # re-pinned number is read off one failure rather than guessed back one label at a time.
    labels = ("tiles:exec_block", "tiles:retain_block", "tiles:download_block")
    counts = {label: sum(n.get("label") == label for n in nodes) for label in labels}
    expected = {"tiles:exec_block": 5, "tiles:retain_block": 5, "tiles:download_block": 6}
    assert counts == expected, (counts, expected)
print("Public Tiles pass: module loading and deferred target selection PASS")