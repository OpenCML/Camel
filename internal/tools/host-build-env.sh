#!/usr/bin/env bash
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

# The build environment of the build host, in one place.
#
# A build on that host needs four directories in front of the system PATH (and one of them repeated on
# LD_LIBRARY_PATH), and each one is a silent failure when it is missing -- silent in the sense that the
# run does not say which part is wrong:
#
#   * `cmake` from PATH is /usr/bin/cmake, 3.22.1, and the tree's top-level CMakeLists asks for 3.25
#     on its first line. The build stops before it reads anything else;
#   * `conan` is not installed on the system PATH at all: the build's first step, `conan install`,
#     answers `conan: not found` and the driver calls the build failed;
#   * `clang`/`clang++` from PATH are the system 14. That one is the quietest: configure succeeds,
#     the toolchain picks the compiler it is told to, and the first translation unit that includes
#     `<format>` (or names `std::source_location`) fails. The conda environment ships `clang-23` and
#     `clang++-23`, not `clang`, so a PATH that names only .../conda/envs/clang/bin still gets 14 --
#     the two plain names exist only as the shims in the host's own bin directory.
#
# `camel-remote.ps1` exports exactly this environment for every run it starts (camel-remote.ps1:3726,
# :3738), which is why a gate run builds and a hand-run `npm run build` over ssh does not. This file
# exists so the second case has one place to read the answer from instead of three failures to guess
# between.
#
#   eval "$(bash internal/tools/host-build-env.sh --print)"   # put it in this shell
#   bash internal/tools/host-build-env.sh --check             # say what a build here would resolve to
#   bash internal/tools/host-build-env.sh --rebuild           # check, drop build/, configure and build
#
# `--check` is the default. The tree is the repository this file lives in, so it can be run from a
# checkout the caller is in or from anywhere: the rebuild happens in the checkout, not in the cwd.

set -u

HOST_ROOT="${CAMEL_HOST_ROOT:-$HOME/camel-work}"
# The shims: `clang` and `clang++` here are the conda environment's `clang-23`/`clang++-23`, which is
# why this directory has to come first -- see the header. `ccache` lives here too.
SHIM_BIN="$HOST_ROOT/bin"
# cmake 4.4.3, ninja 1.13.2, conan 2.33.0, all from the build virtualenv.
BUILD_BIN="$HOME/camel-eval/venv-build/bin"
# python 3.10 with onnx/onnxruntime: the build's interpreter probes and the `collect-out` step read it.
BENCH_BIN="$HOME/camel-eval/venv-bench/bin"
# The conda clang environment: its `bin` carries `clang-23`/`clang++-23` (the shims point here) and its
# `lib` carries the libstdc++ the build's headers expect -- glibcxx 3.4.36, while the distribution's
# libstdc++ stops at 3.4.30. Without `lib` on LD_LIBRARY_PATH the build compiles and links against the
# distribution's libstdc++, and the install it produces cannot start: `collect-out` says so at the last
# step ("this install needs the C++ runtime GLIBCXX_3.4.36") and the build ends in a failure that reads
# like a source defect. `camel-remote.ps1:3739` exports it for every run it starts.
CLANG_ENV="$HOME/camel-eval/conda/envs/clang"

# The oldest tools the tree accepts: `docs/build-minimal.cn.md` names CMake >= 3.25 and Clang >= 19
# (the project's own host builds with 23.1.2).
MIN_CMAKE_MAJOR=3
MIN_CMAKE_MINOR=25
MIN_CLANG_MAJOR=19

TREE="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"

say() { printf '[env] %s\n' "$*"; }
bad() { printf '[env] %s\n' "$*" >&2; }

usage() {
    sed -n 's/^#   \(eval .*\|bash .*\)$/\1/p' "${BASH_SOURCE[0]}"
}

# The four directories, in the order `camel-remote.ps1` puts them in front of PATH. Printed one per
# line so --print can join them without a second copy of the order.
env_dirs() {
    printf '%s\n' "$SHIM_BIN" "$BENCH_BIN" "$BUILD_BIN" "$CLANG_ENV/bin"
}

print_env() {
    local joined
    joined="$(env_dirs | paste -sd: -)"
    printf 'export PATH="%s:$PATH"\n' "$joined"
    printf 'export CC=clang CXX=clang++\n'
    printf 'export LD_LIBRARY_PATH="%s/lib:${LD_LIBRARY_PATH:-}"\n' "$CLANG_ENV"
}

