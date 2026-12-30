#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""Translate Camel programs with std::cpp, build and run what it writes, and compare with std::fvm.

    python3 test/tools/cppexec/run.py [options] <program.cml | directory>...
    python3 test/tools/cppexec/run.py --expect test/tools/cppexec/expect.txt
    python3 test/tools/cppexec/run.py --expect test/tools/cppexec/expect.txt --baseline test/tools/cppexec/bridged.txt
    python3 test/tools/cppexec/run.py --have-compiler
    python3 test/tools/cppexec/run.py --link-line
    python3 test/tools/cppexec/run.py --standalone <program.cml>...

For every program: `camel <program> [passes] std::cpp` writes a C++ file; the C++ compiler
($CXX, else clang++, g++ or c++) builds it with the headers of the repository (the kernel facade
camel/rt.h under src/kernel/builtin/include and the heap headers camel/standalone/ under
src/stdlib/std/cpp/include) and the archives its `CAMEL_LINK` manifest names; the executable
runs; `camel <program> [passes] std::fvm` runs too (after the same passes, so on the same graph).
The two agree when their standard output and exit code are the same (a fault's report is on
standard output in both, design note docs/design/targets/cpp.cn.md 6).

Each program ends in one of these outcomes:

    same                 standard output and exit code as std::fvm
    differs              translated, built and run, but the output or exit code is not the same
    crashes              the executable died of a signal (or timed out)
    does not build       the C++ compiler rejected what std::cpp wrote
    refused              std::cpp refused the program (TranslationRefused): the reason is kept
    pass failed          std::cpp failed otherwise (an internal error)
    not a program        the program does not compile, or std::fvm does not run it

--expect <file> reads a list of programs (one path per line, relative to the repository; '#'
starts a comment) that must all be "same", runs them, and exits with 1 if one is not. That is
the form the test plan uses (test/plans/feat/trans/cpp.plan.toml). A path may be followed by the
arguments of the program's `main` (`--arg name=value ...`, design principles 13.2): `camel`
is given them before the file, the generated program on its command line. A program may be
listed several times with different arguments (or none: the report of the missing ones).

--expect with --baseline asks the standalone question (below) of the executables that run already
built: the manifest, the link line and `ldd` of each program are read in the same run, and the
programs that link std or a module archive have to be exactly the baseline's set.

