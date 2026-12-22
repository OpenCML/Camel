#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""S5 acceptance readings for the manifest-linked closed programs.

This is a reading tool, not a gate: it does not run std::fvm beside the generated
program, it does not change a source file, and it is not named by a plan in this
tree. It answers the four S5 acceptance readings, from one Release
install:

  a. link maps for every program of `test/tools/cppexec/expect.txt`: the
     `CAMEL_LINK` manifest against the archives and archive members on the
     linker's map; programs that never reach a link line are listed with the
     reason. It also lists every program whose map names an object of
     `libcamel-compiler.a`, and the std members of a program with no module.
  b. one report per module: the programs that link it, the bridged operator
     URIs (the nodes, by operator) that made it direct, the modules whose
     `LINK_MODULES` closure pulled it in, the `camel-std` members it brings
     (source directory and object size), the kernel builtin-operator members
     its programs pull, and its own archive members. `open=0` is written by the
     translator without reading any input, so it is reported as the constant it
     is, not as a reading about openness; no program here is open.
  c. current-tree proxy readings: per-program `-O2` compile time, the line
     closure of `camel/rt.h`, executable sizes, the top 20 kernel objects in
     the maps, and wall times for three programs (recursion, loop, format)
     beside the full-libcamel host (`camel <program> std::fvm`). The build host
     is not a quiet measurement machine, so these are proxy readings, and no
     pre-S5 standalone build is available on it; the design's before/after
     comparison is therefore stated as a gap, not manufactured.
  d. an unchanged-gauge probe: the form-a compile line of
     `scripts/load-readings.mjs` does not link the archives a `CAMEL_LINK`
     manifest names. The script attempts that exact compile on `empty.cml` and
     records the linker's answer; it does not edit or replace the gauge. The
     S5(a) baseline cannot be read until the gauge is changed by its owner.

Usage (normally through a temporary, uncommitted plan on the build host):
    python3 test/tools/cppexec/s5_readings.py --camel out/latest/bin/camel \
        --json test/results/s5-readings/readings.json
"""

import argparse
import concurrent.futures
import json
import os
import platform
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import run as cppexec  # noqa: E402  (the cppexec harness, same directory)

EXPECT = os.path.join(ROOT, "test", "tools", "cppexec", "expect.txt")
LOAD_GAUGE = os.path.join(ROOT, "scripts", "load-readings.mjs")
LOAD_BASELINE = os.path.join(ROOT, "test", "selection", "load-baseline.json")
EMPTY_PROGRAM = "test/cases/runtime/load/empty.cml"
RUNTIME_PROGRAMS = [
    ("recursion", "test/cases/linear/load/fib.cml"),
    ("loop", "test/cases/consistency/new_values/peek_loop.cml"),
    ("format", "test/cases/trans/cpp/format_array.cml"),
]
GAUGE_PROGRAMS = [
    ("empty", EMPTY_PROGRAM),
    ("import_math", "test/cases/modules/load/import_math.cml"),
    ("import_nn", "test/cases/modules/load/import_nn.cml"),
    ("fib", "test/cases/linear/load/fib.cml"),
]
TIMING_WARMUPS = 3
TIMING_SAMPLES = 21
OPEN_RE = re.compile(
    r'const\s+camel::standalone::bridge::Operator\s+\w+\s*\{\s*("(?:[^"\\]|\\.)*")\s*\}\s*;'
)


def read_json(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except Exception:
        return None


def write_json(path, value):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(value, f, indent=2, ensure_ascii=False, sort_keys=True)
        f.write("\n")


def median(values):
    return statistics.median(values) if values else None


def quartiles(values):
    """Median and IQR of the samples, the reading's own shape (21 runs)."""
    if not values:
        return {"n": 0, "median": None, "iqr": None, "min": None, "max": None}
    s = sorted(values)
    n = len(s)
    mid = n // 2
    lower = s[:mid]
    upper = s[mid + 1:] if n % 2 else s[mid:]
    iqr = (median(upper) - median(lower)) if lower and upper else 0.0
    return {
        "n": n,
        "median": median(s),
        "iqr": iqr,
        "min": s[0],
        "max": s[-1],
    }


def slack_percent(value):
    if value is None:
        return None
    m = median(value)
    q = quartiles(value)["iqr"]
    return None if not m else round(max(q / m, 0.03) * 100.0, 2)


def archive_library_name(basename):
    """`libcamel-kernel.a` -> `camel-kernel`, the spelling a CAMEL_LINK manifest uses."""
    if basename == "libcamel-kernel.a":
        return "camel-kernel"
    if basename == "libcamel-std.a":
        return "camel-std"
    if basename == "libcamel-compiler.a":
        return "camel-compiler"
    if basename == "libfmt.a":
        return "fmt"
    match = re.match(r"libcamel-module-(.+)\.a$", basename)
    if match:
        return "camel-module-" + match.group(1)
    return None


def is_camel_library(name):
    return name == "camel-kernel" or name == "camel-std" or name == "camel-compiler" or \
        name == "fmt" or name.startswith("camel-module-")