at_least() {
    # at_least <reported-version> <major> <minor>: 0 when the reported version is at least that one.
    local v major minor want_major="$2" want_minor="$3"
    v="${1#v}"
    major="${v%%.*}"
    minor="$(printf '%s' "$v" | cut -d. -f2)"
    case "$major" in '' | *[!0-9]*) return 1 ;; esac
    case "$minor" in '' | *[!0-9]*) return 1 ;; esac
    if [ "$major" -gt "$want_major" ]; then return 0; fi
    if [ "$major" -lt "$want_major" ]; then return 1; fi
    [ "$minor" -ge "$want_minor" ]
}

check() {
    local ok=0 path_cmake path_conan path_clang path_node
    local cmake_version clang_version

    say "tree       $TREE"
    for d in "$SHIM_BIN" "$BENCH_BIN" "$BUILD_BIN" "$CLANG_ENV/bin"; do
        if [ -d "$d" ]; then say "dir        $d"; else bad "dir MISSING $d"; ok=1; fi
    done
    if [ -d "$CLANG_ENV/lib" ]; then say "dir        $CLANG_ENV/lib"; else bad "dir MISSING $CLANG_ENV/lib"; ok=1; fi

    # What a build resolves to *after* --print has been applied, which is what --check is about.
    PATH="$(env_dirs | paste -sd: -):$PATH"
    export PATH
    LD_LIBRARY_PATH="$CLANG_ENV/lib:${LD_LIBRARY_PATH:-}"
    export LD_LIBRARY_PATH
    # `scripts/collect-out.js:241` asks the drivers named by CXX, CC, `c++`, `clang++` -- in that order --
    # `--print-file-name=libstdc++.so.6`, and carries the answer into libs/ unless it sits in a
    # distribution directory. Unset, the `c++` of the distribution answers first, the answer is
    # /usr/lib/x86_64-linux-gnu, and the install ships no runtime: the binaries then name GLIBCXX_3.4.36
    # and the machine has 3.4.30. This is why the variable is exported here and not only in --print.
    CC=clang
    CXX=clang++
    export CC CXX

    path_cmake="$(command -v cmake 2>/dev/null || true)"
    path_conan="$(command -v conan 2>/dev/null || true)"
    path_clang="$(command -v clang++ 2>/dev/null || true)"
    path_node="$(command -v node 2>/dev/null || true)"

    if [ -z "$path_cmake" ]; then bad "cmake      NOT FOUND"; ok=1
    elif [ "$path_cmake" = /usr/bin/cmake ]; then
        bad "cmake      $path_cmake (the system one, too old: the tree asks for >= $MIN_CMAKE_MAJOR.$MIN_CMAKE_MINOR)"
        ok=1
    else
        cmake_version="$(cmake --version 2>/dev/null | sed -n 's/^cmake version \([0-9][0-9.]*\).*/\1/p')"
        if at_least "$cmake_version" "$MIN_CMAKE_MAJOR" "$MIN_CMAKE_MINOR"; then
            say "cmake      $path_cmake $cmake_version"
        else
            bad "cmake      $path_cmake $cmake_version (too old: the tree asks for >= $MIN_CMAKE_MAJOR.$MIN_CMAKE_MINOR)"
            ok=1
        fi
    fi

    if [ -z "$path_conan" ]; then bad "conan      NOT FOUND (the first build step is conan install)"; ok=1
    else say "conan      $path_conan $(conan --version 2>/dev/null | sed -n 's/^Conan version //p')"; fi

    if [ -z "$path_clang" ]; then bad "clang++    NOT FOUND"; ok=1
    else
        clang_version="$(clang++ --version 2>/dev/null | sed -n 's/.*version \([0-9][0-9.]*\).*/\1/p')"
        if at_least "$clang_version" "$MIN_CLANG_MAJOR" 0; then
            say "clang++    $path_clang $clang_version"
        else
            bad "clang++    $path_clang $clang_version (too old: the tree asks for >= $MIN_CLANG_MAJOR; <format> and std::source_location need it)"
            ok=1
        fi
    fi

    if [ -z "$path_node" ]; then bad "node       NOT FOUND"; ok=1
    else say "node       $path_node $(node --version 2>/dev/null)"; fi

    # The stdlib the build's binaries need, and the one the runtime finds. A build whose libstdc++ is the
    # distribution's prints a warning at the last step and fails collect-out; a build that bundles the
    # conda one carries it in libs/, where the binary finds it by its own rpath.
    local lib max stdcxx
    stdcxx="$(clang++ --print-file-name=libstdc++.so.6 2>/dev/null || true)"
    case "$stdcxx" in
        '' | libstdc++.so.6 | /lib/* | /lib32/* | /lib64/* | /usr/lib/* | /usr/lib32/* | /usr/lib64/*)
            bad "libstdc++  the C++ driver reports '$stdcxx': collect-out would not carry a copy and a conda-built binary then names the GLIBCXX the distribution does not have"
            ok=1
            ;;
        *) say "libstdc++  the C++ driver reports $stdcxx (this is what collect-out carries into libs/)" ;;
    esac
    lib="$CLANG_ENV/lib/libstdc++.so.6"
    if [ -e "$lib" ]; then
        max="$(grep -a -o 'GLIBCXX_3\.4\.[0-9]*' "$lib" 2>/dev/null | sort -V | tail -n 1)"
        say "libstdc++  $lib carries ${max:-no GLIBCXX version found}"
    else
        bad "libstdc++  NOT FOUND at $lib"
        ok=1
    fi
    if [ -e "$TREE/out/latest/libs/libstdc++.so.6" ]; then
        say "libstdc++  the install bundles its own (out/latest/libs/libstdc++.so.6)"
    else
        say "libstdc++  the install bundles none yet: the next build decides, and its [STEP] libstdc++ line says which"
    fi

    # The dependency config files conan writes into build/. `find_package(fmt)` reads them from
    # CMAKE_CURRENT_LIST_DIR, which is build/ itself (`build/conan_toolchain.cmake` prepends it), so
    # "the generators are missing" is a fact about build/, not about a build/generators directory: this
    # conan writes no such directory (measured on the host, conan 2.33.0).
    #
    # A build repairs this by itself: `scripts/common.js` runs conan install when any of the files it
    # writes is missing, so a `build/` that lost a config is not a reason to rebuild by
    # hand -- the line here says what the next build will find, and --rebuild stays the last resort.
    if [ -f "$TREE/build/conan_toolchain.cmake" ]; then
        local n
        n="$(find "$TREE/build" -maxdepth 1 \( -name '*-config.cmake' -o -name '*Config.cmake' \) 2>/dev/null | wc -l)"
        say "build/     conan_toolchain.cmake present, $n dependency entry config file(s) beside it"
        if [ "$n" -eq 0 ]; then
            say "build/     no dependency config file yet: the next build re-runs conan install on its own"
            say "build/     (--rebuild is the last resort, for a build/ wrong in ways that check does not cover)"
        fi
    else
        say "build/     no conan_toolchain.cmake yet: the next build runs conan install itself"
    fi

    if [ "$ok" -eq 0 ]; then say "ready: a build here is the documented one"; else bad "not ready: see the lines above"; fi
    return "$ok"
}

rebuild() {
    check || return 1
    cd "$TREE" || return 1
    # Last resort, not the first step: `scripts/common.js` re-runs `conan install` by itself when any of
    # the files it writes is missing, so a lost config or toolchain heals on the next
    # build. What is left for this command is a `build/` wrong in ways that check does not cover -- its
    # other conan outputs, CMakeCache.txt, the generator state. The old directory is moved rather than
    # deleted: what the failing configuration was is the evidence, and a lane that reads a failure needs
    # to keep it.
    if [ -d build ]; then
        local moved="${TMPDIR:-/tmp}/$(basename "$TREE")-build.moved-$(date +%Y%m%d-%H%M%S)"
        if mv build "$moved" 2>/dev/null; then
            say "moved build/ to $moved: the old configuration is kept as evidence, not deleted"
        else
            say "could not move build/ aside (different filesystem?): removing it"
            rm -rf build || return 1
        fi
    fi
    say "node scripts/build.js"
    node scripts/build.js
}

case "${1:---check}" in
    --print) print_env ;;
    --check) check ;;
    --rebuild) rebuild ;;
    -h | --help) usage ;;
    *)
        bad "unknown argument: $1"
        usage
        exit 2
        ;;
esac