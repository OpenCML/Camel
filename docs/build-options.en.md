# CMake build options

[中文简体](build-options.cn.md) | English

Configurable CMake options are centralized in `cmake/Options.cmake`. During configuration, Camel prints a **`============ Build options: ============`** block so local and CI builds are easy to compare.

## Where options come from

| Mechanism | Role |
|-----------|------|
| **`cmake/options.json`** | Canonical list and defaults (used by scripts and `npm run config`) |
| **`.camel-opts.json`** | Persistent user overrides; created from `options.json` on first `npm run config` or build script run |
| **`npm run config`** | Toggles `ON`/`OFF` interactively and writes `.camel-opts.json` |
| **`npm run build` / `debug` / `profile`** | Reads the above via `scripts/cmake-opts.js` and passes `-D<NAME>=<ON\|OFF>` to CMake |

When invoking CMake directly, you can pass `-DENABLE_FASTVM_JIT=OFF` etc.; unspecified options use the `option()` defaults in `Options.cmake`.

## Current options

Names match the configure log (booleans are CMake `ON` / `OFF`).

### `ENABLE_FASTVM_JIT`

- **Meaning**: Enable FastVM JIT (native code generation) on supported x64 targets.
- **Note**: On non-x64 or when disabled, the log shows `OFF` (with a platform note when applicable).
- **Implementation**: `add_platform_option` sets compile definitions such as `ENABLE_FASTVM_JIT` and `JIT_TARGET_X64`.

### `CAMEL_ENABLE_PYTHON`

- **Meaning**: Build Python embedding artifacts: `python.cmo`, `pyplot.cmo`, `py_bridge*`, etc. Requires a Python **development** layout (headers and import library; see `lib/python/` probing).
- **Implementation**: Plain `option()` — **not** `add_bool_option`, so there is no global `CAMEL_ENABLE_PYTHON=0|1` preprocessor macro; it only controls `add_subdirectory(lib/python/)` and, when dev is available, `lib/pyplot/`.
- **Environment override**: If **`CAMEL_SKIP_PYTHON`** is set to `1`, `ON`, `YES`, or `TRUE` (see `Options.cmake` for the exact pattern), **`CAMEL_ENABLE_PYTHON` is forced to `OFF`** at configure time (cache write; overrides prior cache). Useful for CI or builds that do not need Python modules.

### `CAMEL_TARGET_ARCH`

- **Meaning**: The instruction set `libcamel` is compiled for. A string, not a boolean, so it is not listed in `cmake/options.json` / `npm run config`.
  - `native` (default): `-march=native` (plus `-mfma` on x86-64, the historical local-build flags). Fastest on the build machine; the binary may die with an illegal instruction on a CPU that lacks a feature the build machine has.
  - `baseline`: no `-march` flag; the compiler's default for the target (x86-64: SSE2 only).
  - any other value is passed through as `-march=<value>`, for example `x86-64-v2`, `x86-64-v3`, `haswell`.
- **How to set it**: `-DCAMEL_TARGET_ARCH=<value>` when invoking CMake directly, or the **`CAMEL_TARGET_ARCH` environment variable** with `npm run build` / `debug` / `profile` / `pypi:rollup`. The environment variable wins over the cache for that configure run and is not written back, so unsetting it returns to the cached value (default `native`).
- **Scope**: only `libcamel`. Modules (`*.cmo`) and tools are compiled without `-march`; the tensor module compiles its AVX2/AVX-512 kernels as separate units and selects them at run time after a CPUID check. The FastVM JIT emits SSE2 scalar code only.
- **Release packages** must not use `native`; `.github/workflows/build-pypi.yml` pins the value.
- **Rounding does not depend on it.** Everything is compiled with `-ffp-contract=off`: no `a * b + c` is fused into one multiply-add, whatever `-march` allows, so a program prints the same numbers on every target (`docs/design-principles.cn.md` 11.5; arm64 always has FMA and Clang fuses by default). Only the tensor GEMM and unary units opt back in (`lib/tensor/CMakeLists.txt`); they fuse wherever the processor has FMA, so the x86-64 AVX2/AVX-512 units and the arm64 portable unit compute the same bits.

### No Python development layout

- If `lib/python/` cannot build `python.cmo`, it skips; when `CAMEL_PYTHON_DEV_AVAILABLE` is false, the root `CMakeLists.txt` does not add `lib/pyplot/`, avoiding a failing `find_package(Python3 REQUIRED)`.