def parse_map(map_text):
    """What the linker map names: LOAD inputs, Camel archive members and direct objects."""
    loads = []
    for line in map_text.splitlines():
        match = re.match(r"^\s*LOAD\s+(.+?)\s*$", line)
        if match:
            loads.append(match.group(1).strip())
    direct_objects = []
    load_libraries = []
    for path in loads:
        base = os.path.basename(path)
        if base.endswith(".o") and path not in direct_objects:
            direct_objects.append(path)
        library = archive_library_name(base)
        if library and library not in load_libraries:
            load_libraries.append(library)

    members = {}
    for match in re.finditer(r"([A-Za-z0-9_.+\-/]+\.a)\(([^)]+)\)", map_text):
        archive = os.path.basename(match.group(1))
        member = match.group(2)
        if not archive_library_name(archive):
            continue
        members.setdefault(archive, [])
        if member not in members[archive]:
            members[archive].append(member)

    actual_libraries = set(load_libraries)
    for archive in members:
        library = archive_library_name(archive)
        if library:
            actual_libraries.add(library)
    return {
        "loads": loads,
        "direct_objects": direct_objects,
        "load_libraries_in_order": load_libraries,
        "actual_libraries": sorted(actual_libraries),
        "members": {archive: sorted(members[archive]) for archive in sorted(members)},
        "compiler_loaded": "camel-compiler" in actual_libraries,
    }


def load_module_links(install_root):
    path = os.path.join(install_root, "libs", "camel-module-links.txt")
    links = {}
    try:
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if not line or line.startswith("#"):
                    continue
                words = line.split()
                if len(words) >= 2:
                    links.setdefault(words[0], []).append(words[1])
    except OSError:
        return {}, path
    for name in links:
        links[name] = sorted(set(links[name]))
    return links, path


def closure_of(module, links):
    seen = set()
    pending = [module]
    while pending:
        current = pending.pop()
        if current in seen:
            continue
        seen.add(current)
        pending.extend(links.get(current, []))
    return seen


def owner_of_uri(uri):
    if ":" not in uri:
        return None
    protocol = uri.split(":", 1)[0]
    return "random" if protocol == "rand" else protocol


def operator_uris(source):
    uris = []
    for match in OPEN_RE.finditer(source):
        try:
            uri = json.loads(match.group(1))
        except Exception:
            uri = match.group(1).strip('"')
        if uri not in uris:
            uris.append(uri)
    return uris


def find_build_dir(install_root):
    """Where the build's compile_commands.json records each archive member's source."""
    real_install = os.path.realpath(install_root)
    candidates = [
        os.path.join(ROOT, "build"),
        os.path.join(os.path.dirname(os.path.dirname(real_install)), "build"),
    ]
    for candidate in candidates:
        if os.path.isfile(os.path.join(candidate, "compile_commands.json")):
            return candidate
    return candidates[0] if os.path.isdir(candidates[0]) else None


def repo_relative_dir(path):
    """A compile-command source directory as the tree spells it (`src/...`).

    The host's compile_commands.json names the slot's own source copy, which is not
    this checkout's path; the `/src/` marker is the stable part, as in the S4 tool.
    """
    norm = path.replace("\\", "/")
    for marker in ("/src/kernel/", "/src/stdlib/std/", "/src/compile/", "/src/std/"):
        at = norm.find(marker)
        if at >= 0:
            return norm[at + 1:]
    if norm.startswith("src/"):
        return norm
    if os.path.isabs(norm):
        return os.path.relpath(norm, ROOT).replace("\\", "/")
    return norm


def object_dirs_from_build(build_dir):
    """member basename -> source directories, from the build's own compile commands."""
    mapping = {}
    if not build_dir:
        return mapping
    compile_commands = read_json(os.path.join(build_dir, "compile_commands.json")) or []
    for entry in compile_commands:
        if not isinstance(entry, dict):
            continue
        file_name = str(entry.get("file", "")).replace("\\", "/")
        output = str(entry.get("output", "")).replace("\\", "/")
        member = os.path.basename(output) if output else os.path.basename(file_name) + ".o"
        source_dir = repo_relative_dir(os.path.dirname(file_name))
        mapping.setdefault(member, [])
        if source_dir and source_dir not in mapping[member]:
            mapping[member].append(source_dir)
    return mapping


def fallback_object_dirs():
    mapping = {}
    for prefix in ("src/stdlib/std", "src/kernel"):
        base = os.path.join(ROOT, *prefix.split("/"))
        if not os.path.isdir(base):
            continue
        for root, _dirs, files in os.walk(base):
            for name in files:
                if not name.endswith((".cpp", ".cc", ".cxx")):
                    continue
                member = name + ".o"
                rel = os.path.relpath(root, ROOT).replace("\\", "/")
                mapping.setdefault(member, [])
                if rel not in mapping[member]:
                    mapping[member].append(rel)
    return mapping


def archive_sizes(archive):
    sizes = {}
    ar = shutil.which("ar") or shutil.which("llvm-ar")
    if not ar or not os.path.exists(archive):
        return sizes
    try:
        result = subprocess.run(
            [ar, "tv", archive], capture_output=True, text=True, timeout=120, cwd=ROOT
        )
    except Exception:
        return sizes
    for line in result.stdout.splitlines():
        fields = line.strip().split()
        if len(fields) < 7:
            continue
        try:
            size = int(fields[2])
        except ValueError:
            continue
        name = fields[-1]
        sizes[name] = size
    return sizes


def member_dirs(member, mapping, default):
    dirs = mapping.get(member) or mapping.get(os.path.basename(member)) or []
    if not dirs:
        return [default]
    return dirs