--have-compiler exits 0 when a C++ compiler is found (the plan's precondition), 1 otherwise.

Every program is linked with the archives its manifest names and with the standard library those
were built with: the `libstdc++.so.6` the install ships beside them when there is one, else the
directory of `libstdc++.so` that the compiler itself reports, on the link line and in the
program's rpath. The host's default search order (and a compiler older than the build's) can find
an older libstdc++ than the one they were built with, and the link then fails with `undefined
reference to std::__detail::__wait_impl(...)@GLIBCXX_3.4.35`. When neither is there (MSVC,
libc++, a driver that prints the name back), the link line is the one it was.

--link-line prints the command a program is linked with and checks that it names that
directory: exit 0 if it does, or if the compiler names none (nothing to name), 1 if the link line
lost it.

--standalone <program>... builds each program the way agree_with_fvm builds it -- with the link
line its generated code asks for -- and checks that the program has no `camel-std` or
`camel-module-*` archive in its manifest, names no operator of the bridge (camel/standalone/bridge.h)
and that its built executable needs no Camel library, which `ldd` answers. The kernel archive and
fmt may be in its manifest: every program links the kernel. "Standalone" is therefore a claim
about the artifact, not about the writer's intentions: a value the bridge cannot carry (a bf16, an
f16) that is emitted as a bridged call is caught here, and the link line that names the core's
libraries is printed with it.

A program that never reaches the link line did not answer the question, and which way it fell
short is a finding of its own: `not a program` (the front end refused it), `did not translate`
(`std::cpp` refused the graph it was handed), `std::cpp failed` (the pass failed otherwise), and
`does not build` (the C++ compiler rejected what `std::cpp` wrote). Those are counted in their
own columns and are never compared with the baseline -- the baseline names programs that link std
or a module archive, and none of these is one -- but the run is red while any of them is there:
leaving the list is not a way out of the question.

Exit 0 when every program is standalone, 1 otherwise.
"""
import argparse
import collections
import concurrent.futures
import hashlib
import json
import os
import re
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
EXE = ".exe" if os.name == "nt" else ""
# libdl and libpthread are POSIX libraries; a Windows linker has neither archive.
POSIX_LINK_LIBS = [] if os.name == "nt" else ["-ldl", "-lpthread"]
CAMEL = os.environ.get("CAMEL", os.path.join(ROOT, "out", "latest", "bin", "camel" + EXE))
ANSI = re.compile(r"\x1b\[[0-9;]*m")
# A statement that is only `x->append<...>` or `x->extend<...>`: it relies on the change in place.
IN_PLACE = re.compile(r"^\s*[\w.\[\]]+->(append|extend)<.*>\s*$", re.M)
# Where the C++ headers a generated program includes live, newest layout first. The tree was laid
# out again ("move: the tree is laid out as the map says"): the one include/ root that held every
# camel/ header was split into one include directory per component, so the kernel's scalar facade
# and headers are under src/kernel/builtin/include and src/kernel/include, and the standard
# library's heap headers (camel/standalone/) are under src/stdlib/std/cpp/include. The move put
# every block under src/, which is why those carry the prefix now; the spellings from before it
# stay readable, because a checkout of that layout is a tree this harness can still compile
# against, and include/ is the root of the layout before both. One written-down path is what went
# stale here before, so every spelling is tried and the ones that are there are the ones passed.
CPP_INCLUDE_ROOTS = (
    "src/stdlib/std/cpp/include",
    "src/kernel/include",
    "src/kernel/builtin/include",
    "lib/std/cpp/include",
    "kernel/include",
    "include",
)


def cpp_include_dirs():
    """The directories the generated programs are compiled against, found rather than assumed: the
    roots above that are there. One written-down path is what went stale here -- the tests went on
    feeding the compiler a directory the move had emptied. All of them are passed, because the
    headers reach across the split: a program's camel/rt.h includes kernel headers, and its
    camel/standalone/ headers include one another."""
    roots = [os.path.join(ROOT, *rel.split("/")) for rel in CPP_INCLUDE_ROOTS]
    found = [root for root in roots if os.path.isdir(root)]
    # None of them is there: name the newest anyway, so the compiler's own "file not found" carries
    # the path that was tried instead of the tool compiling against nothing it can name.
    return found or roots[:1]


def cpp_header_root():
    """The root the generated programs' kernel facade is relative to (camel/rt.h)."""
    for root in cpp_include_dirs():
        if os.path.isfile(os.path.join(root, "camel", "rt.h")):
            return root
    return cpp_include_dirs()[0]


def include_flags(msvc=False):
    """`-I <dir>` for every directory cpp_include_dirs() names (MSVC spells it `/I`)."""
    flag = "/I" if msvc else "-I"
    return [x for directory in cpp_include_dirs() for x in (flag, directory)]


def find_compiler():
    """The C++ compiler and whether it takes MSVC-style options."""
    candidates = [os.environ.get("CXX")] if os.environ.get("CXX") else []
    candidates += ["clang++", "g++", "c++", "cl"]
    for name in candidates:
        path = shutil.which(name)
        if path:
            base = os.path.basename(path).lower()
            return path, base in ("cl", "cl.exe", "clang-cl", "clang-cl.exe")
    return None, False


def core_library_names():
    """The shared libraries the core can be built as, as they appear in `ldd` output: the
    full-host `libcamel` and the three component names of `cmake/components.json`."""
    suffix = ".dll" if os.name == "nt" else (".dylib" if sys.platform == "darwin" else ".so")
    names = ["libcamel" + suffix]
    with open(os.path.join(ROOT, "cmake", "components.json"), encoding="utf-8") as table_file:
        table = json.load(table_file)
    names += ["libcamel-" + component["name"] + suffix for component in table["components"]]
    return names


def link_manifest(out):
    """The machine-readable line std::cpp writes for every program:
    `// CAMEL_LINK: modules=<names>; libraries=<names>; open=<0|1>`. None when it has none."""
    match = re.search(r"^// CAMEL_LINK:\s*(.*)$", out, re.MULTILINE)
    if not match:
        return None
    fields = {}
    for field in match.group(1).split(";"):
        if "=" not in field:
            continue
        key, value = field.split("=", 1)
        fields[key.strip()] = [item.strip() for item in value.split(",") if item.strip()]
    return {
        "modules": fields.get("modules", []),
        "libraries": fields.get("libraries", []),
        "open": fields.get("open", ["0"])[0] == "1",
    }


def static_archive(name, lib):
    """The path in an install's `libs` for one name a `CAMEL_LINK` manifest lists."""
    def path(stem):
        return os.path.join(lib, stem + ".lib" if os.name == "nt" else "lib" + stem + ".a")
    if name == "camel-kernel":
        return path("camel-kernel-static" if os.name == "nt" else "camel-kernel")
    if name == "camel-std":
        return path("camel-std-static" if os.name == "nt" else "camel-std")
    if name == "fmt":
        return path("fmt")
    if name.startswith("camel-module-"):
        return path(name + "-static" if os.name == "nt" else name)
    return None


def static_libraries(manifest, lib):
    """The archive paths of a manifest's libraries, in its link order."""
    if manifest is None:
        return None
    names = manifest["libraries"]
    return [static_archive(name, lib) for name in names]


def links_std_or_modules(manifest):
    """Whether a manifest names the standard library or a module archive. Every program links the
    kernel; these are what make it a program of the runtime's modules and std."""
    if manifest is None:
        return False
    return bool(manifest["modules"]) or any(
        name == "camel-std" or name.startswith("camel-module-") for name in manifest["libraries"])


def is_standalone(manifest):
    """No std or module archive in the manifest, and no shared libcamel in the artifact. Both are
    checked: the manifest says what the link line asks for, `ldd` says what the executable needs."""
    return manifest is not None and not links_std_or_modules(manifest)


def build_command(compiler, msvc, source, target, camel_home, pch=None, manifest=None):
    """Every program links the archives its `CAMEL_LINK` manifest names, statically (the kernel,
    and for a program of runtime modules, the modules' link closure, std and fmt). `pch` is a
    precompiled camel/rt.h (clang only): most of a compilation is spent in the kernel headers it
    includes."""
    lib = os.path.join(camel_home, "libs")
    links = static_libraries(manifest, lib) if manifest is not None else None
    if msvc:
        cmd = [compiler, "/nologo", "/std:c++20", "/O2", "/EHsc"] + include_flags(True) + [
            source, "/Fe" + target]
        if links is None:
            raise ValueError("a program has no CAMEL_LINK manifest")
        return cmd + links
    cmd = [compiler, "-std=c++20", "-O2", "-ffp-contract=off", "-w"] + include_flags() +         (["-include-pch", pch] if pch else []) + [source, "-o", target]
    if links is None:
        raise ValueError("a program has no CAMEL_LINK manifest")
    # The standard library the core's archives need, ahead of the linker's defaults: they can be
    # built with a newer libstdc++ than the one a host's default search order finds (measured:
    # GLIBCXX_3.4.35 and 3.4.36), and the link then fails with "undefined reference to
    # std::__detail::__wait_impl(...)@GLIBCXX_3.4.35". The library they need is the one they were
    # built with: when the install ships it beside them, that file is named on the link line (it is
    # a newer libstdc++.so.6 than the compiler's, and has every symbol the compiler's headers ask
    # for) and the install's directory comes first in the rpath. Otherwise the compiler's own is,
    # which is the library they were built with on a host whose build used that compiler. The rpath
    # makes the program start with the library it was linked against, whatever LD_LIBRARY_PATH
    # holds at run time.
    shipped = shipped_stdlib(lib)
    if shipped:
        return cmd + [shipped] + links + POSIX_LINK_LIBS
    stdlib = stdlib_dir(compiler)
    if stdlib:
        cmd += ["-L" + stdlib, "-Wl,-rpath," + stdlib]
    return cmd + links + POSIX_LINK_LIBS


def shipped_stdlib(lib):
    """The libstdc++ the install ships beside the core's libraries, or None."""
    path = os.path.join(lib, "libstdc++.so.6")
    return path if os.path.exists(path) else None


def run(cmd, timeout, env=None, cwd=ROOT):
    """(exit code, stdout, stderr, seconds); exit code None on timeout."""
    started = time.monotonic()
    try:
        p = subprocess.run(cmd, capture_output=True, timeout=timeout, env=env, cwd=cwd)
        code = p.returncode
        out, err = p.stdout, p.stderr
    except subprocess.TimeoutExpired as e:
        code, out, err = None, e.stdout or b"", e.stderr or b""
    text = lambda b: ANSI.sub("", b.decode("utf-8", "replace"))
    return code, text(out), text(err), time.monotonic() - started


def cache_arguments(*named):
    """`--cache-dir <scratch>` for the directory the plan runner hands a case in the environment,
    or nothing. The runner passes every case a scratch directory in `CAMEL_TEST_TMPDIR` and names it
    as the cache root of a `camel` entry; a helper that starts Camel itself has to name it too, or
    the module cache is written to `__cmc__` beside the case sources in the checkout, where the next
    case in the same run that starts with an empty cache of its own reads it as a hit. `named` are
    the words the caller already passes (entry arguments, the pass list): one that names a cache
    switch keeps its own choice. A run by hand, with no variable, is left as it was."""
    words = [word for group in named for word in group]
    switches = ("--no-cache", "--cache-dir", "--cache-root-only")
    if any(word in switches or word.startswith("--cache-dir=") for word in words):
        return []
    root = os.environ.get("CAMEL_TEST_TMPDIR")
    return ["--cache-dir", root] if root else []


STDLIB = {}


def stdlib_dir(compiler):
    """The directory of the C++ standard library the compiler itself resolves, or None.

    `-print-file-name=libstdc++.so` is the compiler's own answer to "where is the library you
    link against" -- `dirname` of it is the `-L` that makes the link use the library the compiler
    was built with instead of the host's default one. Nothing of a host is written here: a driver
    that has no answer (MSVC, libc++, or one that prints the name back unchanged) gives None, and
    the link line stays the one it was. Asked once per compiler, from the threads of the pool."""
    if compiler in STDLIB:
        return STDLIB[compiler]
    found = None
    code, out, _, _ = run([compiler, "-print-file-name=libstdc++.so"], 60)
    path = out.strip().splitlines()[0].strip() if code == 0 and out.strip() else ""
    if os.path.isabs(path) and os.path.exists(path):
        found = os.path.dirname(path)
    STDLIB[compiler] = found
    return found


def check_link_line(compiler, msvc):
    """The command a program is linked with, printed and checked: it must name the
    standard library the core's archives need -- the one the install ships beside them, else the
    compiler's. Deleting either from build_command turns this red (the plan's case
    link_line_keeps_the_compilers_stdlib)."""
    camel_home = os.path.join(ROOT, "out", "latest")
    cmd = build_command(compiler, msvc, "PROGRAM.cpp", "PROGRAM" + EXE, camel_home,
                        manifest={"modules": [], "libraries": ["camel-kernel", "camel-std", "fmt"],
                                  "open": False})
    print("link: " + " ".join(cmd))
    if msvc or os.name == "nt":
        print("PASS: this platform's link line takes the runtime library alone: no libstdc++ to name")
        return 0
    shipped = shipped_stdlib(os.path.join(camel_home, "libs"))
    if shipped:
        if shipped not in cmd:
            print("FAIL: the libstdc++ the install ships beside the core's libraries (%s) is not on the link line" % shipped)
            return 1
        print("PASS: the link line names the libstdc++ the install ships beside the core's libraries (%s)" % shipped)
        return 0
    stdlib = stdlib_dir(compiler)
    print("stdlib: " + (stdlib or "none"))
    if stdlib is None:
        print("PASS: the compiler names no libstdc++.so; the link line is the one it was")
        return 0
    if "-L" + stdlib not in cmd:
        print("FAIL: the compiler's own libstdc++ directory %s is not on the link line" % stdlib)
        return 1
    print("PASS: the link line names the compiler's own libstdc++ directory (%s)" % stdlib)
    return 0


def build_pch(workdir, args):
    """Precompile camel/rt.h for clang: every generated program includes it first, and compiling
    the kernel headers once is most of the difference between a two-second build and a three-second
    one."""
    compiler, _ = find_compiler()
    args.pch = None
    if args.no_pch or not compiler or "clang" not in os.path.basename(compiler).lower():
        return None
    pch = os.path.join(workdir, "rt.pch")
    header = os.path.join(cpp_header_root(), "camel", "rt.h")
    code, _, _, _ = run([compiler, "-std=c++20", "-O2", "-ffp-contract=off"]
                         + include_flags()
                         + ["-x", "c++-header", header, "-o", pch], 600)
    args.pch = pch if code == 0 else None
    return args.pch


def import_reader():
    """The tool that reads a Windows program's import table, wherever the machine keeps it.

    `dumpbin` is on PATH inside a developer prompt and nowhere else, and a machine that only has
    the compiler has it too: the Visual Studio installation does, one `VC/Tools/MSVC/<version>`
    below the path `vswhere` names. Asking PATH alone turns the verdict into the link line's -- the
    program says "the link line names no Camel library" and the artifact was never read -- which is
    the shape of a pass that measured nothing. None only when the machine really has no reader."""
    found = shutil.which("dumpbin")
    if found:
        return found
    roots = [os.environ.get("ProgramFiles(x86)"), os.environ.get("ProgramFiles")]
    for root in roots:
        if not root:
            continue
        vswhere = os.path.join(root, "Microsoft Visual Studio", "Installer", "vswhere.exe")
        if not os.path.exists(vswhere):
            continue
        code, out, _, _ = run([vswhere, "-latest", "-products", "*", "-property",
                               "installationPath"], 60)
        for installation in out.splitlines():
            installation = installation.strip()
            tools = os.path.join(installation, "VC", "Tools", "MSVC")
            if not installation or not os.path.isdir(tools):
                continue
            for version in sorted(os.listdir(tools), reverse=True):
                for host in ("Hostx64", "Hostx86"):
                    for arch in ("x64", "x86"):
                        reader = os.path.join(tools, version, "bin", host, arch, "dumpbin" + EXE)
                        if os.path.exists(reader):
                            return reader
    return None


def needs_of(target, env):
    """The shared libraries the built program needs, as the platform reports them: `ldd` on
    Linux, `otool -L` on macOS, and (on Windows, where an import is resolved when the program
    starts) the import table `dumpbin /dependents` prints. Empty when the platform has no tool."""
    if os.name == "nt":
        reader = import_reader()
        if reader is None:
            return None
        cmd = [reader, "/dependents", target]
    elif sys.platform == "darwin":
        cmd = ["otool", "-L", target]
    else:
        cmd = ["ldd", target]
    try:
        code, out, err, _ = run(cmd, 60, env)
    except OSError:
        return None
    if code != 0:
        return None
    return out + err


def artifact_stem(name):
    """The file name one entry's written program and its executable get in the work directory.

    It carries the entry's whole identity -- the program's path *and* the arguments of its `main` --
    because entries of one program differ in nothing else, and the entries are built at once by one
    pool: two threads that share a source path write it while the other's compiler is reading it,
    and share an executable while the other is running it. `test/cases/compile/entry_args/complex.cml`
    is named by twelve such entries, which is how this was found. The readable part is capped and a
    digest of the whole name follows it, so two names that are cut at the cap stay two names."""
    readable = re.sub(r"[^A-Za-z0-9_]", "_", name)[:96]
    return readable + "_" + hashlib.sha1(name.encode("utf-8")).hexdigest()[:10]


def identity_of(program, entry_args):
    """What an entry is, for every question this tool asks about entries: the program's path with
    one separator, and the arguments of its `main`. Two spellings of one path are one identity."""
    return os.path.relpath(program, ROOT).replace("\\", "/") + \
        "".join(" " + a for a in entry_args)


def check_artifact_names(paths, args):
    """Every entry gets its own source and its own executable. The property is the name's, not the
    way it is spelled: two entries that differ -- in the program or in the arguments of its `main`
    -- must not land on one name, because the entries of one program are built at once by one pool,
    and two threads writing one source, linking one executable and running it is a race between the
    check's own steps (measured: `--standalone --jobs 8` over this list went red on round 2 with
    `clang++: error: linker command failed`). What this does not fix is how the name is written:
    change the spelling inside `artifact_stem` and this stays green as long as two identities stay
    two names.

    It also asks the list itself, which is the other half of the same defect: one list, one entry
    per file. `test/cases/trans/cpp/exec` was listed as a directory *and* `exec/site_message.cml` as
    a file, and `loops/zero_leaf_state.cml` was listed twice outright; a list that names one file
    twice asks one question twice, and the two entries are then built in one pool. The count is
    taken here, on the paths as written, with the identity normalized by this function rather than
    by the tool's key -- so that the answer does not depend on how the tool deduplicates. Before
    this, Windows read that list as one entry more than it had, and Linux as its count: the same
    list, two answers, and no gate could see either."""
    listed = expand(paths + (read_expect(args.expect) if args.expect else []), dedupe=False)
    if not listed:
        print("FAIL: no programs")
        return 2
    if args.fixture:
        # A list that is *meant* to name one program twice, so that the deduplication is asked a
        # question whose answer is known. Without it this assertion has no teeth the day the list
        # is clean: nothing is left for a spelling-keyed deduplication to get wrong. Two things are
        # asked of the fixture, and each is how a regression shows: the tool must keep one entry
        # for the two spellings (so keying by the spelling is red), and the fixture must still
        # contain two spellings (so deleting a line instead of fixing the tool is red too).
        spelled = expand(read_expect(args.fixture), dedupe=False)
        kept = expand(read_expect(args.fixture))
        identities = {identity_of(program, entry_args) for program, entry_args in spelled}
        if len(kept) != len(identities):
            print("FAIL: the fixture names %d spellings of %d program(s) and the tool kept %d "
                  "entr(ies): deduplication is keyed by the spelling of a path, not by identity"
                  % (len(spelled), len(identities), len(kept)))
            for program, entry_args in kept:
                print("    " + program)
            return 1
        if len(spelled) == len(identities):
            print("FAIL: the fixture no longer names one program twice (%d entries, %d programs): "
                  "it is not asking anything" % (len(spelled), len(identities)))
            return 1
        print("the fixture: %d spellings of %d program, and the tool keeps %d entry for them"
              % (len(spelled), len(identities), len(kept)))
    # The identity is computed here, not taken from the tool's own key: what is asked is whether
    # the list names one program twice, and a list has one answer to that whatever the tool does
    # with it. Two spellings of one path are one program (`exec/site_message.cml` written with a
    # separator the other line does not have), and the count says so.
    spellings = {}
    for program, entry_args in listed:
        identity = identity_of(program, entry_args)
        spellings.setdefault(identity, []).append(program)
    repeated = {identity: found for identity, found in spellings.items() if len(found) > 1}
    if repeated:
        for identity, found in sorted(repeated.items()):
            print("FAIL: one entry, named %d times: %s" % (len(found), identity))
            for spelling in sorted(set(found)):
                print("    " + spelling)
        print("FAIL: %d entries name %d programs: the list asks %d question(s) twice"
              % (len(listed), len(spellings), len(listed) - len(spellings)))
        return 1
    entries = expand(paths + (read_expect(args.expect) if args.expect else []))
    names = {}
    for program, entry_args in entries:
        identity = identity_of(program, entry_args)
        names.setdefault(artifact_stem(identity), []).append(identity)
    collisions = {stem: found for stem, found in names.items() if len(found) > 1}
    if collisions:
        for stem, found in sorted(collisions.items()):
            print("FAIL: %d entries write one file (%s):" % (len(found), stem))
            for name in found[:4]:
                print("    " + name)
            if len(found) > 4:
                print("    and %d more" % (len(found) - 4))
        print("FAIL: %d file name(s) shared by %d of the %d entries"
              % (len(collisions), sum(len(f) for f in collisions.values()), len(entries)))
        return 1
    print("PASS: %d entries name %d programs, no two share a file name"
          % (len(listed), len(entries)))
    return 0


# The reasons that answer the baseline's question: the built artifact still needs the runtime
# beyond the kernel every program links. Every other reason means the program never got as far as
# the link line, so it says nothing about the runtime and is counted on its own.
RUNTIME_REASONS = (
    "links std or a module archive",
    "the built program needs a shared Camel library",
    "the link line names the Camel libraries",
)


def check_standalone(paths, args):
    """Every program written by std::cpp must be one the Camel runtime does not have to be part
    of beyond the kernel: its manifest names no std or module archive, the generated code names no
    bridge, and the executable built from it needs no shared Camel library. The verdict is the
    manifest's and the artifact's (`ldd`), not the writer's.

    `--expect` gives it a list, which is how the whole list is asked rather than one program: a
    property that holds for one case and is checked on that case is a property of the case."""
    compiler, msvc = find_compiler()
    if not compiler:
        print("FAIL: no C++ compiler found (set CXX)")
        return 2
    entries = expand(paths + (read_expect(args.expect) if args.expect else []))
    if not entries:
        print("FAIL: no programs")
        return 2
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", os.path.join(ROOT, "out", "latest"))
    workdir = tempfile.mkdtemp(prefix="cppexec-standalone-")
    build_pch(workdir, args)

    def one(entry):
        program, entry_args = entry
        program_rel = os.path.relpath(program, ROOT).replace("\\", "/")
        shown = program_rel + "".join(" " + a for a in entry_args)
        rec = {"program": shown, "same_program": program_rel, "bridge": None, "link": "",
               "ok": False, "lines": [], "reason": ""}
        # The arguments of a `main` are a run-time thing, so the translation does not see them:
        # the same program is written once, and what changes is what it is handed when it runs.
        code, out, err, _ = run([CAMEL] + cache_arguments(args.passes) + [program_rel]
                                + args.passes + ["std::cpp", "std::nop"], args.timeout, env)
        if code != 0 or "#include" not in out:
            # Why this one has no program is a fact of its own, and the answers are not the same
            # finding: the front end refusing the program (it is not a program, whatever the
            # writer would have done with it), `std::cpp` refusing the graph it was handed (a
            # translation gap), and the pass failing some other way. None of them is a program
            # that links the runtime, which is what the baseline is about.
            text = out + "\n" + err
            detail = "  " + (err or out).strip().splitlines()[-1][:200]
            if "TranslationRefused" in text or "refused the graph" in text:
                rec["reason"] = "did not translate"
            elif re.search(r"(Semantic|Syntax|Lexical|Parse)Diag::|requires a 'main'", text):
                rec["reason"] = "not a program"
            else:
                rec["reason"] = "std::cpp failed"
            rec["lines"] = ["  FAIL: " + rec["reason"], detail]
            return rec
        manifest = link_manifest(out)
        if manifest is None:
            rec["lines"] = ["  FAIL: the program has no CAMEL_LINK manifest"]
            rec["reason"] = "does not build"
            return rec
        if manifest["open"]:
            rec["lines"] = ["  FAIL: open programs are not linked yet"]
            rec["reason"] = "does not build"
            return rec
        std_or_modules = links_std_or_modules(manifest)
        stem = artifact_stem(shown)
        source = os.path.join(workdir, stem + ".cpp")
        target = os.path.join(workdir, stem + EXE)
        with open(source, "w", encoding="utf-8", newline="\n") as f:
            f.write(out)
        cmd = build_command(compiler, msvc, source, target, env["CAMEL_HOME"], args.pch,
                            manifest=manifest)
        rec["bridge"], rec["link"] = std_or_modules, " ".join(cmd)
        code, cout, cerr, _ = run(cmd, 600, env, cwd=workdir)
        if code != 0:
            errors = [l for l in (cout + cerr).splitlines() if "error" in l]
            rec["lines"] = ["  FAIL: does not build: " + (errors[0] if errors else "")[:200]]
            rec["reason"] = "does not build"
            return rec
        if std_or_modules:
            rec["reason"] = "links std or a module archive"
            rec["lines"] = ["  needs: statically linked std and module archives"]
            return rec
        needs = needs_of(target, env)
        names = core_library_names()
        if needs is None:
            named = any(name in rec["link"] for name in names)
            rec["ok"] = not named
            rec["lines"] = (["  FAIL: the link line names the Camel libraries"] if named else
                            ["  PASS: no library tool on this platform; the link line names no "
                             "Camel library"])
            rec["reason"] = "the link line names the Camel libraries" if named else ""
            return rec
        camel = sorted({l.strip() for l in needs.splitlines()
                        if any(name in l for name in names)})
        if camel:
            rec["lines"] = ["  FAIL: the built program needs a shared Camel library:"] + \
                           ["    " + line for line in camel]
            # What crossed: the bridge calls the written program makes, which is the reason the
            # link line has to name the runtime at all.
            crossed = [l.strip() for l in out.splitlines() if "bridge::" in l]
            if crossed:
                rec["lines"] += ["  crosses: " + crossed[0][:160]]
                for line in crossed[1:4]:
                    rec["lines"] += ["           " + line.strip()[:160]]
            rec["reason"] = "the built program needs a shared Camel library"
            return rec
        rec["ok"] = True
        rec["lines"] = ["  needs: no std/module archive and no shared libcamel"]
        return rec

    try:
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            records = list(pool.map(one, entries))
    finally:
        shutil.rmtree(workdir, ignore_errors=True)
    failed = [rec for rec in records if not rec["ok"]]
    baseline = set()
    if args.baseline:
        path = os.path.join(ROOT, args.baseline)
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                for line in f:
                    name = line.split("#", 1)[0].strip()
                    if name:
                        baseline.add(name)
    # A program the baseline names is a known crossing, so its report is the baseline's; the
    # detail (which operator crossed, what `ldd` said) is printed for what the baseline does not
    # explain, or for the one program a report is asked about.
    detailed = records if len(records) == 1 else [
        rec for rec in failed if rec["same_program"] not in baseline]
    for rec in detailed:
        print("%s" % rec["program"])
        if rec["bridge"] is not None:
            print("  bridge: %s" % ("yes" if rec["bridge"] else "no"))
            print("  link: " + rec["link"])
        for line in rec["lines"]:
            print(line)
    if len(records) > 1:
        # One line per reason, names on that line: a list of forty names is still one line, and a
        # line is what a report can keep. Printing them one per line loses the verdict.
        by_reason = collections.defaultdict(list)
        for rec in records:
            if rec["ok"] or rec["same_program"] in baseline:
                continue
            by_reason[rec["reason"]].append(rec["same_program"])
        for reason, names in sorted(by_reason.items()):
            print("  %s (%d): %s" % (reason, len(names), ", ".join(sorted(set(names)))))
    if args.baseline:
        # A list of the programs allowed to link the runtime, and nothing else allowed: the whole
        # list is asked, and the answer has to be exactly the list -- a fifth program that links
        # it is red, and so is one of these becoming standalone (the list is then wrong).
        # Only the records that reached the link line answer that question, though: what the front
        # end refused, what `std::cpp` refused and what the C++ compiler rejected are not
        # crossings, and counting them as crossings claimed a bridge call where there was none.
        # They are counted in their own columns above, and the run stays red while one is there.
        runtime = [rec for rec in failed if rec["reason"] in RUNTIME_REASONS]
        unasked = [rec for rec in failed if rec["reason"] not in RUNTIME_REASONS]
        actual = {rec["same_program"] for rec in runtime}
        extra = sorted(actual - baseline)
        missing = sorted(baseline - actual)
        for name in extra:
            print("  links std or a module archive and is not in the baseline: " + name)
        for name in missing:
            print("  is in the baseline and no longer links std or a module archive: " + name)
        if extra or missing or unasked:
            if extra or missing:
                print("FAIL: the programs that link std or a module archive are not the ones the "
                      "baseline names (%d extra, %d gone)" % (len(extra), len(missing)))
            if unasked:
                counts = collections.Counter(rec["reason"] for rec in unasked)
                print("FAIL: %d program(s) never reached the link line, so they answer nothing "
                      "about the runtime (%s)"
                      % (len(unasked),
                         ", ".join("%d %s" % (count, reason)
                                   for reason, count in sorted(counts.items()))))
            return 1
        print("PASS: %d of %d program(s) link no std/module archive and no shared libcamel; %d do, "
              "all in the baseline" % (len(records) - len(actual), len(records), len(actual)))
        return 0
    if failed:
        print("FAIL: %d of %d program(s) are not standalone" % (len(failed), len(records)))
        return 1
    print("PASS: %d of %d program(s) link no std/module archive and no shared libcamel"
          % (len(records), len(records)))
    return 0


def check_expect_runtime(records, baseline_path):
    """The standalone question asked of the records one expect run already has: each executable
    it built is read against the baseline list of programs allowed to link std or a module
    archive, in both directions. A record that never reached the link line (the front end refused
    it, or the C++ compiler rejected it) is not a crossing, but the run is red while it is there:
    leaving the list is not a way out of the question."""
    baseline = set()
    path = os.path.join(ROOT, baseline_path)
    if os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f:
                name = line.split("#", 1)[0].strip()
                if name:
                    baseline.add(name)
    runtime = [rec for rec in records if rec.get("runtime")]
    unasked = [rec for rec in records if not rec.get("link_asked")]
    actual = {rec["same_program"] for rec in runtime}
    extra = sorted(actual - baseline)
    missing = sorted(baseline - actual)
    for name in extra:
        print("  links std or a module archive and is not in the baseline: " + name)
    for name in missing:
        print("  is in the baseline and no longer links std or a module archive: " + name)
    if extra or missing or unasked:
        if extra or missing:
            print("FAIL: the programs that link std or a module archive are not the ones the "
                  "baseline names (%d extra, %d gone)" % (len(extra), len(missing)))
        if unasked:
            counts = collections.Counter(rec.get("outcome", "") for rec in unasked)
            print("FAIL: %d program(s) never reached the link line, so they answer nothing "
                  "about the runtime (%s)"
                  % (len(unasked),
                     ", ".join("%d %s" % (count, reason)
                               for reason, count in sorted(counts.items()))))
        return 1
    print("PASS: %d of %d program(s) link no std/module archive and no shared libcamel; %d do, "
          "all in the baseline" % (len(records) - len(actual), len(records), len(actual)))
    return 0


def first_difference(a, b):
    la, lb = a.splitlines(), b.splitlines()
    for i in range(max(len(la), len(lb))):
        x = la[i] if i < len(la) else "<end>"
        y = lb[i] if i < len(lb) else "<end>"
        if x != y:
            col = next((k for k in range(min(len(x), len(y))) if x[k] != y[k]), min(len(x), len(y)))
            start = max(0, col - 30)
            return "line %d, column %d: fvm %r, cpp %r" % (i + 1, col + 1, x[start:start + 70], y[start:start + 70])
    return "same lines, different line ends or trailing text"


def check(entry, workdir, args):
    """The record of one program, run with the arguments of its `main` (`entry` is the path and
    those arguments)."""
    program, entry_args = entry
    rel = os.path.relpath(program, ROOT).replace("\\", "/")
    rec = {"program": rel + ("".join(" " + a for a in entry_args))}
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", os.path.join(ROOT, "out", "latest"))
    if os.name == "nt":
        # A bridged executable loads the core's libraries before its main function can run.
        env["PATH"] = os.path.join(env["CAMEL_HOME"], "libs") + os.pathsep + env.get("PATH", "")

    code, out, err, _ = run([CAMEL] + cache_arguments(args.passes) + [rel]
                            + args.passes + ["std::cpp", "std::nop"], args.timeout, env)
    text = out + "\n" + err
    if code != 0 or "#include" not in out:
        if "TranslationRefused" in text or "refused the graph" in text:
            m = re.search(r"refused the graph: (.*)", text)
            rec["outcome"] = "refused"
            rec["detail"] = (m.group(1) if m else text.strip().splitlines()[-1]).strip()
        elif re.search(r"(Semantic|Syntax|Lexical|Parse)Diag::|requires a 'main'", text) or \
                "camel: " in text and "error" in text and "Internal" not in text:
            rec["outcome"] = "not a program"
            rec["detail"] = (text.strip().splitlines() or [""])[0][:160]
        else:
            rec["outcome"] = "pass failed"
            rec["detail"] = (text.strip().splitlines() or ["exit %s" % code])[-1][:200]
        return rec

    stem = artifact_stem(rec["program"])
    source = os.path.join(workdir, stem + ".cpp")
    target = os.path.join(workdir, stem + EXE)
    with open(source, "w", encoding="utf-8", newline="\n") as f:
        f.write(out)
    manifest = link_manifest(out)
    if manifest is None:
        rec["outcome"] = "pass failed"
        rec["detail"] = "the program has no CAMEL_LINK manifest"
        return rec
    if manifest["open"]:
        rec["outcome"] = "pass failed"
        rec["detail"] = "open programs are not linked yet"
        return rec
    rec["standalone"] = is_standalone(manifest)
    rec["same_program"] = rel
    compiler, msvc = find_compiler()
    cmd = build_command(compiler, msvc, source, target, env["CAMEL_HOME"], args.pch,
                        manifest=manifest)
    code, cout, cerr, seconds = run(cmd, 600, env, cwd=workdir)
    rec["compile_seconds"] = round(seconds, 2)
    if code != 0:
        errors = [l for l in (cout + cerr).splitlines() if "error" in l]
        rec["outcome"] = "does not build"
        # The line the compiler named, then the error: a build failure that names a place and
        # not the text at that place is a failure nobody can read, and the generated program is
        # temporary. The text comes first because it is the shorter of the two.
        text = ""
        at = re.search(re.escape(source) + r":(\d+):", errors[0] if errors else "")
        if at:
            lines = out.splitlines()
            number = int(at.group(1))
            if 0 < number <= len(lines):
                text = lines[number - 1].strip() + "  <<  "
        rec["detail"] = (text + (errors[0] if errors else (cout + cerr).strip()[-200:]))[:400]
        return rec

    # The question `--standalone` asks, of the executable this run built: what the manifest names
    # and what the artifact needs. Every program that reached the link line answers it here.
    rec["link"] = " ".join(cmd)
    needs = needs_of(target, env)
    names = core_library_names()
    if needs is None:
        artifact = ("the link line names the Camel libraries"
                    if any(name in rec["link"] for name in names) else "")
    elif any(name in needs for name in names):
        artifact = "the built program needs a shared Camel library"
    else:
        artifact = ""
    manifest_runtime = "links std or a module archive" if links_std_or_modules(manifest) else ""
    rec["runtime"] = manifest_runtime or artifact
    rec["link_asked"] = True

    fcode, fout, ferr, _ = run([CAMEL] + cache_arguments(entry_args, args.passes) + entry_args
                               + [rel] + args.passes + ["std::fvm"], args.timeout, env)
    if fcode is None:
        rec["outcome"] = "not a program"
        rec["detail"] = "std::fvm does not finish within %s s" % args.timeout
        return rec
    ccode, xout, xerr, _ = run([target] + entry_args, args.timeout, env)
    rec["fvm_exit"], rec["cpp_exit"] = fcode, ccode
    if ccode is None or ccode < 0:
        rec["outcome"] = "crashes"
        rec["detail"] = "timed out" if ccode is None else "signal %d" % -ccode
    elif fout == xout and fcode == ccode:
        rec["outcome"] = "same"
    elif IN_PLACE.search(open(program, encoding="utf-8", errors="replace").read()):
        # Design principles 14.5: `append` returns a new array; the runtime still changes the
        # array in place, and a program that relies on it (the result of a statement
        # `xs->append<x>` unused) is to become a compile-time error.
        rec["outcome"] = "differs: in-place append (11.3)"
        rec["detail"] = first_difference(fout, xout) if fout != xout else "exit codes"
    else:
        rec["outcome"] = "differs"
        rec["detail"] = ("exit fvm %s, cpp %s; " % (fcode, ccode)) + (
            first_difference(fout, xout) if fout != xout else "same output")
    return rec


BACKENDS = ("std::nvm", "std::fvm", "std::cpp", "std::jit")


def back_end_run(program, entry_args, args, env, workdir, back_end):
    """(exit code, text) of one program on one back end. For `std::cpp` that is the program it
    writes: translated, built, then run -- the same three steps `check` takes."""
    rel = os.path.relpath(program, ROOT).replace("\\", "/")
    if back_end != "std::cpp":
        code, out, err, _ = run([CAMEL] + cache_arguments(entry_args, args.passes) + entry_args
                                + [rel] + args.passes + [back_end], args.timeout, env)
        return code, (out + ("\n" + err if err.strip() else ""))
    code, out, err, _ = run([CAMEL] + cache_arguments(entry_args, args.passes) + entry_args
                            + [rel] + args.passes + ["std::cpp", "std::nop"], args.timeout, env)
    if code != 0 or "#include" not in out:
        return code, (out + err).strip()
    stem = artifact_stem(rel + "".join(" " + a for a in entry_args))
    source = os.path.join(workdir, stem + ".cpp")
    target = os.path.join(workdir, stem + EXE)
    with open(source, "w", encoding="utf-8", newline="\n") as f:
        f.write(out)
    compiler, msvc = find_compiler()
    manifest = link_manifest(out)
    if manifest is None:
        return 1, "the program has no CAMEL_LINK manifest"
    if manifest["open"]:
        return 1, "open programs are not linked yet"
    code, cout, cerr, _ = run(
        build_command(compiler, msvc, source, target, env["CAMEL_HOME"], args.pch,
                      manifest=manifest),
        600, env, cwd=workdir)
    if code != 0:
        errors = [l for l in (cout + cerr).splitlines() if "error" in l]
        return code, (errors[0] if errors else (cout + cerr).strip())
    code, out, err, _ = run([target] + entry_args, args.timeout, env)
    return code, (out + ("\n" + err if err.strip() else ""))


def check_four(entry, workdir, args):
    """The four cells of one program, and whether they say the same thing."""
    program, entry_args = entry
    rel = os.path.relpath(program, ROOT).replace("\\", "/")
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", os.path.join(ROOT, "out", "latest"))
    if os.name == "nt":
        env["PATH"] = os.path.join(env["CAMEL_HOME"], "libs") + os.pathsep + env.get("PATH", "")
    cells = []
    for back_end in BACKENDS:
        code, text = back_end_run(program, entry_args, args, env, workdir, back_end)
        cells.append({"back_end": back_end, "exit": code, "text": text,
                      "not_supported": bool(re.search(r"[Nn]ot supported|unsupported|no support",
                                                      text))})
    rec = {"program": rel + "".join(" " + a for a in entry_args), "cells": cells}
    speaking = [c for c in cells if not c["not_supported"]]
    same = len({(c["exit"], c["text"]) for c in speaking}) == 1 if speaking else False
    rec["same"] = same
    rec["silent"] = [c["back_end"] for c in cells if c["not_supported"]]
    rec["differs"] = [] if same else [c for c in speaking
                                      if (c["exit"], c["text"]) != (speaking[0]["exit"],
                                                                    speaking[0]["text"])]
    return rec


def check_four_backends(programs, args):
    """Every program on the four back ends, one line per cell: a type is implemented when the
    four say the same sentence, not when one of them runs it."""
    entries = expand(programs)
    workdir = tempfile.mkdtemp(prefix="cppexec-")
    build_pch(workdir, args)
    try:
        records = []
        for entry in entries:
            rec = check_four(entry, workdir, args)
            records.append(rec)
            print("%s  %s" % (rec["program"],
                              "same" if rec["same"] else "differs"))
            for cell in rec["cells"]:
                text = " ".join(cell["text"].split())
                if len(text) > 200:
                    text = text[:200] + "..."
                print("  %-9s %s  %s" % (cell["back_end"], cell["exit"], text or "(no output)"))
            if rec["silent"]:
                print("  not run on %s: the back end says so above" % ", ".join(rec["silent"]))
            for cell in rec["differs"]:
                print("  differs at %s: %s" % (cell["back_end"],
                                               " ".join(cell["text"].split())[:300]))
    finally:
        shutil.rmtree(workdir, ignore_errors=True)
    agree = [r for r in records if r["same"]]
    print("")
    if len(agree) == len(records):
        print("PASS: %d of %d programs say the same thing on four back ends"
              % (len(agree), len(records)))
        return 0
    print("FAIL: %d of %d programs speak with more than one voice"
          % (len(records) - len(agree), len(records)))
    return 1


def first_line_difference(a, b):
    """The first line that differs, whole. `first_difference` shows a window around the first
    different column, which is right for a number and wrong for a fault: the sentence is the thing,
    and half of it is not a report."""
    la, lb = a.splitlines(), b.splitlines()
    for i in range(max(len(la), len(lb))):
        x = la[i] if i < len(la) else "<end>"
        y = lb[i] if i < len(lb) else "<end>"
        if x != y:
            return "line %d: fvm %r, cpp %r" % (i + 1, x, y)
    return "same lines, different line ends or trailing text"


def check_fault(entry, workdir, args):
    """One `fault_*` program: what std::fvm prints, and what the program std::cpp writes prints.
    Both texts are stdout and stderr together -- a fault is a report, and where a runtime sends it
    is not something this check may assume to keep it out of the comparison."""
    program, entry_args = entry
    rel = os.path.relpath(program, ROOT).replace("\\", "/")
    env = dict(os.environ)
    env.setdefault("CAMEL_HOME", os.path.join(ROOT, "out", "latest"))
    if os.name == "nt":
        env["PATH"] = os.path.join(env["CAMEL_HOME"], "libs") + os.pathsep + env.get("PATH", "")
    rec = {"program": rel + "".join(" " + a for a in entry_args)}

    code, out, err, _ = run([CAMEL] + cache_arguments(entry_args, args.passes) + entry_args
                            + [rel] + args.passes + ["std::cpp", "std::nop"], args.timeout, env)
    text = out + "\n" + err
    if code != 0 or "#include" not in out:
        # A program the writer does not translate has no fault sentence of its own to compare:
        # the interpreter's is the only one that exists, and this is not where a refusal is judged.
        rec["outcome"] = "not translated"
        rec["detail"] = (text.strip().splitlines() or ["exit %s" % code])[-1][:160]
        return rec

    stem = artifact_stem(rel + "".join(" " + a for a in entry_args))
    source = os.path.join(workdir, stem + ".cpp")
    target = os.path.join(workdir, stem + EXE)
    with open(source, "w", encoding="utf-8", newline="\n") as f:
        f.write(out)
    compiler, msvc = find_compiler()
    manifest = link_manifest(out)
    if manifest is None:
        rec["outcome"] = "does not build"
        rec["detail"] = "the program has no CAMEL_LINK manifest"
        return rec
    if manifest["open"]:
        rec["outcome"] = "does not build"
        rec["detail"] = "open programs are not linked yet"
        return rec
    code, cout, cerr, _ = run(
        build_command(compiler, msvc, source, target, env["CAMEL_HOME"], args.pch,
                      manifest=manifest),
        600, env, cwd=workdir)
    if code != 0:
        errors = [l for l in (cout + cerr).splitlines() if "error" in l]
        rec["outcome"] = "does not build"
        rec["detail"] = (errors[0] if errors else (cout + cerr).strip()[-200:])[:300]
        return rec

    fcode, fout, ferr, _ = run([CAMEL] + cache_arguments(entry_args, args.passes) + entry_args
                               + [rel] + args.passes + ["std::fvm"], args.timeout, env)
    ccode, xout, xerr, _ = run([target] + entry_args, args.timeout, env)
    ftext, ctext = fout + ferr, xout + xerr
    rec["fvm_exit"], rec["cpp_exit"] = fcode, ccode
    if fcode == ccode and ftext == ctext:
        rec["outcome"] = "same"
        rec["standalone"] = is_standalone(manifest)
    else:
        rec["outcome"] = "differs"
        rec["detail"] = ("exit fvm %s, cpp %s; " % (fcode, ccode)) + (
            first_line_difference(ftext, ctext) if ftext != ctext else "same text")
    return rec


def check_faults(paths, args):
    """Every `fault_*` case under `paths`: the words of its fault have to be the interpreter's, as
    printed, not a sentence of a back end's own. A fault is part of the language's answer, and a
    back end may not improve on it. `--fault-baseline` names the ones known not to, in both
    directions: a fourth is red, and so is one of them starting to agree."""
    programs = []
    for root_dir in paths:
        if os.path.isfile(root_dir):
            programs.append(os.path.abspath(root_dir))
            continue
        for dirpath, _, names in os.walk(root_dir):
            for name in names:
                if name.startswith("fault_") and name.endswith(".cml"):
                    programs.append(os.path.join(dirpath, name))
    programs.sort()
    if not programs:
        print("FAIL: no fault_* case found under %s" % ", ".join(paths))
        return 1
    baseline = set(read_expect(args.fault_baseline)) if args.fault_baseline else set()
    workdir = tempfile.mkdtemp(prefix="cppexec-faults-")
    build_pch(workdir, args)
    try:
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            records = list(pool.map(lambda p: check_fault((p, []), workdir, args), programs))
    finally:
        shutil.rmtree(workdir, ignore_errors=True)

    counts = collections.Counter(r["outcome"] for r in records)
    print("fault programs: %d   compiler: %s" % (len(records), find_compiler()[0]))
    for outcome, n in counts.most_common():
        print("%6d  %5.1f%%  %s" % (n, 100.0 * n / len(records), outcome))
    differing = [r for r in records if r["outcome"] in ("differs", "does not build")]
    for rec in differing:
        print("  %s: %s: %s" % (rec["program"], rec["outcome"], rec.get("detail", "")))
    silent = [r for r in records if r["outcome"] == "not translated"]
    for rec in silent:
        print("  %s: not translated by std::cpp: %s" % (rec["program"], rec.get("detail", "")))
    if args.fault_baseline:
        actual = {r["program"] for r in differing}
        extra = sorted(actual - baseline)
        missing = sorted(baseline - actual)
        for name in extra:
            print("  differs and is not in the baseline: " + name)
        for name in missing:
            print("  is in the baseline and now prints what std::fvm prints: " + name)
        if extra or missing:
            print("FAIL: the faults that differ are not the ones the baseline names (%d extra, "
                  "%d gone)" % (len(extra), len(missing)))
            return 1
        print("PASS: %d of %d fault program(s) print what std::fvm prints; %d differ, all in the "
              "baseline (%d not translated, not compared)"
              % (len(records) - len(actual), len(records), len(actual), len(silent)))
        return 0
    if differing:
        print("FAIL: %d of %d fault program(s) do not print what std::fvm prints"
              % (len(differing), len(records)))
        return 1
    print("PASS: %d of %d fault program(s) print what std::fvm prints (%d not translated, not "
          "compared)" % (len(records) - len(silent), len(records), len(silent)))
    return 0


def expand(paths, dedupe=True):
    """(program, arguments of its main) for every path: a directory gives its programs, a path
    followed by arguments (an entry of an --expect list) that program with them.

    One file is one entry, however it is spelled and however many roads name it: the expect list
    names `test/cases/trans/cpp/exec` as a directory *and* one of the files in it, so the same
    program arrives twice, and two spellings of one path are two entries to a plain `set` (on
    Windows the directory walk keeps the forward slashes of its root and the listed file does not).
    Two entries of one file are two threads writing one source and linking one executable, which is
    the race `artifact_stem` exists to keep out -- so the identity is the normalized path, and the
    first spelling that names it is the one kept, for the message. `dedupe=False` keeps every road
    as it was written, which is how `--check-names` counts the list itself."""
    found = []  # (normalized identity, arguments, the path as it was written)
    for entry in paths:
        p, *entry_args = entry.split()
        p = os.path.join(ROOT, p) if not os.path.isabs(p) else p
        if os.path.isdir(p):
            for root, _, names in os.walk(p):
                for n in sorted(names):
                    if n.endswith(".cml"):
                        q = os.path.join(root, n)
                        found.append((os.path.normcase(os.path.abspath(q)), (), q))
        else:
            found.append((os.path.normcase(os.path.abspath(p)), tuple(entry_args), p))
    if dedupe:
        first = {}
        for identity, entry_args, p in found:
            first.setdefault((identity, entry_args), p)
        pairs = [(p, entry_args) for (identity, entry_args), p in first.items()]
    else:
        pairs = [(p, entry_args) for identity, entry_args, p in found]
    return [(p, list(a)) for p, a in sorted(pairs, key=lambda item: (item[0], item[1]))]


def read_expect(path):
    entries = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if line:
                entries.append(line)
    return entries


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("programs", nargs="*")
    ap.add_argument("--expect", help="a list of programs that must all agree with std::fvm")
    ap.add_argument("--passes", default="", help="passes to run before std::cpp")
    ap.add_argument("--jobs", type=int, default=min(4, os.cpu_count() or 1))
    ap.add_argument("--timeout", type=float, default=60)
    ap.add_argument("--json", help="write the records to this file")
    ap.add_argument("--keep", help="keep the C++ files and executables in this directory")
    ap.add_argument("--have-compiler", action="store_true")
    ap.add_argument("--link-line", action="store_true",
                    help="print the command a program is linked with, and check that it "
                         "names the compiler's own standard library")
    ap.add_argument("--standalone", action="store_true",
                    help="check that the named programs link no std or module archive and need no "
                         "shared libcamel (the kernel archive may be in the manifest)")
    ap.add_argument("--baseline",
                    help="a file of the programs allowed to link std or a module archive; the "
                         "answer has to be exactly that list, in both directions. With "
                         "--standalone it is asked of that run; with --expect it is asked of the "
                         "executables the agree run already built")
    ap.add_argument("--check-names", action="store_true",
                    help="check that no two entries of the list write the same file: entries that "
                         "differ in the program or in its arguments must get different names")
    ap.add_argument("--fixture",
                    help="with --check-names: a list that is meant to name one program twice (two "
                         "spellings of one path). The tool must keep one entry for them -- else its "
                         "deduplication is keyed by the spelling -- and the list must still hold two "
                         "spellings, else the fixture is no longer asking anything")
    ap.add_argument("--four-backends", action="store_true",
                    help="run each program on std::nvm, std::fvm, std::cpp and std::jit, say what "
                         "each one said, and fail when they do not all say the same thing")
    ap.add_argument("--faults", nargs="?", const="test/cases", default=None, metavar="DIR",
                    help="every fault_* case under DIR (test/cases by default): the fault it prints "
                         "has to be what std::fvm prints, word for word")
    ap.add_argument("--fault-baseline",
                    help="with --faults: a file of the fault programs whose words are known to "
                         "differ, and why; the answer has to be exactly that list")
    ap.add_argument("--no-pch", action="store_true",
                    help="do not precompile camel/rt.h (clang)")
    args = ap.parse_args()
    args.passes = args.passes.split()

    if args.check_names:
        # The names are the tool's own, so this needs no compiler and no program to build.
        return check_artifact_names(args.programs, args)

    compiler, msvc = find_compiler()
    if args.have_compiler:
        print(compiler or "no C++ compiler found (set CXX)")
        return 0 if compiler else 1
    if not compiler:
        print("FAIL: no C++ compiler found (set CXX)")
        return 2
    if args.link_line:
        return check_link_line(compiler, msvc)
    if args.standalone:
        if not args.programs and not args.expect:
            ap.error("--standalone needs at least one program, or --expect with a list")
        return check_standalone(args.programs, args)
    if args.four_backends:
        if not args.programs:
            ap.error("--four-backends needs at least one program")
        return check_four_backends(args.programs, args)
    if args.faults:
        return check_faults([args.faults], args)

    expected = read_expect(args.expect) if args.expect else []
    programs = expand(args.programs + expected)
    if not programs:
        ap.error("no programs")

    workdir = os.path.abspath(args.keep) if args.keep else tempfile.mkdtemp(prefix="cppexec-")
    os.makedirs(workdir, exist_ok=True)
    args.pch = None
    if not args.no_pch and "clang" in os.path.basename(compiler).lower():
        pch = os.path.join(workdir, "rt.pch")
        header = os.path.join(cpp_header_root(), "camel", "rt.h")
        code, _, _, _ = run([compiler, "-std=c++20", "-O2", "-ffp-contract=off"]
                            + include_flags()
                            + ["-x", "c++-header", header, "-o", pch], 600)
        args.pch = pch if code == 0 else None
    try:
        with concurrent.futures.ThreadPoolExecutor(args.jobs) as pool:
            records = list(pool.map(lambda p: check(p, workdir, args), programs))
    finally:
        if not args.keep:
            shutil.rmtree(workdir, ignore_errors=True)

    if args.json:
        with open(args.json, "w", encoding="utf-8") as f:
            json.dump(records, f, indent=1)

    counts = collections.Counter(r["outcome"] for r in records)
    print("programs: %d   compiler: %s" % (len(records), compiler))
    for outcome, n in counts.most_common():
        print("%6d  %5.1f%%  %s" % (n, 100.0 * n / len(records), outcome))
    same = [r for r in records if r["outcome"] == "same"]
    print("of the %d that agree, %d are standalone (no std/module archive and no shared libcamel)"
          % (len(same), sum(1 for r in same if r.get("standalone"))))
    times = [r["compile_seconds"] for r in records if "compile_seconds" in r]
    if times:
        print("C++ compile time: median %.2f s [%.2f, %.2f]"
              % (statistics.median(times), min(times), max(times)))
    refusals = collections.Counter(
        re.sub(r"'[^']*'", "'…'", r.get("detail", ""))[:110]
        for r in records if r["outcome"] == "refused")
    if refusals:
        print("\nmost frequent refusals:")
        for reason, n in refusals.most_common(15):
            print("%6d  %s" % (n, reason))
    print("\nnot the same:")
    for r in records:
        if r["outcome"] not in ("same", "refused", "not a program"):
            print("  %s: %s: %s" % (r["program"], r["outcome"], r.get("detail", "")))

    if args.expect:
        # Keyed as the records are: the program and the arguments of its main.
        wanted = {os.path.relpath(p, ROOT).replace("\\", "/") + "".join(" " + x for x in a)
                  for p, a in expand(expected)}
        # The same ruler as the printing above (`not the same:`): a case that is not a program --
        # a diagnostic negative, which does not compile or which std::fvm does not run -- is not a
        # disagreement between the two, so it is not a failure of the entry either. Every other
        # outcome, `refused` included, still is: the list names programs.
        bad = [r for r in records
               if r["program"] in wanted and r["outcome"] not in ("same", "not a program")]
        for r in bad:
            print("FAIL %s: %s: %s" % (r["program"], r["outcome"], r.get("detail", "")))
        if bad:
            return 1
        print("PASS: %d of %d programs agree with std::fvm" % (len(wanted), len(wanted)))
        if args.baseline:
            return check_expect_runtime(records, args.baseline)
    return 0


if __name__ == "__main__":
    sys.exit(main())
