include(${PROJECT_SOURCE_DIR}/cmake/camel_module.cmake)
add_camel_module(
  NAME tensor
  SOURCES
    attrs.cpp
    binary.cpp
    dtype.cpp
    fusion_group.cpp
    interop.cpp
    npy.cpp
    module.cpp
    tensor.cpp
    type.cpp
    kernels/conv.cpp
    kernels/cpu.cpp
    kernels/elementwise.cpp
    kernels/gradient.cpp
    kernels/gradient_generic.cpp
    kernels/gemm.cpp
    kernels/gemm_generic.cpp
    kernels/layout.cpp
    kernels/openblas_library.cpp
    kernels/parallel.cpp
    kernels/reduce.cpp
    kernels/unary_generic.cpp
    kernels/update.cpp
    kernels/update_generic.cpp
    ops/catalog.cpp
    ops/cost.cpp
    ops/binary_ops.cpp
    ops/creation_ops.cpp
    ops/elementwise_ops.cpp
    ops/gradient_ops.cpp
    ops/layout_ops.cpp
    ops/linalg_ops.cpp
    ops/op_def.cpp
    ops/op_stats.cpp
    ops/reduction_ops.cpp
    ops/registry.cpp
    ops/index_builder.cpp
    ops/indexing.cpp
    ops/semantics.cpp
    ops/support.cpp
    ops/utility_ops.cpp
    ops/vjp.cpp
    passes/fuse.cpp
    passes/index_eval.cpp
)

# The registration table, generated from the CAMEL_EXECUTOR_FACTORY macros in this directory
# by scripts/gen-registrations.mjs; the load entry calls it.
target_sources(tensor_cmo_objects PRIVATE registrations.gen.cpp)

# Contraction (a * b + c into one fused multiply-add) is off in the whole project (top-level
# CMakeLists.txt), the GEMM units included: matmul's canonical algorithm is a chain of fused
# multiply-adds in ascending k (design principles 7.1), and gemm_blocked.inl writes each one
# explicitly, so every unit computes the same bits, with or without FMA hardware.
#
# No unit of this module opts back in. The unary units (exp, tanh, sigmoid, gelu: bounded, not
# correctly rounded) used to be compiled with "-ffp-contract=on", on the argument that their
# declared error bounds cover the difference a fused multiply-add makes. The opt-in also makes the
# bits depend on the optimization level: -O0 does not contract and -O2 does, so the Debug build and
# the Release build of the same source printed different digests, and the entries that pin them
# could only agree with one of the two (`kernels` and `kernels_expanded` in
# test/plans/feat/modules/definitions.plan.toml, `gelu_grad.bits` in
# test/plans/feat/modules/tensor.plan.toml). Design principles 11.5 wants one source to print the
# same bytes in both builds, so the opt-in is gone: a unit that wants a fused multiply-add writes
# `std::fma` (gemm_blocked.inl does), and the fusion is then part of the source rather than of the
# flags. The correctly rounded operators among the unary ones (neg, abs, sqrt, rsqrt, relu) contain
# no multiply-add to contract either way.
#
# The portable unit (kernels/gradient_generic.cpp) never took the opt-in: it is the one
# `--tensor-isa generic` selects, so its bits have to be the same on every machine, and contraction
# is the one thing that would make them depend on the target -- the arm64 baseline has an FMA
# instruction and the x86-64 baseline does not.

# x86-64: add AVX2+FMA and AVX-512F GEMM and unary units, selected at runtime after a CPU check.
if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|amd64|X86_64")
  target_sources(tensor_cmo_objects PRIVATE
    kernels/gemm_avx2.cpp kernels/gemm_avx512.cpp kernels/unary_avx2.cpp kernels/unary_avx512.cpp
    kernels/update_avx2.cpp kernels/gradient_avx2.cpp)
  set_source_files_properties(kernels/gemm_avx2.cpp
    PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
  set_source_files_properties(kernels/unary_avx2.cpp
    PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
  set_source_files_properties(kernels/gemm_avx512.cpp
    PROPERTIES COMPILE_OPTIONS "-mavx512f;-mavx2;-mfma")
  set_source_files_properties(kernels/unary_avx512.cpp
    PROPERTIES COMPILE_OPTIONS "-mavx512f;-mavx2;-mfma")
  # The fused update is the one per-ISA unit whose arithmetic must stay rounded as written: its
  # values are the bits the scalar loop it replaced produced, so it is compiled with the project's
  # -ffp-contract=off like every other unit.
  set_source_files_properties(kernels/update_avx2.cpp
    PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
  # The fused GELU gradient carries the same rule as the unary units it shares its tangent with:
  # no contraction opt-in, so its bits do not depend on the optimization level or on the FMA
  # hardware (the pragmas in gradient_loops.inl that opted the polynomial and the slope back out
  # are now redundant but harmless).
  set_source_files_properties(kernels/gradient_avx2.cpp
    PROPERTIES COMPILE_OPTIONS "-mavx2;-mfma")
  target_compile_definitions(tensor_cmo_objects PRIVATE CAMEL_TENSOR_HAS_AVX2_UNIT=1)
endif()

# The GEMM library arm is opened at run time (kernels/openblas_library.cpp): no CBLAS is found,
# included or linked at build time, so a build without cblas.h and a build with one produce the
# same binary. What the run opened, and the kernel it fell back to, is printed once per run as
# `TENSOR_GEMM {...}` (kernels/gemm.cpp).