def is_builtin_operator(dirs):
    return any(d == "src/kernel/builtin/operators" or d.startswith("src/kernel/builtin/operators/")
               for d in dirs)


def classify_translation_failure(code, text):
    if "TranslationRefused" in text or "refused the graph" in text:
        match = re.search(r"refused the graph: (.*)", text)
        detail = (match.group(1) if match else text.strip().splitlines()[-1] if text.strip() else "").strip()
        return "refused", detail
    if re.search(r"(Semantic|Syntax|Lexical|Parse)Diag::|requires a 'main'", text) or \
            ("camel: " in text and "error" in text and "Internal" not in text):
        return "not a program", (text.strip().splitlines() or [""])[0][:240]
    return "pass failed", (text.strip().splitlines() or ["exit %s" % code])[-1][:240]


def build_one(job):
    """Translate one entry, compile it with `-Wl,-Map`, and return its record.

    The record keeps the manifest and the map's own inputs. Build failures keep
    the first compiler error; translation failures keep the harness's category.
    """
    camel, compiler, msvc, env, workdir, program, entry_args = job
    rel = os.path.relpath(program, ROOT).replace("\\", "/")
    identity = rel + "".join(" " + a for a in entry_args)
    rec = {
        "program": identity,
        "path": rel,
        "args": list(entry_args),
        "outcome": "unknown",
    }
    started = time.monotonic()
    code, out, err, _ = cppexec.run([camel, rel, "std::cpp", "std::nop"], 180, env)
    rec["translate_seconds"] = round(time.monotonic() - started, 3)
    text = out + "\n" + err
    if code != 0 or "#include" not in out:
        rec["outcome"], rec["detail"] = classify_translation_failure(code, text)
        return rec

    stem = cppexec.artifact_stem(identity)
    source = os.path.join(workdir, stem + ".cpp")
    target = os.path.join(workdir, stem + cppexec.EXE)
    map_path = target + ".map"
    with open(source, "w", encoding="utf-8", newline="\n") as f:
        f.write(out)
    manifest = cppexec.link_manifest(out)
    uris = operator_uris(out)
    rec["manifest"] = manifest
    rec["bridged_operator_uris"] = uris
    rec["bridge_header"] = "camel/standalone/bridge.h" in out
    rec["generated_bytes"] = len(out.encode("utf-8"))
    if manifest is None:
        rec["outcome"] = "pass failed"
        rec["detail"] = "the program has no CAMEL_LINK manifest"
        return rec
    if manifest.get("open"):
        # No open program is expected here; keep the translator's value as a reading.
        rec["outcome"] = "open manifest"
        rec["detail"] = "the manifest says open=1"
        return rec

    command = cppexec.build_command(compiler, msvc, source, target, env["CAMEL_HOME"], manifest=manifest)
    try:
        where = command.index("-o")
        command = command[:where] + ["-Wl,-Map=" + map_path] + command[where:]
    except ValueError:
        command = command + ["-Wl,-Map=" + map_path]
    compile_started = time.monotonic()
    bcode, bout, berr, _ = cppexec.run(command, 600, env, cwd=workdir)
    rec["compile_seconds"] = round(time.monotonic() - compile_started, 3)
    rec["binary_path"] = target
    if bcode != 0:
        errors = [line for line in (bout + berr).splitlines() if "error" in line]
        rec["outcome"] = "does not build"
        rec["detail"] = (errors[0] if errors else (bout + berr).strip()[-300:])[:400]
        return rec
    rec["outcome"] = "built"
    if not os.path.exists(target):
        rec["outcome"] = "no executable"
        rec["detail"] = "the compiler exited 0 but wrote no target"
        return rec
    rec["binary_bytes"] = os.path.getsize(target)
    if not os.path.exists(map_path):
        rec["map_error"] = "no link map was written"
        return rec
    try:
        with open(map_path, encoding="utf-8", errors="replace") as f:
            map_text = f.read()
    except OSError as error:
        rec["map_error"] = str(error)
        return rec
    rec["map"] = parse_map(map_text)
    return rec


def map_comparison(rec, links):
    """The manifest against the map, and the module closure against the manifest."""
    manifest = rec.get("manifest") or {}
    map_info = rec.get("map")
    if not map_info:
        return None
    manifest_libraries = list(manifest.get("libraries") or [])
    manifest_modules = list(manifest.get("modules") or [])
    actual_libraries = set(map_info["actual_libraries"])
    expected_libraries = set(manifest_libraries)
    actual_modules = sorted(
        name[len("camel-module-"):] for name in actual_libraries if name.startswith("camel-module-")
    )
    missing = sorted(expected_libraries - actual_libraries)
    extra = sorted(actual_libraries - expected_libraries)
    order_ok = map_info["load_libraries_in_order"] == manifest_libraries
    direct_modules = sorted({owner_of_uri(uri) for uri in rec.get("bridged_operator_uris", [])
                             if owner_of_uri(uri)})
    closed = set()
    for module in direct_modules:
        closed |= closure_of(module, links)
    expected_modules = sorted(closed) if direct_modules else []
    module_closure_matches = sorted(manifest_modules) == expected_modules
    module_archives_match = sorted(manifest_modules) == sorted(actual_modules)
    return {
        "manifest_libraries": manifest_libraries,
        "manifest_modules": manifest_modules,
        "actual_libraries": sorted(actual_libraries),
        "actual_modules": actual_modules,
        "load_libraries_in_order": map_info["load_libraries_in_order"],
        "missing_libraries": missing,
        "extra_libraries": extra,
        "order_matches": order_ok,
        "direct_modules": direct_modules,
        "closure_modules": expected_modules,
        "module_closure_matches": module_closure_matches,
        "module_archives_match": module_archives_match,
        "compiler_loaded": map_info["compiler_loaded"],
        "compiler_members": map_info["members"].get("libcamel-compiler.a", []),
    }


