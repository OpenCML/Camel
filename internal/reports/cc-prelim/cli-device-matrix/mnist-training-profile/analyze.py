"""Read the scoped Camel counters and Nsight event intervals archived beside this file."""
import csv
import gzip
import json
from collections import Counter
from pathlib import Path

HERE = Path(__file__).resolve().parent


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def intervals_union(intervals):
    merged = []
    for start, end in sorted(intervals):
        if merged and start <= merged[-1][1]:
            merged[-1] = (merged[-1][0], max(merged[-1][1], end))
        else:
            merged.append((start, end))
    return merged


def span(intervals):
    return sum(end - start for start, end in intervals_union(intervals))


def api_group(name):
    if "Synchronize" in name:
        return "explicit_sync"
    if "Memcpy" in name:
        return "copy_api"
    if "Alloc" in name or "Free" in name or "Malloc" in name:
        return "alloc_free"
    if "LaunchKernel" in name:
        return "launch"
    if "Stream" in name or "Event" in name:
        return "stream_event"
    if "Module" in name:
        return "module"
    return "other"


def collect(arm):
    result = {}
    for acquisition in ("control", "traced"):
        before, after = [read_json(HERE / f"{arm}-{acquisition}-{pos}.json")
                         for pos in ("before", "after")]
        old = {row["uri"]: row for row in before["operator_rows"]}
        diffs = {}
        for row in after["operator_rows"]:
            uri = row["uri"]
            previous = old.get(uri, {})
            calls = row["calls"] - previous.get("calls", 0)
            if calls:
                diffs[uri] = dict(device=row["device"], calls=calls,
                                  ns=row["ns"] - previous.get("ns", 0))
        device = {key: value - before["device_work"][key]
                  for key, value in after["device_work"].items()}
        # A completed time:timed encloses the whole loop. The first Python boundary
        # operator completes after the first snapshot. Neither is a training leaf.
        host_leaf = sum(row["ns"] for uri, row in diffs.items()
                        if row["device"] == "cpu" and uri not in ("time:timed", "python:exec"))
        result[acquisition] = dict(device=device, host_leaf_ns=host_leaf,
                                   timer_operator_ns=diffs["time:timed"]["ns"],
                                   operator_deltas=diffs)

    groups = {}
    by_api = {}
    memcpy_bytes = Counter()
    input_correlations = set()
    device_correlations = []
    with gzip.open(HERE / f"{arm}.csv.gz", "rt", encoding="utf-8") as stream:
        for row in csv.DictReader(stream):
            track, name = row["track"], row["name"]
            interval = int(row["start_ns"]), int(row["end_ns"])
            group = api_group(name) if track == "api" else track
            groups.setdefault(group, []).append(interval)
            correlation = int(row["correlation_id"])
            if track == "api":
                input_correlations.add(correlation)
                by_api.setdefault(name, []).append(interval)
            else:
                device_correlations.append(correlation)
            if track == "copy":
                memcpy_bytes[name] += int(row["bytes"])
    assert all(c in input_correlations for c in device_correlations)
    api_intervals = [pair for vals in by_api.values() for pair in vals]
    # All CUDA API records in this acquisition belong to the NVTX thread, are
    # wholly inside its range, and do not nest (validated when extracting).
    assert sum(e - s for s, e in api_intervals) == span(api_intervals)
    gpu_work = groups["kernel"] + groups["copy"]
    result["trace_summary"] = {
        "event_groups": {g: {"calls": len(v), "union_ns": span(v)} for g, v in groups.items()},
        "cuda_api_by_name": {g: {"calls": len(v), "union_ns": span(v)} for g, v in by_api.items()},
        "all_cuda_api_ns": span(api_intervals),
        "memcpy_bytes": dict(memcpy_bytes),
        "device_busy_ns": span(gpu_work),
        "kernel_copy_overlap_ns": span(groups["kernel"]) + span(groups["copy"]) - span(gpu_work),
        "device_busy_during_explicit_sync_ns":
            span(gpu_work) + span(groups["explicit_sync"]) - span(gpu_work + groups["explicit_sync"])
    }
    return result


if __name__ == "__main__":
    print(json.dumps({arm: collect(arm) for arm in ("native", "lang")}, indent=2))
