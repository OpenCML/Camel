"""Check that a private pullback reuses an eager host observation without moving a fault."""

import argparse
import json
from pathlib import Path
import subprocess


def check(camel, device, case, arguments, mirrors, expected, fault=False):
    fixture = Path(__file__).with_name(case + ".cml")
    cmd = [str(camel), "--devices", device]
    for arg in arguments:
        cmd.extend(("--arg", arg))
    cmd.extend((str(fixture), "std::macro", "tiles::compile", "std::jgir", "std::fvm"))
    run = subprocess.run(cmd, capture_output=True, text=True, timeout=30)
    assert run.returncode == int(fault), (cmd, run.stderr)
    text = run.stdout[run.stdout.index("\n{") + 1:]
    graph, end = json.JSONDecoder().raw_decode(text)
    captures = []
    for body in graph["graphs"]:
        nodes = {n["id"]: n for n in body["nodes"]}
        captures.extend(
            body["name"] for edge in body["edges"]
            if edge["kind"] == "context"
            and nodes[edge["target"]]["kind"] == "BIND"
            and nodes[edge["source"]]["label"] == "tiles:download_block"
        )
    assert len(captures) == mirrors, (case, captures)
    if fault:
        assert "RuntimeDiag::IndexOutOfRange" in run.stderr and "class dimension of softmax_cross_entropy of length 2" in run.stderr, run.stderr
    else:
        assert text[end:].strip().splitlines() == expected, (case, text[end:])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--camel", required=True, type=Path)
    camel = parser.parse_args().camel.resolve()
    for device in ("cpu", "0"):
        check(camel, device, "host_mirror", ("rounds=1", "label=1"), 1, ["[[1.0, 1.2384058]]"])
        check(camel, device, "host_mirror", ("rounds=0", "label=-1"), 1, ["[[1.0, 1.0]]"])
        check(camel, device, "host_mirror", ("rounds=1", "label=-1"), 1, [], fault=True)
        check(camel, device, "host_mirror_fork", ("label=1",), 0, [
            "0.1269280110429727", "[[0.0, -0.23840584]]", "[[0.0, -0.47681168]]",
        ])
        check(camel, device, "host_mirror_write", ("label=1",), 0, [
            "0.1269280110429727", "[[0.0, -0.23840584]]",
        ])
    print("host mirror captures verified")


if __name__ == "__main__":
    main()