def rt_header_closure(compiler, header, workdir):
    """The compiler's `-H` closure of one header, counted in headers and lines."""
    source = os.path.join(workdir, "closure-" + header.replace("/", "-") + ".cpp")
    with open(source, "w", encoding="utf-8", newline="\n") as f:
        f.write('#include "%s"\n' % header)
    flags = []
    for directory in cppexec.cpp_include_dirs():
        flags += ["-I", directory]
    command = [compiler, "-std=c++20", "-w", "-H", "-fsyntax-only"] + flags + [source]
    result = subprocess.run(command, capture_output=True, text=True, cwd=ROOT, timeout=180)
    paths = []
    for line in result.stderr.splitlines():
        match = re.match(r"^\.+\s+(.+)$", line)
        if not match:
            continue
        path = match.group(1).strip()
        if not os.path.isabs(path):
            path = os.path.abspath(os.path.join(ROOT, path))
        if path not in paths:
            paths.append(path)
    include_roots = [os.path.realpath(d) for d in cppexec.cpp_include_dirs()]
    camel_headers = []
    for path in paths:
        real = os.path.realpath(path)
        if any(real == root or real.startswith(root + os.sep) for root in include_roots):
            camel_headers.append(path)

    def line_count(path):
        try:
            with open(path, encoding="utf-8", errors="replace") as f:
                return sum(1 for _ in f)
        except OSError:
            return 0

    all_lines = sum(line_count(path) for path in paths)
    camel_lines = sum(line_count(path) for path in camel_headers)
    record = {
        "header": header,
        "compiler": compiler,
        "command": command,
        "exit": result.returncode,
        "all_headers": len(paths),
        "all_lines": all_lines,
        "camel_headers": len(camel_headers),
        "camel_lines": camel_lines,
        "camel_header_paths": [
            os.path.relpath(path, ROOT).replace("\\", "/") for path in camel_headers
        ],
        "stderr_excerpt": result.stderr[-400:] if result.returncode else "",
    }
    return record


def command_wall(command, env, timeout):
    """(seconds, exit, stdout, stderr) for one wall-clock reading; no console output."""
    started = time.perf_counter()
    try:
        result = subprocess.run(
            command, capture_output=True, timeout=timeout, env=env, cwd=ROOT
        )
        elapsed = time.perf_counter() - started
        return elapsed, result.returncode, result.stdout.decode("utf-8", "replace"), \
            result.stderr.decode("utf-8", "replace")
    except subprocess.TimeoutExpired:
        return time.perf_counter() - started, None, "", "timed out"
    except OSError as error:
        return time.perf_counter() - started, None, "", str(error)


def runtime_reading(camel, env, program_rel, target):
    """Wall times of the generated program and the full-libcamel host, same window."""
    generated = []
    host = []
    generated_output = host_output = None
    generated_exit = host_exit = None
    for kind, command, bucket in (
        ("generated", [target], generated),
        ("host", [camel, program_rel, "std::fvm"], host),
    ):
        for _ in range(TIMING_WARMUPS):
            command_wall(command, env, 300)
        for _ in range(TIMING_SAMPLES):
            seconds, code, out, err = command_wall(command, env, 300)
            bucket.append(round(seconds * 1000.0, 3))
            if kind == "generated":
                generated_output, generated_exit = out, code
            else:
                host_output, host_exit = out, code
    record = {
        "program": program_rel,
        "warmups": TIMING_WARMUPS,
        "samples": TIMING_SAMPLES,
        "generated_ms": quartiles(generated),
        "host_ms": quartiles(host),
        "generated_exit": generated_exit,
        "host_exit": host_exit,
        "stdout_equal": generated_output == host_output,
    }
    if generated and host and median(host):
        record["generated_over_host"] = round(median(generated) / median(host), 4)
    return record


def git_state():
    try:
        head = subprocess.run(
            ["git", "-C", ROOT, "rev-parse", "HEAD"], capture_output=True, text=True, timeout=30
        ).stdout.strip()
        porcelain = subprocess.run(
            ["git", "-C", ROOT, "status", "--porcelain"], capture_output=True, text=True, timeout=30
        ).stdout.strip().splitlines()
        return {"head": head, "dirty": bool(porcelain), "porcelain": porcelain[:20]}
    except Exception as error:
        return {"error": str(error)}


def loadavg():
    try:
        return list(os.getloadavg())
    except Exception:
        return None


