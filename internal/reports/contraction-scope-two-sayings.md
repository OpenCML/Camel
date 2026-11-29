# Two sayings about what `-ffp-contract` covers, and when each was said

Both sides are quoted as they stand. Nothing here decides between them.

## Side one: the design page

`docs/design/op-semantics/README.cn.md`, the bullet that starts "**GEMM 打开了收缩。**":

> **GEMM 打开了收缩。** 全项目以 `-ffp-contract=off` 编译，但张量的 GEMM 与一元运算单元"opt back
> in"：`gemm_generic.cpp`、`unary_generic.cpp` 用 `-ffp-contract=on`，AVX2/AVX-512 单元用 `-mfma
> -ffp-contract=on`；注释说没有 FMA 的 x86-64 上通用单元"rounds twice"【读码：`CMakeLists.txt:48-54`、
> `lib/tensor/CMakeLists.txt`（`6bf31d1f` 时如此；今日该文件在 `src/stdlib/tensor/CMakeLists.txt`，
> 其正文说收缩在全项目关闭，本条据此需复核）】。也就是说**今天 CPU 的 `matmul` 在不同的处理器上已经
> 可能不逐位相同**。GEMM 是 Goto 式分块（KC 深度的块）【读码：`lib/tensor/kernels/gemm_blocked.inl#matmul`】；

The page's own preamble says its file and line citations are as of commit `6bf31d1f`.

## Side two: the file as it stands

`src/stdlib/tensor/CMakeLists.txt`, the comment block that closes just above
`set_source_files_properties(kernels/unary_generic.cpp …)`:

> # Contraction (a * b + c into one fused multiply-add) is off in the whole project (top-level
> # CMakeLists.txt), the GEMM units included: matmul's canonical algorithm is a chain of fused
> # multiply-adds in ascending k (design principles 7.1), and gemm_blocked.inl writes each one
> # explicitly, so every unit computes the same bits, with or without FMA hardware.
> # The unary units (exp, tanh, sigmoid, gelu: bounded, not correctly rounded) are compiled with
> # contraction on: their polynomials may then round differently on processors with and without
> # FMA, within the functions' declared error bounds; the correctly rounded operators among them
> # (neg, abs, sqrt, rsqrt, relu) contain no multiply-add to contract.

## What the two do and do not disagree about

They agree on the unary units: contraction on, `unary_generic.cpp`, differently rounded on FMA and
non-FMA hardware within declared error bounds.

They differ on **the GEMM units**. Side one says the GEMM units opt back in (`-ffp-contract=on`,
`-mfma` on AVX2/AVX-512) and concludes that today's CPU `matmul` may already not be bit-identical
across processors. Side two says contraction is off in the whole project, **the GEMM units
included**, and that every unit computes the same bits with or without FMA hardware.

The consequence is not a matter of wording: side one's next sentence about `matmul` follows from its
reading of the GEMM units, and side two exists precisely to deny that reading.

## The question

Which is true of the tree today — do the GEMM units compile with contraction on, or off?

The two materials are not the same age. The design page states its citations are as of `6bf31d1f`;
the comment in `src/stdlib/tensor/CMakeLists.txt` is whatever the file says now. So the likeliest
reading is that **they describe the contraction scope at different times**, and the rule changed in
between; the other reading is that one of them is wrong about its own time. Which of the two holds,
and whether the design page's `matmul` sentence is still the design's position, is the author's to
say.

Not proposed here: neither the page nor the comment is changed, and no build flag is touched.