## ONNX Runtime for `onnx::run` (`npm run fetch-ort`)

`onnx::run` hands a model to ONNX Runtime. The build neither compiles nor links it: `run` opens the shared library when it executes (`src/stdlib/onnx/ort_library.h`). So ONNX Runtime is not a CMake option, and a build without it succeeds everywhere; there `run` returns its error value ("onnx: cannot load libonnxruntime.so; tried ...") and the cases that need a runtime skip.

- **Getting it**: `npm run fetch-ort` downloads the one pinned release (`scripts/ort-release.json`: version, URL and SHA-256 per platform; Linux x64/arm64, Windows x64/arm64) from PyPI, where Microsoft publishes it, refuses it unless the SHA-256 matches, and extracts the shared library into `.cache/onnxruntime/`. Each download has five minutes and a run makes three tries; when all fail it names the URL and stops, and an archive downloaded some other way is handed over with `npm run fetch-ort -- --archive <file>`, checked against the same pinned SHA-256. It is the only step that downloads, and it runs only when you ask for it. Conan Center's `onnxruntime` is not used: its recipe builds a static library from source with Boost and Protobuf and no prebuilt binary matches this profile, and `run` loads a shared library.
- **Bundling**: `collect-out` (the end of `npm run build`) copies the fetched library into `out/<tag>/lib` (Windows: `onnxruntime.dll`; Linux: `libonnxruntime.so.1`), where `run` looks first. With nothing fetched, it falls back to the `onnxruntime` wheel of the Python interpreter on `VIRTUAL_ENV`, `CONDA_PREFIX` or `PATH`; with neither it prints a warning and the install carries no runtime.
- **Switching it off**: do not run `fetch-ort`, and do not have `onnxruntime` installed in the interpreters above. `out/latest/bin/camel` then runs as before.

## Interaction with the CMake cache

Booleans are cached. If `CAMEL_ENABLE_PYTHON` was turned off, re-enable it by:

- Passing `-DCAMEL_ENABLE_PYTHON=ON`, or  
- Setting `"ON"` in `.camel-opts.json`, or  
- Removing the `build/` tree (or your build directory) and reconfiguring.

Clearing or unsetting **`CAMEL_SKIP_PYTHON`** alone does **not** flip a cached `OFF` back to `ON`; use one of the steps above.

## The options are part of the build stamp, and `-NoBuild` refuses on a change

A build records two things in `out/<tag>/build-info.json`: the source-content fingerprint (which bytes
went into the install) and the **build options** (what configuration compiled them,
`scripts/common.js: buildOptions`). The option values come from `.camel-opts.json`, which is
git-ignored — no fingerprint covers it, so it is recorded separately.

Two builds of one tree that differ only in `ENABLE_FASTVM_JIT` are therefore two different installs:
the same source fingerprint, a different options fingerprint. `camel-remote.ps1 -NoBuild` (it runs
`scripts/build-info.js check` on the host) reuses an install only when both agree; when only the
options moved it prints the option that moved and refuses:

```
  build options that moved: 1
    ~ ENABLE_FASTVM_JIT: built OFF, a rebuild would use ON
```

Only what changes the artifact is recorded: the effective values of the `cmake/options.json` entries,
the two environment overrides `Options.cmake` honours (`CAMEL_TARGET_ARCH`, `CAMEL_SKIP_PYTHON`), the
platform (an `add_platform_option` value becomes a different macro per processor) and the compiler
selection. The build configuration (`config`) is in the stamp but not in the options hash:
`check --tag debug --config Debug` compares it, because out/debug belongs to `npm run debug` alone,
while out/latest holds Release *and* RelWithDebInfo and `-Tier debug -NoBuild` verifies without
building (passing `-Config Release` by default) — judging the configuration there would refuse a
correct install. Timestamps, absolute paths and the user name are out; ccache is out (a cache returns
the bytes it was given); the clang **version** is out, because probing it would make `-NoBuild` depend
on `PATH` and invalidate every install after a toolchain update (whether it should be, see
`internal/reviews/2026-11-04-should-the-compiler-version-invalidate-an-install.cn.md`).

## See also

- **`AGENTS.md`** (repo root): build commands, runtime env (`CAMEL_HOME`, etc.), logging — complements CMake options.
- **`docs/npm-scripts.md`**: `npm run config` and build scripts.
- **`docs/pypi-packaging.md`**: PyPI wheel layout vs SDK embedding (where strategies differ).