def cpu_model():
    try:
        with open("/proc/cpuinfo", encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.lower().startswith("model name"):
                    return line.split(":", 1)[1].strip()
    except OSError:
        pass
    return platform.processor() or "unknown"


def host_reading():
    return {
        "hostname": platform.node(),
        "platform": platform.platform(),
        "system": platform.system(),
        "release": platform.release(),
        "machine": platform.machine(),
        "cpu": cpu_model(),
        "logical_cores": os.cpu_count(),
        "loadavg": loadavg(),
    }


def full_host_sizes(install_root, camel):
    libs = os.path.join(install_root, "libs")
    files = {}
    if os.path.isdir(libs):
        for name in sorted(os.listdir(libs)):
            path = os.path.join(libs, name)
            if os.path.isfile(path) and (
                name.startswith("libcamel") or name.startswith("libfmt") or name.startswith("libstdc++")
            ):
                files[name] = os.path.getsize(path)
    result = {"camel_bytes": os.path.getsize(camel) if os.path.exists(camel) else None, "libs": files}
    camel_cpp = os.path.join(os.path.dirname(camel), "camel-cpp" + cppexec.EXE)
    if os.path.exists(camel_cpp):
        result["camel_cpp_bytes"] = os.path.getsize(camel_cpp)
    return result


def gauge_probe(camel, compiler, msvc, env, workdir, install_root):
    """The load gauge's form-a build line on its four programs, unchanged, as a probe.

    `scripts/load-readings.mjs` decides "bridged" by a source string and builds a
    non-bridged program with no Camel archive on the link line; a bridged source
    gets the install's shared `-lcamel`. This reproduces that form-a compile line
    for the gauge's own programs; it does not invoke the gauge.
    """
    result = {
        "gauge": os.path.relpath(LOAD_GAUGE, ROOT).replace("\\", "/"),
        "gauge_form_a_build": "camel <program> std::cpp std::nop, then CXX -std=c++20 -O2 "
                              "-ffp-contract=off -I<install>/include <source> -o <exe>; for a "
                              "bridged source only, a shared -lcamel is added (gauge lines 455-470)",
        "note": "the gauge is the meta-layer's and is not changed or replaced here",
        "programs": {},
    }
    if not os.path.exists(LOAD_GAUGE):
        result["error"] = "scripts/load-readings.mjs is missing"
        return result
    if not os.path.exists(LOAD_BASELINE):
        result["baseline_error"] = "no load-baseline.json"
    else:
        baseline = read_json(LOAD_BASELINE) or {}
        result["baseline"] = {
            "file": os.path.relpath(LOAD_BASELINE, ROOT).replace("\\", "/"),
            "hostname": baseline.get("hostname"),
            "revision": baseline.get("revision"),
            "forms": (baseline.get("target") or {}).get("forms"),
            "createdAt": baseline.get("startedAt"),
            "note": "S9 baseline on its own workstation and revision, not a measurement of this tree",
        }
    include_root = os.path.join(install_root, "include")
    for name, rel in GAUGE_PROGRAMS:
        rec = {"program": rel}
        result["programs"][name] = rec
        program = os.path.join(ROOT, *rel.split("/"))
        if not os.path.exists(program):
            rec["error"] = "the gauge's program is missing"
            continue
        code, out, err, _ = cppexec.run([camel, rel, "std::cpp", "std::nop"], 180, env)
        if code != 0 or "#include" not in out:
            rec["translation"] = {"exit": code, "detail": (out + err)[-400:]}
            continue
        stem = cppexec.artifact_stem("gauge-" + name)
        source = os.path.join(workdir, stem + ".cpp")
        target = os.path.join(workdir, stem + cppexec.EXE)
        with open(source, "w", encoding="utf-8", newline="\n") as f:
            f.write(out)
        rec["manifest"] = cppexec.link_manifest(out)
        rec["bridged"] = "camel/standalone/bridge.h" in out
        command = [
            compiler, "-std=c++20", "-O2", "-ffp-contract=off",
            "-I" + include_root, source, "-o", target,
        ]
        if rec["bridged"]:
            command += ["-L" + os.path.join(install_root, "libs"), "-lcamel",
                        "-Wl,-rpath," + os.path.join(install_root, "libs")]
        rec["compile_command"] = command
        bcode, bout, berr, _ = cppexec.run(command, 300, env, cwd=workdir)
        rec["compile_exit"] = bcode
        rec["can_build_form_a_unchanged"] = bcode == 0
        text = (bout + "\n" + berr).strip()
        errors = [line for line in text.splitlines() if "undefined reference" in line or "error" in line]
        rec["link_error_excerpt"] = errors[:3] or text.splitlines()[:3]
    empty = result["programs"].get("empty") or {}
    result["program"] = EMPTY_PROGRAM
    for key in ("manifest", "compile_command", "compile_exit", "can_build_form_a_unchanged",
                "link_error_excerpt"):
        if key in empty:
            result[key] = empty[key]
    result["all_build_form_a_unchanged"] = all(
        rec.get("can_build_form_a_unchanged") for rec in result["programs"].values()
    ) and bool(result["programs"])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("--camel", required=True, help="the Release install's camel executable")
    parser.add_argument("--json", default="test/results/s5-readings/readings.json")
    parser.add_argument("--jobs", type=int, default=8)
    parser.add_argument("--expect", default=EXPECT)
    args = parser.parse_args()

    camel = os.path.abspath(args.camel)
    if not os.path.exists(camel):
        print("ERROR camel executable not found: %s" % camel)
        return 2
    install_root = os.path.dirname(os.path.dirname(camel))
    env = dict(os.environ)
    env["CAMEL_HOME"] = install_root
    compiler, msvc = cppexec.find_compiler()
    if not compiler:
        print("ERROR no C++ compiler found")
        return 2
    out_path = args.json if os.path.isabs(args.json) else os.path.join(ROOT, args.json)
    workdir = tempfile.mkdtemp(prefix="camel-s5-readings-")
    started = time.time()
    build_info = read_json(os.path.join(install_root, "build-info.json"))
    load_before = loadavg()
    load_links, links_path = load_module_links(install_root)
    build_dir = find_build_dir(install_root)
    object_dirs = object_dirs_from_build(build_dir)
    if not object_dirs:
        object_dirs = fallback_object_dirs()
    libs = os.path.join(install_root, "libs")
    std_sizes = archive_sizes(os.path.join(libs, "libcamel-std.a"))
    kernel_sizes = archive_sizes(os.path.join(libs, "libcamel-kernel.a"))
    library_sizes = {}
    for name in ("libcamel-kernel.a", "libcamel-std.a", "libcamel-compiler.a", "libfmt.a"):
        path = os.path.join(libs, name)
        if os.path.isfile(path):
            library_sizes[name] = os.path.getsize(path)

    entries = cppexec.expand(cppexec.read_expect(args.expect))
    print("S5 readings: entries=%d programs (from %s)" % (len(entries), os.path.relpath(args.expect, ROOT)))
    jobs = [
        (camel, compiler, msvc, env, workdir, program, entry_args)
        for program, entry_args in entries
    ]
    records = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, args.jobs)) as pool:
        for rec in pool.map(build_one, jobs):
            records.append(rec)
            print("  %-10s %s" % (rec["outcome"], rec["program"]))
    records.sort(key=lambda r: (r["program"], r["path"]))

    # The manifest against the map, and the aggregate facts every later section uses.
    for rec in records:
        if rec.get("map") is not None:
            rec["comparison"] = map_comparison(rec, load_links)
        else:
            rec["comparison"] = None

    outcomes = {}
    for rec in records:
        outcomes[rec["outcome"]] = outcomes.get(rec["outcome"], 0) + 1

    def names(where):
        return [rec["program"] for rec in records if rec["outcome"] == where]

    no_map = [rec for rec in records if rec.get("map") is None]
    map_problems = []
    for rec in records:
        comparison = rec.get("comparison")
        if not comparison:
            continue
        problems = []
        if comparison["missing_libraries"]:
            problems.append("manifest libraries not in map: " + ",".join(comparison["missing_libraries"]))
        if comparison["extra_libraries"]:
            problems.append("map libraries not in manifest: " + ",".join(comparison["extra_libraries"]))
        if not comparison["order_matches"]:
            problems.append("link order differs: manifest=%s map=%s" % (
                ",".join(comparison["manifest_libraries"]),
                ",".join(comparison["load_libraries_in_order"])))
        if not comparison["module_closure_matches"]:
            problems.append("manifest modules %s != closure of direct modules %s" % (
                ",".join(comparison["manifest_modules"]), ",".join(comparison["closure_modules"])))
        if not comparison["module_archives_match"]:
            problems.append("manifest modules %s != map module archives %s" % (
                ",".join(comparison["manifest_modules"]), ",".join(comparison["actual_modules"])))
        if comparison["compiler_loaded"] or comparison["compiler_members"]:
            problems.append("compiler archive/objects loaded")
        if problems:
            map_problems.append({"program": rec["program"], "problems": problems})

    # A program with no module must take no std member; record every member it does take.
    no_module = [rec for rec in records if rec.get("map") and
                 not (rec.get("comparison") or {}).get("manifest_modules")]
    no_module_with_std = []
    for rec in no_module:
        std_members = rec["map"]["members"].get("libcamel-std.a", [])
        if std_members:
            no_module_with_std.append({"program": rec["program"], "std_members": std_members})

    # Aggregate modules, std objects and kernel objects from the maps that exist.
    module_report = {}
    std_member_aggregate = {}
    kernel_aggregate = {}
    builtin_aggregate = {}
    all_programs_by_module = {}
    for rec in records:
        if not rec.get("map"):
            continue
        map_info = rec["map"]
        comparison = rec.get("comparison") or {}
        actual_modules = comparison.get("actual_modules") or []
        for library in ("libcamel-std.a", "libcamel-kernel.a"):
            for member in map_info["members"].get(library, []):
                bucket = std_member_aggregate if library == "libcamel-std.a" else kernel_aggregate
                aggregate = bucket.setdefault(member, {
                    "member": member,
                    "dirs": member_dirs(member, object_dirs, "unknown"),
                    "size": (std_sizes if library == "libcamel-std.a" else kernel_sizes).get(member),
                    "programs": [],
                })
                aggregate["programs"].append(rec["program"])
                if is_builtin_operator(aggregate["dirs"]):
                    builtin_aggregate.setdefault(member, {
                        "member": member,
                        "dirs": aggregate["dirs"],
                        "size": aggregate["size"],
                        "programs": [],
                    })["programs"].append(rec["program"])
        for module in actual_modules:
            report = module_report.setdefault(module, {
                "module": module,
                "programs": [],
                "direct_uris": {},
                "via_direct_modules": {},
                "via_paths": {},
                "std_members": {},
                "builtin_operator_members": {},
                "module_members": {},
                "module_archive_size": (lambda p: os.path.getsize(p) if os.path.exists(p) else None)(
                    os.path.join(libs, "libcamel-module-%s.a" % module)
                ),
            })
            report["programs"].append(rec["program"])
            all_programs_by_module.setdefault(module, set()).add(rec["program"])
            for uri in rec.get("bridged_operator_uris", []):
                if owner_of_uri(uri) == module:
                    report["direct_uris"][uri] = report["direct_uris"].get(uri, 0) + 1
            for direct in comparison.get("direct_modules", []):
                if direct == module:
                    continue
                if module in closure_of(direct, load_links):
                    report["via_direct_modules"][direct] = report["via_direct_modules"].get(direct, 0) + 1
                    path = [direct]
                    current = direct
                    for _ in range(16):
                        if module in closure_of(current, load_links) and current != module:
                            nexts = [n for n in load_links.get(current, [])
                                     if module in closure_of(n, load_links)]
                            if not nexts:
                                break
                            current = nexts[0]
                            if current in path:
                                break
                            path.append(current)
                        else:
                            break
                    report["via_paths"][" -> ".join(path)] = report["via_paths"].get(" -> ".join(path), 0) + 1
            for member in map_info["members"].get("libcamel-std.a", []):
                aggregate = report["std_members"].setdefault(member, {
                    "member": member,
                    "dirs": member_dirs(member, object_dirs, "unknown"),
                    "size": std_sizes.get(member),
                    "programs": [],
                })
                aggregate["programs"].append(rec["program"])
            for member in map_info["members"].get("libcamel-kernel.a", []):
                dirs = member_dirs(member, object_dirs, "unknown")
                if not is_builtin_operator(dirs):
                    continue
                aggregate = report["builtin_operator_members"].setdefault(member, {
                    "member": member,
                    "dirs": dirs,
                    "size": kernel_sizes.get(member),
                    "programs": [],
                })
                aggregate["programs"].append(rec["program"])
            archive = "libcamel-module-%s.a" % module
            for member in map_info["members"].get(archive, []):
                report["module_members"][member] = report["module_members"].get(member, 0) + 1

    def compact_programs(items):
        return sorted(items)

    for report in module_report.values():
        for aggregate in list(report["std_members"].values()) + \
                list(report["builtin_operator_members"].values()):
            aggregate["programs"] = compact_programs(aggregate["programs"])
        report["programs"] = compact_programs(set(report["programs"]))
    for aggregate in std_member_aggregate.values():
        aggregate["programs"] = compact_programs(set(aggregate["programs"]))
    for aggregate in kernel_aggregate.values():
        aggregate["programs"] = compact_programs(set(aggregate["programs"]))
    for aggregate in builtin_aggregate.values():
        aggregate["programs"] = compact_programs(set(aggregate["programs"]))

    module_unknown = sorted(
        {uri for rec in records for uri in rec.get("bridged_operator_uris", [])
         if owner_of_uri(uri) and owner_of_uri(uri) not in module_report}
    )

    kernel_top20 = sorted(
        kernel_aggregate.values(),
        key=lambda item: (-(item["size"] or 0), item["member"]),
    )[:20]

    compile_attempts = [rec["compile_seconds"] for rec in records if rec.get("compile_seconds") is not None]
    built_records = [rec for rec in records if rec["outcome"] == "built" and rec.get("map")]
    compile_values = [rec["compile_seconds"] for rec in built_records if rec.get("compile_seconds") is not None]
    binary_values = [rec["binary_bytes"] for rec in built_records]
    compile_reading = {
        "programs_with_compile": len(compile_values),
        "compile_attempts": len(compile_attempts),
        "total_compile_seconds": round(sum(compile_values), 3) if compile_values else 0,
        "median_seconds": round(median(compile_values), 3) if compile_values else None,
        "min_seconds": round(min(compile_values), 3) if compile_values else None,
        "max_seconds": round(max(compile_values), 3) if compile_values else None,
        "flags": "-std=c++20 -O2 -ffp-contract=off -w, cppexec.build_command plus -Wl,-Map for the reading; "
                 "statistics are over the programs that built",
        "note": "wall time per compile at --jobs %d; the build host is shared, so this is a proxy, "
                "not the design's before/after reading" % args.jobs,
    }
    binary_reading = {
        "built_programs": len(binary_values),
        "median_bytes": int(median(binary_values)) if binary_values else None,
        "min_bytes": int(min(binary_values)) if binary_values else None,
        "max_bytes": int(max(binary_values)) if binary_values else None,
        "largest": [
            {"program": rec["program"], "path": rec.get("binary_path"), "bytes": rec["binary_bytes"]}
            for rec in sorted(built_records, key=lambda r: -r["binary_bytes"])[:10]
        ],
        "full_host": full_host_sizes(install_root, camel),
        "note": "no pre-S5 standalone build exists on the build host; the full-libcamel host "
                "binary and its libraries are the proxy sizes, not the design's 'today' baseline",
    }

    # Runtime readings: build each chosen program here so the target path is ours, then time it.
    runtime_records = []
    for label, rel in RUNTIME_PROGRAMS:
        program = os.path.join(ROOT, *rel.split("/"))
        if not os.path.exists(program):
            runtime_records.append({"label": label, "program": rel, "error": "program is missing"})
            continue
        rec = build_one((camel, compiler, msvc, env, workdir, program, []))
        rec["label"] = label
        if rec.get("map") is not None:
            rec["comparison"] = map_comparison(rec, load_links)
        if rec["outcome"] == "built":
            rec["timing"] = runtime_reading(camel, env, rel, rec["binary_path"])
        runtime_records.append(rec)

    # Header closures: the facade alone, and a heap-value header a generated program includes.
    header_readings = {}
    for header in ("camel/rt.h", "camel/standalone/array.h"):
        try:
            header_readings[header] = rt_header_closure(compiler, header, workdir)
        except Exception as error:
            header_readings[header] = {"header": header, "error": str(error)}

    gauge = gauge_probe(camel, compiler, msvc, env, workdir, install_root)

    finished = time.time()
    readings = {
        "schema": "camel-s5-readings/1",
        "startedAt": time.strftime("%Y-%m-%dT%H:%M:%S%z", time.localtime(started)),
        "finishedAt": time.strftime("%Y-%m-%dT%H:%M:%S%z", time.localtime(finished)),
        "elapsedSeconds": round(finished - started, 2),
        "git": git_state(),
        "buildInfo": build_info,
        "host": host_reading(),
        "loadavgBefore": load_before,
        "loadavgAfter": loadavg(),
        "install": {
            "camel": camel,
            "root": install_root,
            "buildDir": build_dir,
            "moduleLinks": links_path,
            "moduleLinkCount": len(load_links),
            "librarySizes": library_sizes,
            "stdObjects": len(std_sizes),
            "kernelObjects": len(kernel_sizes),
        },
        "count": {
            "entries": len(entries),
            "outcomes": outcomes,
            "built_with_map": len(built_records),
            "built_without_map": [rec["program"] for rec in records
                                  if rec["outcome"] == "built" and rec.get("map") is None],
            "map_problem_count": len(map_problems),
            "no_module_programs": len(no_module),
            "no_module_with_std_count": len(no_module_with_std),
            "module_count": len(module_report),
            "unknown_operator_owner_count": len(module_unknown),
        },
        "entries": records,
        "noLinkMap": [
            {"program": rec["program"], "outcome": rec["outcome"], "detail": rec.get("detail")}
            for rec in no_map
        ],
        "mapProblems": map_problems,
        "noModuleWithStd": no_module_with_std,
        "noModule": {
            "programs": [rec["program"] for rec in no_module],
            "std_members": sorted({m for rec in no_module
                                    for m in rec["map"]["members"].get("libcamel-std.a", [])}),
            "builtin_operator_members": sorted({m for rec in no_module
                                                for m in rec["map"]["members"].get("libcamel-kernel.a", [])
                                                if is_builtin_operator(member_dirs(m, object_dirs, "unknown"))}),
        },
        "modules": {module: module_report[module] for module in sorted(module_report)},
        "unknownOperatorOwners": module_unknown,
        "stdObjects": {m: std_member_aggregate[m] for m in sorted(std_member_aggregate)},
        "builtinOperators": {m: builtin_aggregate[m] for m in sorted(builtin_aggregate)},
        "kernelTop20": kernel_top20,
        "manifestOpen": {
            "values": sorted({str((rec.get("manifest") or {}).get("open")) for rec in records
                              if rec.get("manifest")}),
            "note": "open=0 is a literal in program_emitter.cpp's CAMEL_LINK line; it is not a "
                    "reading about any program's openness and this tool does not treat it as one",
        },
        "compileTime": compile_reading,
        "binarySize": binary_reading,
        "runtimePrograms": runtime_records,
        "headerClosures": header_readings,
        "loadGauge": gauge,
        "notes": [
            "Read-only: no source, test-plan or gauge file is changed by this tool.",
            "No program here is run against std::fvm in the 190-entry sweep; the S5 agreement reading "
            "is the cppexec plan's and is not re-taken here.",
            "The build host is not the quiet measurement machine of design section 6.2; every timing "
            "here is a proxy and no before/after claim is made.",
            "test/cases/linear/loops/shapes.cml is refused by std::cpp (it holds a stream type); the "
            "loop reading uses test/cases/consistency/new_values/peek_loop.cml (20,000 rounds), which "
            "is in expect and builds.",
            "The module report is reconstructed from each generated source's bridged-operator URIs, "
            "the installed module link table and the link map. std::cpp does not yet print the "
            "per-module report itself, and the node's origin is represented by its operator URI.",
            "No compile_commands.json was found beside the retained install, so source directories "
            "come from the tree's .cpp basenames; a shared basename (`array.cpp.o`) keeps every "
            "directory that compiles it, as the S4 reading does when compile_commands maps it.",
        ],
    }
    write_json(out_path, readings)
    print("PASS S5 readings: entries=%d built_with_map=%d map_problems=%d no_module=%d "
          "no_module_with_std=%d modules=%d compiler_loaded=%d" % (
              len(entries), len(built_records), len(map_problems), len(no_module),
              len(no_module_with_std), len(module_report),
              sum(1 for rec in records if (rec.get("comparison") or {}).get("compiler_loaded"))))
    print("wrote %s" % os.path.relpath(out_path, ROOT))
    print("json: %s" % out_path)
    print("workdir kept until the process exits: %s" % workdir)
    shutil.rmtree(workdir, ignore_errors=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())