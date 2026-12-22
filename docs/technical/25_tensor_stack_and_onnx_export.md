# Tensor Stack, Graph Optimization, and ONNX Export

This document is the design record for turning Camel's `tensor`/`nn` modules
into a stack that can run standard small models (MLP, LeNet-class CNN, GRU,
Transformer block), optimize them at the graph level, export them to ONNX, and
be benchmarked against PyTorch and TensorFlow.

## 1. Experiment Shape

The evaluation compares the same models under these configurations:

| Configuration | What it measures |
|---|---|
| Camel native (`std::nvm`, `std::fvm`, `std::jit`) | Camel's own runtime with its own kernels |
| Camel -> ONNX -> ONNX Runtime | Camel as a graph front end on a shared kernel backend |
| PyTorch eager / `torch.compile` | Reference eager and compiled front ends |
| PyTorch -> ONNX -> ONNX Runtime | Tracing-based export on the same backend |
| TensorFlow eager / `tf.function` (+XLA) | Second reference framework |
| TensorFlow -> ONNX -> ONNX Runtime | Second tracing-based export on the same backend |

Holding the backend fixed (ONNX Runtime) isolates front-end costs: graph
capture, optimization, and export. The native configuration measures how far
Camel's own kernels are from a production BLAS-backed stack.

## 2. Primary Structural Contradiction

The shape this page replaces: four unrelated places answering questions about
one tensor operator. One record now carries them all -- the type rule, the
kernel, the reverse rule, the traits, the core semantics and the index
semantics -- `OpDef`, `src/stdlib/tensor/ops/op_def.h#OpDef`; the ONNX mapping and
the higher-order derivative rules remain outside it
(`src/stdlib/onnx/lowering.cpp#lowerLinear`, `src/stdlib/rulesets/jvp.cml`).

1. `getTensorOperatorGroups()` declares type resolvers. Most operators appear
   twice (symbol group `__add__` and named group `add`) with copy-pasted lambdas.
2. `getTensorOpsMap()` binds the URI suffix to the kernel entry point.
3. `nn::VjpRegistry` binds the URI to a backward rule, in another module.
4. Nothing records how an operator maps to an export target or whether it is
   pure, elementwise, or fusible.

The kernels themselves are written against a type-erased element API
(`getAsDouble` / `setFromDouble`) that re-dispatches on dtype for every element,
and the static `TensorType` is always `Dynamic(Float32)`: dtype is dropped and
shape is never inferred.

Adding operators, optimizations, or an exporter on top of this would multiply
the scattering. The redesign therefore starts by giving every tensor operator
one definition.

## 3. Target Architecture

```text
            +-----------------------------------------------+
  modules/  |  onnx module: model(fn, x) -> save<out: path>  |
            |  partial evaluator + lowering table (by URI)  |
            |  + protobuf writer                            |
            +-----------------------+-----------------------+
                                    | reads OpDef.infer / traits,
                                    | runs OpDef.kernel on constants
            +-----------------------v-----------------------+
            |  OpDef registry (tensor module, nn adds defs) |
            |  signature | infer | kernel | vjp | traits    |
            +-----+-----------------+----------------+------+
                  | generates       | registers      | registers
     OperatorGroups + executor map  | VJP rules      | core OperatorTraits
                  |                 |                |
            +-----v-----------------v--+   +---------v---------------------+
            |  kernel layer            |   |  core: OperatorTraits registry |
            |  typed loops, broadcast, |   |  generic passes: const-fold,   |
            |  parallel_for, GEMM      |   |  CSE, DCE; module pass registry|
            |  (builtin | CBLAS)       |   +--------------------------------+
            +--------------------------+
```

### 3.1 Kernel layer (`lib/tensor/kernels/`)

- Dtype dispatch happens once per operator call and selects a typed inner loop
  (`float`, `double`, `int32_t`, `int64_t`, `bool`). No per-element dispatch.
- Elementwise binary operators follow NumPy broadcasting. A shared broadcast
  iterator computes output shape and input strides once.
- `parallel_for(range, grain, fn)` is the only threading primitive kernels use.
  It is backed by one process-wide worker pool of its own
  (the tensor module's; no external task-graph dependency).
- The run's thread count is one budget, `-t` (or the hardware concurrency
  without it), and it is spent in one place at a time: the pool for elementwise
  ranges, reductions and the canonical GEMM's row blocks, and the library's own
  pool for a library GEMM that is the whole work. A library call inside a
  parallel region, or inside a batch loop that splits over the pool, takes one
  thread, because the pool already spends the budget there. The two numbers
  `num_threads()` and `gemm_threads()` say which of the two a product got, and
  the curve behind the split is in section 6, "The library GEMM's thread
  budget".
- GEMM is a single interface, `gemm<T>(transA, transB, M, N, K, alpha, A, lda,
  B, ldb, beta, C, ldc)`, with two backends:
  - `builtin`: cache-blocked, packed, compiler-vectorized, parallel over row
    blocks. Always available, no external dependency.
  - `cblas`: forwards to `cblas_sgemm`. The CMake option `CAMEL_TENSOR_BLAS`
    is on by default; configure turns it into the library when `find_package(BLAS)`
    or the explicit OpenBLAS/MKL search finds a CBLAS, and otherwise keeps the
    builtin (the configure output says which). A BLAS orders
    the accumulation its own way, so it does not follow matmul's canonical
    algorithm (design principles 7.1). Per 7.3 it is available by default for
    an f32 matmul; the graph keeps `tensor:matmul` and `tensor::fuse` records
    the choice as the node's `tensor.kernel` attribute (`"library"` or
    `"canonical"`; safe mode and `#strict` nodes are canonical). The operator
    never changes (design principles 9.6). The library path keeps the canonical
    kernel below 2^30 multiply-adds per call: paired measurements put its
    advantage only on the large 2-D products, while a batched attention product
    is faster canonical (the threshold and its numbers are in `gemm.cpp`). The
    same choice reaches `matmul_grad_lhs` / `matmul_grad_rhs`: the VJP carries
    the forward node's `tensor.kernel` to the gradient nodes, so a `linear`
    records it too and its backward matmuls use the library above the threshold.
- Convolution is im2col + GEMM. Pooling, normalization, and reductions are
  typed loops over contiguous NCHW buffers.

Tensors stay contiguous and row-major. `reshape` (and `flatten`, `unsqueeze`,
`squeeze` through it) returns a view: a tensor with its own shape that reads
another tensor's buffer and keeps that owner alive as its one GC reference.
Tensors are never written after they are built, so the sharing is
unobservable, and a view is still contiguous, so kernels need not know about
it. Strided views are out of scope; `transpose`/`permute`/`slice` materialize.

### 3.2 Operator definitions (`lib/tensor/ops/`)

Every operator is one `OpDef` value:

```cpp
struct OpDef {
    std::string_view name;                  // "matmul"; also the URI suffix
    std::vector<std::string_view> aliases;  // extra export names, e.g. "__mat__"
    OpSignature signature;                  // parameter kinds and names
    InferFn infer;                          // static result type (dtype + shape)
    operator_t kernel;                      // runtime entry point
    nn::BuiltinVjpRule vjp = nullptr;       // optional backward rule
    OpTraits traits;                        // pure, elementwise, fusion class
};
```

Everything else is derived from the table, so no operator is declared twice:

- `OperatorGroup`s (one resolver built from `signature` + `infer`, exported under
  the name and every alias),
- the executor's URI -> kernel map,
- VJP registrations (the `nn` module consumes the table instead of maintaining
  its own URI list),
- core `OperatorTraits` registrations.

Backend lowerings are deliberately not a field of `OpDef`: each backend owns a
table keyed by operator URI (section 3.6), so operators stay independent of
export targets and a backend's table doubles as its capability registry.

`nn` operators (`conv2d`, `embedding`, pooling, normalization) are defined as
`OpDef`s in the `nn` module and registered into the same registry.

### 3.3 Static tensor types

`TensorType` carries a dtype and an optional shape. A shape is a list of
dimensions, where each dimension is either a known extent or unknown (`?`).
An unknown rank is represented by an absent shape.

- Every `OpDef::infer` computes the result dtype, which is the one element type its operands
  state (two different ones match no arm, design principles 5.1), and propagates shape where
  inputs are known: broadcasting, matmul contraction, reductions, convolution and pooling
  arithmetic.
- A shape conflict that is certain at compile time is a semantic diagnostic
  (`SemanticDiag::DimensionMismatch`, carrying the operator and both shapes). Unknown
  dimensions never produce errors; they fall back to runtime checks.
- Runtime shape errors use `RuntimeDiag::DimensionMismatch` instead of
  generic `RuntimeError` strings.

#### Shapes written in a program

A program writes a tensor type as `f32[2, 3]`: the element type
(`f32`, `f64`, `i32`, `i64`, `bool`), then the shape. Either part may be left
out (`f32[...]`, `f32[3]`), and an extent written `?` is unknown
(`f32[?, 3]`).
A declared shape is checked at compile time wherever the value's type is at
least as exact: at a call, at a `return` against the declared return type, in
the operators of the body.

A shape may also name its extents (design principles 5.4). The first appearance in
a parameter type binds the name, and later occurrences write it plainly:

```camel
func dense(x: f32[n, 3], w: f32[3, k]) => f32[n, k]
```

The extents of a type are linear forms over those names: a name, an integer
constant, and sums of those, so `n`, `n + 1` and `2 * n` are compared by value.
Anything else (`n * m`, `n / 2`) is unknown, never an error. A name that only the
return type writes is an error (`DimensionNameNotBound`), and so is a second binding
of one name (`DimensionNameAlreadyBound`). At a call the names are bound from the
arguments
whose extents are known; a contradicting extent is `DimensionMismatch`. An
argument whose extent is unknown at compile time is accepted, and the call passes
it through the checked conversion to the refined parameter type, so the extent is
checked where the call runs, exactly as `as` does; the returned value is checked
the same way against the refined return type. The names are only a compile-time
matter: the function still has one graph and no instance carries an extent.

What inference derives without help, besides the propagation listed above:

- a shape literal: `zeros::<f32>([2, 3])`, `reshape<[3, 2]>(x)`, `reshape<[-1]>(x)` of
  a tensor whose extents are all known;
- the shape operators of a tensor whose type carries the shape: `shape(x)`,
  `dim(x, k)` and `numel(x)` are constants where they are passed on, so
  `reshape<shape(x)>(y)`, `zeros::<f32>(shape(x))` and `ones::<f32>([dim<1>(x)])` have static
  shapes;
- a shape written in place with a computed extent: `zeros::<f32>([n, 3])` and
  `reshape<[n, 3]>(x)` are `[?, 3]`. When every extent of the input is known and
  one extent of the target is computed, that extent is the only value that
  fits (`reshape<[n, 3]>(y)` of a `[6]` tensor is `[2, 3]`; any other `n` is
  reshape's error when it runs);
- tuples, structs, branches whose arms agree, and recursive functions whose
  declared types carry the shapes.

#### When you need `as`

`e as f32[...]` is a checked conversion: the compiler refuses it when the two
types already contradict each other, and otherwise the element type and the
shape are checked when the conversion runs. A failure stops the program at the
conversion and names both sides (`conversion to 'float32[4]' failed:
the tensor has shape [6]`). Nothing else converts or checks implicitly: a type
that leaves open what a declared type fixes is refused with
`ArgumentNeedsConversion` or `ReturnNeedsConversion`, which name the argument
(or the element of a tuple or struct), both types, and the conversion to write.

The cases where the shape is knowledge of the run, so that `as` is the answer:

| Case | Example |
|---|---|
| A tensor read from outside the program | `load_npy::<f32>(path) as f32[3, 3]` (the call declares the element type, the `as` the shape) |
| A result that a function declares as plain `Tensor` (the declaration is what callers see, whatever the body computes); declaring the shape is the alternative | `let t = g(x)` ... `h(t as f32[3])` |
| A slice or index with computed bounds | `slice(x, 0, i, i + 1) as f32[1, 3]` |
| A reduction with a computed axis, a reshape whose target is computed as a whole or has two computed extents, a computed extent itself | `reshape(x, [n, 3]) as f32[2, 3]` when `x` is `[?, 3]` |
| A shape in which more than one extent is indexed out of a shape or computed by arithmetic, even from constants (such expressions are folded by `std::opt`, after types are checked) | `reshape(x, [shape(x)[1], shape(x)[0]]) as f32[3, 2]` |
| The end of a recursion over a shrinking tensor | `if n <= 1 then x as f32[1] else ...` |
| Branch arms of different extents (they join to `?`) | `(if c then a else b) as f32[3]` |
| The value read from a `var` variable (a variable has the widened type `Tensor` of its first value, so that later assignments may change the shape) | `(s as f32[3]) + x` |

A `var` parameter takes the variable itself, so no conversion applies to its
argument: declare the `var` parameter with the variable's type (`var s:
Tensor`) and convert the value where it is read.

### 3.4 Operator traits and generic graph passes (core)

`camel::core::OperatorTable` (`kernel/include/camel/core/operator_table.h`)
maps operator URIs to traits: `pure` (no side effects, no hidden state) and
`elementwise`. The builtin table registers its pure operators (`op/*` except the
in-place assignment family, and the non-mutating string/array helpers); the
tensor `OpRegistry` mirrors every `OpDef`'s traits. Unregistered operators are
treated as effectful.

Generic passes (`lib/std/cxx/opt/generic/`) use only traits, never module
knowledge:

- `std::cxx::fold` evaluates pure operators whose inputs are all static DATA
  nodes through the regular kernels and materializes the result as a static
  value. Kernel failures are left for runtime to report.
- `std::cxx::cse` merges pure operator nodes with the same URI, type, and inputs,
  after merging equal scalar constants (value numbering), but only within the
  same branch-arm region and never onto a node downstream of the replaced one.
- `std::cxx::dce` removes value-only nodes (pure operators, static data,
  CAST/COPY/ACCS/FILL) that have no value users.

Ordering rule shared by all three: in `sync` code every call sits on a control
chain, and a pure node on that chain still orders its dependents after the
effects before it. When a node is replaced, *all* of its users (value and
control) therefore inherit its control predecessors; nodes that anchor the graph
(exit, output, return, entry, branch-arm heads and tails) are never rewritten.
A sweep over every test case with `fold cse dce` enabled matches the unoptimized
output (the only differences are three unseeded random nn cases that differ
between plain runs too).

Write rule shared by `fold` and `cse`: a node passed to a `var` parameter is not
one value. It is an object an operator changes in place (a module operator with a
`var` parameter; no built-in or standard-library operator does that since design
principles 11.3). `isWrittenInPlace`
(`kernel/include/camel/runtime/draft_writes.h`) answers this from the callee's
signature (operator overload, FUNC target, CALL callee type), through GATEs. A
written node is never replaced by a constant or by another node, a tuple
projection is not forwarded out of a written FILL, a written constant has no
static value, and `cse` merges neither a written node nor an expression that
reads one. A `var` of the program is not such a node: it is a name for
successive values, and `cse` treats those values like any other.

### 3.5 Module-contributed passes

`registerModulePass(path, factory)` (`kernel/include/camel/execute/pass/base.h`) lets a
loaded module add a scoped pass; `findPassFactory` resolves it after the static
`std` scope, and the "pass not found" listing includes module passes. A pass
name `<module>::<pass>` that is not known when the names are checked
(`requireKnownPasses`) loads `<module>` first, so a program need not import a
module to use its pass (see `27_entry_parameters_and_pure_export.md`). The tensor
module contributes `tensor::fuse`:

- It writes implementation choices on the nodes and changes no operator (design
  principles 9.6): `tensor.kernel` on every `matmul` (`"library"` when the 7.3
  rule permits the CPU library GEMM, `"canonical"` in safe mode or on a
  `#strict` node), and `tensor.fusion` (`"linear"` / `"linear_relu"`) on the
  nodes of `x @ w + b` and `relu(x @ w + b)` when the product has no other
  reader, so a backend can run the group as one kernel while the graph keeps
  `matmul`/`add`/`relu`.
- The matmul kernel reads its own key through `ArgsView::attrs` (the scheduler
  hands every operator the attribute set of the node it runs); the core
  registers no key and reads none.
- ONNX and Tiles therefore see the program's operators: the exporter needs no
  lowering for a fused form, and a fused group is eligible for a Tiles region
  like the unfused one.
- The graph keeps the composition's derivative rules (matmul, add, relu), so
  fused training graphs differentiate like the patterns they replace.

### 3.6 ONNX export (`lib/onnx/`)

Export starts by making a model and writing it, not by tracing:

```camel
import { model, save } from onnx
model<dynamic_axes: axes>((x: Tensor): Tensor => forward<model>(x), example_x)->save<out: 'model.onnx'>
```

(`export` is a Camel keyword, hence the pass name `export_model`; a model is made and saved with
`model` and `save`.) The file the model is written to is `save`'s `with` argument — a runtime value,
so the call gives it by name. The first argument of `model` is a function value: a runtime graph
(`GCGraph`) plus its closure. The exporter
partially evaluates that graph, demand-driven from its return value, with the
parameter bound to a symbolic tensor carrying `example_x`'s dtype and shape.
Every node evaluates to either a constant or a symbolic tensor:

- Nodes whose inputs are all constants run concretely through the same kernels
  the VMs use (`ExecutorManager::find(uri)`), so closure-captured weights,
  hyper-parameters, `shape(x)` arithmetic, struct field access, and helper
  calls fold away. Constant tensors that reach the ONNX graph become
  initializers named after the struct field they came from.
- Operators with a symbolic input are lowered through the backend's lowering
  table (`lowering.h`/`lowering.cpp`, keyed by URI and minimum opset). Result
  dtype and shape come from the operator's `OpDef::infer` with constant
  arguments supplied, so the emitted graph carries full shape information.
  Operand dtypes are emitted in that one element type, the same answer the operator's own
  inference gives (ONNX requires equal input types and Camel has no implicit conversion
  between numeric types).
- `tensor:take` lowers to `Gather(axis = 0)`; constant `int[]` indices become an i64 initializer
  (the same mapping `nn:embedding` uses). `take`'s reverse is the internal `tensor:take_grad`,
  which has no ONNX lowering.
- A conversion, a copy, a construction and a member read (`:op/cast`, `:op/copy`, `:op/fill`,
  `:op/access`, `:op/access_key`) are not in that table, and must not be put in it. A tuple or a
  struct is an export-time aggregate with no ONNX value of its own (`onnx/value.h`), so reading a
  member out of one, or making one from a template, chooses or assembles the ONNX values that
  already exist; a node for it would stand for a value ONNX does not have, and a lowering that
  emitted one over a tensor would read the wrong thing while the model still type-checks. They are
  read by the operation the node names, both writings alike
  (`camel/execute/shaped_operators.h`): a member read of an aggregate is that element (of a
  constant tuple or struct, the element's constant); a construction is the aggregate of its
  template and its fields, and an array of model-dependent elements is a `Concat` of them; a
  conversion between two structs of one layout is the same aggregate under the target type, a
  conversion of a model-dependent number is ONNX `Cast`, and one whose asserted shape or element
  type the export cannot prove is refused rather than left out; a copy is its source.
  `:op/access_key` names a struct field, so it has no ONNX node to be at any opset.
- `FUNC` and `CALL` nodes are inlined. Recursion driven by constants (for
  example the GRU time-step loop) unrolls. A recursion whose depth depends on
  the model input is exported as ONNX `Loop`s when it is a loop: a tail
  recursion (one `Loop` over the arguments that change) or a linear recursion
  (paired `Loop`s, which is also how the gradient of a loop is exported);
  everything else is refused with a located diagnostic. Accepted class, in
  one statement: a tail recursion whose changing arguments are tensors and
  scalars of fixed dtype and shape, or tuples and structs of them (a tuple or
  struct argument is carried leaf by leaf, so its leaves must keep their dtype
  and shape), and whose result is a tensor, a scalar
  (float, int, bool) or a tuple or struct of these, nested, each leaf a
  carried value, a value computed from them where the recursion returns, or
  a constant (an integer counter is an int64 output); and, for the gradient,
  `with_grad` of a loss computed from that result when ONE if / else
  decides the recursion. The full statement, the refusals and the tests are
  in `26_autodiff_as_graph_rewrite.md` section 7 ("Tail recursion of dynamic
  depth is an ONNX Loop", "Linear recursion").
- Symbolic values have a form: a tensor, a Camel scalar (rank-0 ONNX
  tensor), or an `int[]` (1-D int64 tensor, e.g. `shape(x)` with a dynamic
  batch). The lowering table also covers builtin scalar arithmetic,
  comparisons and conversions (`:op/add_l`, `:op/gt_d`, `:op/ltod`, ...),
  `math:sqrt`, array indexing, element reads (`t[i]`), and full reductions,
  so conditions and shape arithmetic that depend on the input can be
  exported.
- `PICK` with a constant condition select their arm, using the VMs'
  selection rule. An if-then-else on a condition computed from the input
  becomes an ONNX `If`; each arm is emitted into its own subgraph (values first
  computed inside an arm stay in that arm). Matches on input-dependent values
  are rejected.
- `model<dynamic_axes: axes>(fn, x)->save<out: path>` leaves input axes dynamic (axis 0
  is named `batch`). `shape(x)` then becomes `Shape`, but its statically known
  entries are tracked, so `shape(x)[3]` still folds and only the dynamic
  extent flows through `Gather`/`Concat`; `zeros::<f32>(shape)` becomes
  `ConstantOfShape` and `reshape` takes the computed shape. All four benchmark
  models export with a dynamic batch and match the reference at batch sizes
  64/32/8 and 5.
- The emitter merges structurally identical nodes (same operator, inputs and
  attributes) per scope; every emitted operator is deterministic, so this is
  plain CSE (it removes the per-step `Shape` of the unrolled GRU).
- Impure operators (`OpTraits::pure == false`, e.g. `randn`) are rejected even
  with constant arguments. Operators without a lowering are rejected with their
  URI and the opset. Values that depend on the input may not be stored in
  tuples, structs, arrays, or closures.
- Only data dependencies are followed; control-only (`SYNC`) ordering has no
  ONNX counterpart.
- Constants produced during export are rooted (`mm::RootHandle`) until the
  model is written, because an allocation failure may run a non-moving
  collection.
- The model is written with a minimal protobuf wire-format writer
  (`proto/onnx_writer.*`, ONNX `ModelProto`, IR 8, opset 17). No protobuf
  library dependency, so Windows builds are unaffected.
- `LoweringRegistry::supported(opset)` lists what the backend can express at an
  opset, and `onnx.supported_operators()` exposes it to Camel programs. That
  per-operator capability table is what the paper's ORT_007 exemplar needs.
- Node attributes are choices (design principles 9.6), so the export carries
  each one or refuses it -- it never drops one. ONNX has no node attribute a
  target would read, so `ModelProto.metadata_props` holds them: one
  `camel.node.<n>` entry per node that carries anything, naming the graph, node,
  operator, `attrs="..."` (the node attribute set) and `numeric="..."` (its
  permission column), with the source position. The fates
  (`camel/core/node_attrs.h`) are:
  - carried: `tensor.kernel=library`, `tensor.fusion=linear|linear_relu`,
    `on=("std.host", 0)|("tiles.gpu", 0)`, `independent`, and every numeric permission;
  - refused, naming the attribute, the node and the reason in the diagnostic:
    `tensor.kernel=canonical` (what `tensor::fuse safe_fp=true` records) and
    `strict`; also any key the table does not classify.
  The licence is why the first group is allowed and the second is not: a
  `library` kernel is permitted to reassociate (design principles 7.3 grants
  `reassociate` by default), and the export's MatMul -- whose kernel the target
  picks -- stays inside that licence; a `canonical` choice is a promise about
  the accumulation order that an ONNX model cannot keep, and `strict` promises
  canonical arithmetic with no permission at all (7.4), so the export refuses
  instead of producing a model that computes something else. `tensor.fusion`
  records a group ONNX has no marker for: the operators stay the program's and
  the target may fuse them. The place carried by `on` is a request the session's
  execution providers decide on, not a guarantee.
- The same table classifies each attribute for the interpreter, both dumps and
  Tiles. `camel inspect --attrs` prints it and exits 1 when a loaded module
  interns a key with no row; the exporter and the Tiles compiler refuse an
  unclassified attribute by name, and Tiles reads the effective permission set
  (`effectivePermissions`), so `#strict` revokes the defaults there too. This is
  the class guard: an attribute a pass writes cannot reach a consumer that
  silently ignores it. Interning a key and classifying it are two steps of one
  change: the row is the one in `src/kernel/core/node_attrs.cpp`, and until it is
  there a program that writes the attribute prints `UNCLASSIFIED ATTRIBUTE
  "<key>"` and `feat.modules`' `inspect_attribute_fates` fails -- a table missing
  a key is exactly what that test exists to notice.

Export covers inference graphs. Training steps -- `with_grad` plus `sgd` -- are
not exported.

### 3.7 Tensor I/O

`tensor.load_npy::<T>(path)` and `tensor.save_npy(t, path)` read and write NumPy
`.npy` files. The load declares the element type of the array it reads -- written
at the call or taken from the type of the position the call stands in -- and a
file of another element type is a fault at the call, never a conversion (design
principles 5.1, 5.5). Benchmarks use them to share identical weights and inputs across
Camel, PyTorch, and TensorFlow, and tests use them to compare exported-model
outputs against Camel's own execution.

## 4. Operator Coverage

Driven by the four benchmark models:

| Group | Operators |
|---|---|
| Elementwise | add, subtract, multiply, divide, pow, neg, abs, sqrt, rsqrt, exp, log, relu, gelu, sigmoid, tanh, where, cast |
| Reduction | sum, mean, max, min, argmax, argmin (all with `axis` and `keepdims`) |
| Linear algebra | matmul (batched, broadcasting), linear (matmul + bias) |
| Shape | reshape, flatten, transpose/permute, concat, slice, squeeze/unsqueeze |
| Indexing | take (first-dimension rows; ONNX `Gather` on axis 0) |
| NN | softmax, log_softmax (any axis), conv2d (stride and padding as `with` parameters), max_pool2d, avg_pool2d (kernel, stride and padding as `with` parameters), layer_norm, batch_norm (inference), dropout (identity at inference), embedding |
| Recurrent | expressed in Camel from the primitives above (GRU cell as a function), not as a fused op |

## 5. Benchmark Harness (`benchmarks/`)

- One directory per model with `model.cml`, `model_torch.py`, `model_tf.py`.
- `benchmarks/common/weights.py` generates deterministic weights and inputs as
  `.npy`; all three implementations load the same files.
- `benchmarks/run.py` runs every configuration from section 1 with fixed thread
  count, warmup, and repetition settings; it checks numerical agreement first,
  then records compile/export time, warmup time, steady-state latency,
  throughput, and peak RSS to CSV.
- The harness never contributes kernels or model logic; it only drives the
  implementations and records results.

## 6. Landed: Foundation (step 1)

Implemented in `lib/tensor/`:

| Path | Responsibility |
|---|---|
| `dtype.h/.cpp` | storage dtypes (float32, int64, bool), element-type helpers, `dispatchDType` |
| `tensor.h/.cpp` | `TensorObject`, `ShapeError` |
| `interop.h/.cpp` | scalar/array/shape/DLPack conversions |
| `type.h/.cpp` | interned `TensorType` with optional dtype and partially known shape |
| `kernels/` | `parallelFor`, broadcasting elementwise, reductions/normalization, layout, GEMM |
| `ops/` | `OpDef`, `OpRegistry`, and the operator catalog (one file per family) |

Decisions recorded here because they change semantics outside the module:

- **Composite flag invariant (core).** `registerOtherType` rejects the
  `Composite` flag. Code that sees `Composite` casts to `CompositeType`, which an
  Other type never is; Tensor and Parameter previously carried the flag and only
  worked because vtable slots happened to line up. `Type::assignableFrom` now
  dispatches Other types before composite types.
- **`Type::unify` (core).** Branch joins use the least common type instead of
  requiring equality. The default keeps the old behavior (equal or error);
  `TensorType` widens disagreeing facts to unknown.
- **`Type::widened` (core).** A `var` binding takes the widened type of its
  initializer, and `:op/assn` accepts any value assignable to the target. For
  tensors the widened type is plain `Tensor`, so a variable initialized with a
  `[2, 1]` tensor can later hold any tensor.
- **Runtime shape errors** use `RuntimeDiag::DimensionMismatch`
  ("Tensor shape mismatch in '<op>': <detail>") instead of generic runtime errors.
- **GEMM dispatch.** The builtin GEMM is compiled twice (portable, AVX2+FMA) and
  selected by a runtime CPU check, so portable builds still use wide vectors.
  `CAMEL_TENSOR_BLAS` is on by default and adds a system CBLAS when one is found;
  a build without one keeps the builtin and still compiles and passes the same
  programs. A matmul runs on the library when its node's
  `tensor.kernel` attribute says so, which `tensor::fuse` writes under the 7.3
  rule (default mode; safe mode withholds it). The operator is still `matmul`.
  The library's own pool is one thread per call, and the tensor pool spends the
  run's budget in one place: a product that is the whole work splits its output
  rows over the pool (one library call per chunk), while a library call inside a
  batch loop that already splits over the pool takes one thread, so the budget is
  never multiplied (section 6, "The library GEMM's thread budget", has the
  measured curve). The pass marks
  `tensor:matmul` and `tensor:linear`; the VJP carries that choice to
  `matmul_grad_lhs` / `matmul_grad_rhs` when autodiff creates them, so backward
  matmuls take the same path. Below 2^30 multiply-adds per call the library path
  runs the canonical kernel, so the small batched attention products stay
  canonical while the large projection gradients use the library.
- **Operator semantics generalized** (all within the previous behavior for the
  old supported cases): arithmetic and comparison broadcast fully; matmul
  supports batched and vector operands; reductions take any axis and optional
  `keepdims` and keep the input dtype; softmax takes any axis; transpose swaps
  the last two axes of any tensor of rank >= 2.

Measured on the development container (4 cores): 512x512 float32 matmul went
from about 1 GFLOP/s (per-element dtype dispatch) to 52 GFLOP/s with the
portable kernel and 160 GFLOP/s with the AVX2+FMA kernel.

Not yet done in step 1: compile-time shape conflicts are reported as overload
rejections (`NoMatchingFunction` listing the refined argument types) rather than
as a dedicated semantic diagnostic, because `FuncTypeResolver` cannot carry a
rejection reason. That resolver extension is part of step 2.

### Step 2 progress: spatial operators and `.npy` I/O

- `kernels/conv.*`: conv2d as im2col + GEMM with stride and padding, its input,
  kernel, and bias gradients (col2im), max/average pooling with gradients, and
  inference batch normalization. Verified against PyTorch through committed
  fixtures (`test/cases/modules/nn/fixtures/spatial`, regenerated by
  `generate.py`).
- The nn module's tensor computations (conv2d family, pooling, batch_norm,
  embedding, softmax cross-entropy) are now OpDefs registered under the `nn`
  protocol; only the Parameter/training operators (`parameter`, `value`,
  `grad`, `sgd`, `vjp`, ...) keep hand-written groups,
  because they operate on Parameter objects and graphs, not tensors. The
  conv2d VJP forwards stride and padding; pooling has VJP rules.
- **The window is a compile-time parameter of the call**, written in angle brackets
  (`conv2d<2, 1>(x, w, b)`, `max_pool2d<2, 2, 0>(x)`), so the type a call reads states
  the shape the window gives and the graph records the window as the node's operand
  (a `with` argument, which is a `context` edge). Every window value is required: a
  call writes all of them. A node a pass builds may leave them out, and then means
  stride 1, no padding, and a pooling stride equal to the kernel. One limitation is
  known and not yet closed: a window written as a value the compiler cannot fold
  (`conv2d<len(x) / 3, 0>`) is **not** refused when the call is compiled -- the result
  type states no extents and the kernel faults at run time -- so "the shape is in the
  type" holds for a literal window only.
- **A law names one window.** A rule's right side can only pass angle-bracket
  arguments that are constants of the rule's own graph: `transforms/rule_expand.cpp`
  refuses a right side that passes a context argument the rule does not carry ("the
  rule's right side passes a context argument it does not carry"). Every law that
  mentions a convolution or a pooling therefore fixes its window -- `conv2d<1, 0>`
  for `jvp_conv2d` and `conv2d_t`, `max_pool2d<2, 2, 0>` (and likewise
  `avg_pool2d`) for the pooling laws -- and a call with any other window has no law at
  all. What a reader sees then depends on whether the law can be built at the call:
  `conv2d_t` names four type parameters and is asked for six once the call's two window
  arguments are among them, so it does not instantiate and the refusal names the law
  (`test/cases/modules/nn/conv2d_stride2_transpose.cml` pins that sentence); a pooling
  law instantiates -- its right side is `max_pool2d_grad<2, 2, 0>(x, ct)` -- and the
  walk then stops one step later, on the **value** that gradient reads
  (`skip=law-reads-a-value`, "the rule's right side reads a value the transposed
  function is not handed", `test/cases/modules/nn/max_pool2d_window_transpose.cml` pins
  that one). The second refusal is not about the window: a law is chosen on the
  operands' types (`transforms/transpose/rules.cpp#chooseTransposedRule`) and the node's
  `with` arguments are not compared when it is chosen, so every pooling window is
  refused for the same reason, the library's own included. Two changes would widen the
  coverage, and both are owed: the shaped gradients of `conv2d` take the window as a
  parameter (`conv2d_input_grad_shaped<stride, padding>(kernel, dy)`, which lets the
  law's angle brackets be the law's own), and the transform can carry a matched node's
  `with` argument into a rule's right side. A third is owed before a window can be
  *enforced* rather than merely documented: choosing a law on the operands' types alone
  means a law written for one window would be applied to any window whose operands have
  the same types, so the values a law's right side reads are what keeps that from
  happening today. Until then the library stays narrow on
  purpose: a law that quietly answered for the wrong window is the defect the refusal
  prevents.
- `tensor.load_npy::<T>` / `tensor.save_npy` read and write NumPy files; the load declares the
  element type of the array it reads and faults at the call when the file's is another.

### Step 4 landed: ONNX exporter

- `lib/onnx/`: `value.h` (constant / symbolic values), `emitter.*` (graph
  construction, initializer deduplication, dtype casts), `lowering.*` (49
  tensor and nn lowerings, opset-aware), `exporter.*` (partial evaluator),
  `module.*` (`model`, `save`, `run`).
- All four benchmark models export; the models pass `onnx.checker` (full check)
  and match the NumPy float64 reference under ONNX Runtime (max abs error
  7e-7 MLP, 5e-7 LeNet, 4e-7 GRU, 1.7e-6 Transformer). The GRU's 16 steps
  unroll to 399 nodes; the zero initial state makes the first step's hidden
  matmuls fold at export time.
- Benchmark integration: with `CAMEL_BENCH_EXPORT=<path>`, `camel_bench`'s
  `run_benchmark` exports instead of timing, so each model has one source for
  both the native and the `camel_onnx_ort` configurations.
- Fixes found on the way:
  - `isOfSameCls` compared vtable pointers. Modules are loaded with
    `RTLD_LOCAL`, and classes without a key function (`String`) get a private
    vtable copy per module, so `get_env(...) == ''` was false. It now falls
    back to comparing dynamic types.
  - Struct, tuple, and array assignability is covariant in the element types
    (they are immutable), and array literals take the unified element type.
    Precise tensor types previously made `{ w: float32[...] }` unusable
    where `{ w: Tensor }` was declared.

### Step 3 landed: graph optimization and kernel quality

- Traits registry, module pass registry, `std::cxx::{fold,cse,dce}`, and
  `tensor::fuse` as described in sections 3.4 and 3.5.
- Per-operator profiling of the native Transformer showed that the dominant
  cost was not the VMs but the unary kernels: a per-element `switch` on the
  operator and scalar libm calls kept every elementwise loop scalar (gelu on
  8x64x512 took 1.9 ms, a third of the forward pass). Unary operators now
  dispatch once to operator-specialized loops, and exp/tanh/sigmoid/gelu use
  branch-free float implementations (`kernels/vmath.h`, exp within 1 ulp,
  IEEE-like saturation) that vectorize; softmax computes exp once per element.
- Effect on the 4-core container (medians, ms):

  | Model | before | kernels | kernels + `tensor::fuse` |
  |---|---|---|---|
  | GRU | 4.75 | 2.6-2.8 | 2.5-2.6 |
  | Transformer | 5.87 | 2.2 | 1.97 |

  (The "kernels + `tensor::fuse`" column measured the fused kernels of that time.
  The pass records the group as a node attribute and keeps the
  program's operators, so the CPU no longer saves the intermediate tensors of a
  fused linear layer; the numbers are the measurements of that experiment.)

  The container is shared (load average ~2.5 on 4 cores), so sub-millisecond
  results vary by up to 1.7x between runs; paper numbers need a quiet machine
  and repeated trials.

### The library GEMM's thread budget

The run names one thread count (`-t`), and the pools that spend it are never two
at once. A run that names no number gives the tensor pool the hardware
concurrency and the library's pool one thread: the library is sized up only when
the run itself asked for a number.

- a product that is the whole work (one matmul, as every large 2-D product of a
  training step is) is one library call, and the library's own pool takes the
  run's number: eight threads at `-t 8`, one at `-t 1` or with no `-t` at all.
  The tensor pool does not split the rows as well, because one pool spends the
  budget and two would multiply;
- a library call inside a parallel region, or inside a batch loop that splits
  over the pool, is one thread, and the pool spends the budget over the chunks;
- the canonical kernel splits its output tiles over the same pool, and runs
  serially inside a region, so it reports the pool's width (1 inside a region).

The library's pool is sized when a product that needs it starts, not when the
module loads: a program that imports `tensor` and only parses, prints or
interprets starts no library worker at all. It also stops paying for an idle one:
`camel::initialize()` seeds `OPENBLAS_THREAD_TIMEOUT=1` (when the user set
nothing) so a worker goes to sleep a second after its last product instead of
spinning for the library's own 26 s, and a program that runs one product and then
prints does not carry that spin to its exit. The seed is only a default: a value
the user set is left alone, on the same rule as `OPENBLAS_NUM_THREADS`.

The operator is still `matmul` and the choice is still `tensor.kernel`
(sections 3.1 and 6). `gemm_threads()` reports the pool chunks that ran: 1
against a whole-work library product (the library's pool is what spends the
budget), the pool's width for a canonical call, 1 inside a region and for a
library call inside a batch chunk. `gemm_library_threads()` reports the same
call's library count: the run's number for a whole-work product, 1 inside a
batch chunk, 0 when the canonical kernel did.
`test/plans/feat/modules/threads.plan.toml` pins `plain == -t` and
`plain_lib == -t` at 1, 4, 8 and 16 threads, and pins the process's own thread
count within `-t` (`test_support.thread_count()`), so a second pool is red.

**Why the second pool had to go.** OpenBLAS creates its worker pool in a
constructor when the library is loaded, at the machine's thread count, before any
`openblas_set_num_threads` call can reach it. Measured on this host with
`strace -f -e trace=clone` (exact thread creations, not sampling): before the
seed, a program that only imports `tensor` creates 31 worker threads at `-t 1`
and at `-t 16`; `LD_PRELOAD` of the library with a program that imports nothing
creates the same 31. Setting the count later leaves them alive and unused, which
is why `-t 1` still had 32 threads. The only point before the constructor is
process start, so `camel::initialize()` seeds `OPENBLAS_NUM_THREADS=1` (and
`MKL_NUM_THREADS=1`) **when the variable is unset**; a value the user set is left
alone, and setting either variable re-introduces the second pool, so the
single-pool promise is conditional on them being unset. The GEMM path then ran
every library call one thread (the budget was applied as one, and a scope held it
at one); a value above one was not honoured by it, and the pool's width was the
only parallelism. A later batch replaced that last rule: a whole-work product now
hands the run's own number to the library's own pool, and a run that named no
number gets one thread ("The library GEMM's thread budget" above).

Threads the process has, before and after (caller included; `strace` for the
count, the same cells as the curve):

| cell | before (92f18af9c) | after |
|---|---|---|
| import `tensor`, `-t 1` | 32 (31 library) | 1 |
| 1024^3 library product, `-t 16` | 32 (31 library) | 16 (the tensor pool) |
| 1024^3 canonical product, `-t 16` | 47 (31 library + 15 tensor) | 16 |
| 4x1024^3 batched product, `-t 16` | 47 (31 library + 15 tensor) | 16 |
| canonical product, `-t 1` | 32 (31 library) | 1 |

Before the change, the 31 threads were created when the module loaded and lived
until the process exited (the pool is not joined by
`openblas_set_num_threads`); the tensor pool's 15 are created lazily on the first
split and joined on resize or at exit. After, the library has none: the whole-work
library product is one of the tensor pool's 16 threads, not a second set.
Resident memory does not follow: importing `tensor` at `-t 1` peaks at 20,992 kB
before and 20,224 kB after (median of three `/usr/bin/time -v` runs; the ranges
20,480-20,992 against 19,968-20,224, and the row-split build measures
20,224-20,736). The 31 threads cost about 1 MB, the touched page of each stack
and bookkeeping, not the 8 MB each stack reserves: what they spend is cores.

**How the number used to be chosen.** The system-CBLAS path capped the
library's pool at `min(-t, 4)` from three points measured in one process at
1024^3: 404 ms at one thread, 142 ms at four, 693 ms
at 32. Two and eight threads were never measured, and the 32-thread point was
taken on this shared host under other agents' load, where a pool as wide as the
logical-thread count is the worst case. There was no correctness reason for the
cap: the licence bound of section 3.1 (`K^2 * eps * max|a| * max|b|`) holds for
every summation order, so the thread count never had to be bounded for the
numbers to stay inside it; `#strict` and `safe_fp` withhold the library
entirely, which is what keeps the canonical path's bits.

**The curve it is read from.** `test/cases/modules/tensor/gemm_threads_curve.cml`
measures both implementations in one process at six thread counts over the
shapes of the naive-in-expert-out sweep, twelve interleaved rounds per point,
`sum` inside the timed region so the product is forced. Milliseconds, median and
best of the twelve (the host is shared: the median is what a run costs, the best
is what the hardware can do):

| shape | t | library | canonical |
|---|---|---|---|
| 1024x1024x1024 | 1 | 36.1 / 20.8 | 31.2 / 22.8 |
| | 4 | 30.0 / 6.8 | 15.3 / 6.8 |
| | 8 | 36.2 / 5.1 | 14.1 / 4.6 |
| | 16 | 35.4 / 4.8 | 10.2 / 5.3 |
| | 32 | 50.3 / 7.8 | 10.4 / 4.3 |
| 2048x1024x1024 | 1 | 46.1 / 40.8 | 52.1 / 46.0 |
| | 4 | 39.4 / 14.3 | 31.3 / 14.8 |
| | 8 | 34.1 / 9.8 | 22.1 / 9.7 |
| | 16 | 38.8 / 7.2 | 21.0 / 8.5 |
| | 32 | 50.8 / 14.1 | 16.0 / 10.8 |
| 2048x1024x2048 | 1 | 96.3 / 85.6 | 110.8 / 99.4 |
| | 16 | 49.1 / 15.7 | 42.5 / 19.9 |
| 4x1024x1024x1024 | 1 | 92.5 / 80.4 | 107.0 / 102.0 |
| | 16 | 61.4 / 29.5 | 77.1 / 27.1 |
| 512x256x512 (d=256) | 1 | 1.8 / 1.6 | 1.6 / 1.6 |
| | 16 | 1.7 / 0.5 | 1.9 / 0.6 |

This is the measurement window, with the budget at `-t`: the library's best case keeps
improving to sixteen threads, the physical core count of this host, and gets
worse again at 32, the logical count. Its *typical* case is worse than the
canonical kernel's from four threads up, because the library's pool is a second
pool that spins between calls and competes with the tensor pool and with the
neighbours; the gap between the median and the best of the same point is that
competition, not arithmetic. That reading is what the decision acted on: the second pool
is removed, not capped.

**The same cells with one pool and the rows split.** Two copies of the
base build and two of the row-split build, ten interleaved rounds, order rotated
each round, `test/cases/modules/tensor/gemm_threads_curve.cml`; loads 79-160. Milliseconds,
median of the ten rounds per build; the two copies of the same build are the null
control, and the last column is the largest per-cell distance between those two
copies (the host's resolution floor). A cell is only read when the before/after
distance is above that floor.

| cell | t | path | before | after | change | null | read |
|---|---|---|---|---|---|---|---|
| 1024x1024x1024 | 1 | library | 47.7 | 48.4 | +1.5% | 6% | no |
| 1024x1024x1024 | 4 | library | 33.1 | 18.5 | -44% | 6% | yes |
| 1024x1024x1024 | 8 | library | 48.5 | 16.7 | -66% | 14% | yes |
| 1024x1024x1024 | 16 | library | 52.6 | 13.5 | -74% | 10% | yes |
| 2048x1024x1024 | 4 | library | 46.2 | 39.4 | -15% | 18% | no |
| 2048x1024x1024 | 8 | library | 43.7 | 28.5 | -35% | 33% | yes |
| 2048x1024x1024 | 16 | library | 45.1 | 20.7 | -54% | 22% | yes |
| 2048x1024x2048 | 16 | library | 67.2 | 43.3 | -36% | 8% | yes |
| 2048x1024x2048 | 32 | library | 87.2 | 41.5 | -52% | 39% | yes |
| 1024x2048x1024 | 4 | library | 61.7 | 39.9 | -35% | 23% | yes |
| 1024x2048x1024 | 8 | library | 64.6 | 27.6 | -57% | 16% | yes |
| 1024x2048x1024 | 16 | library | 86.3 | 20.4 | -76% | 43% | yes |
| 2048x1024x2048 | 16 | canonical | 48.4 | 35.6 | -26% | 24% | yes |
| 2048x1024x2048 | 32 | canonical | 42.8 | 30.7 | -28% | 15% | yes |
| 4x1024x1024x1024 | 16 | library | 80.6 | 81.2 | +0.7% | 22% | no |
| 4x1024x1024x1024 | 4 | canonical | 74.6 | 82.8 | +11% | 8% | yes |
| 4x1024x1024x1024 | 8 | canonical | 65.0 | 75.3 | +16% | 10% | yes |

The cells A lost are the ones this measures: 2048x1024x1024 library is -35% at
`-t 8` and -54% at `-t 16`, 2048x1024x2048 -36% at `-t 16` and -52% at `-t 32`,
1024x2048x1024 -35% to -76% from `-t 4` up, 1024^3 -44% to -74% from `-t 4` up.
At `-t 1` nothing changes: the product is one block, the old one call. The batched
product does not move either (the batch loop already spread it over the pool:
within 3% at every `-t`), which is what one pool is supposed to look like. The
canonical kernel is the same code in both builds; its reads split both ways
(2048x1024x2048 -26%/-28% at 16/32 threads, 4x1024^3 +11%/+16% at 4/8), and they
are the seed removing 31 idle library threads on some cells and the host on
others, not a kernel change. The JSON lists all 84 cells with their nulls.

**The licence.** Row blocks only, and K is never split, so each output element's
accumulation is one library call. The canonical kernel's bits are unchanged:
every one of its 42 cells (six thread counts, seven shapes) carries the same
checksum as the base, and `#strict`/`safe_fp` withhold the library, so the path
that promises a fixed order never sees a library call. The library's bits moved,
and not merely once: 22 of its 42 cells equal the one-thread one-call bits, and
the other 20 differ by at most 3.8e-8 relative (a few 1-ulp elements in a
1M-element f32 tensor), while the result again depends on `-t` -- six checksums
per whole-work shape across `t` = 1, 2, 4, 8, 16, 32, as the base had and as A
had removed. The cause is the library's own grouping: OpenBLAS picks its
blocking from the call's M, so a 64-row block and a 1024-row call round a few
elements differently. No row split can be bit-identical to one call for this
library, and the evidence says so rather than claiming otherwise. The library
path already runs under the default reassociation licence (section 7.3), which
covers this regrouping; the row split adds no Camel-level order, and the seed in
`camel::initialize()` never touches a sum. A user who sets
`OPENBLAS_NUM_THREADS` or `MKL_NUM_THREADS` above one keeps that pool: at `-t 1`
with the variable at 8 the process has 8 live threads (7 library workers and the
caller) during a spin after the product, because `openblas_set_num_threads(1)`
does not join the constructor's pool; with the variable unset the pool is the
run's own number and starts with the first product that runs at it, and
`OPENBLAS_THREAD_TIMEOUT=1` (seeded the same way) bounds the spin of a pool the
run did ask for. The one-pool promise is conditional on those variables
being unset, as the note in `camel::initialize()` says.

**The training step, the same window.** Same window, the library and the canonical
path interleaved in one loop, median of thirteen timed steps, d=1024,
`tensor::fuse` versus no pass:

| window | t=16 library | t=16 canonical | load |
|---|---|---|---|
| cap (4 library threads) | 2650, 2751 | 2552 | 45-67 |
| uncapped (16 library threads) | 3947, 4299 | 2518, 2619 | 72-81 |
| t=1, uncapped | 3921, 5635 | 7260, 7814 | 56-73 |

Uncapping made this step slower, not faster, on this host at these loads: the
library at sixteen threads is 1.5x the canonical path, while at four threads it
was at parity. The recorded `2026-10-23-sweep-linux-shape.json` cell (1146 ms,
load 34-76) against torch.compile (369 ms) cannot be reproduced today -- the same
program measures 2518-4299 ms here, and torch compiled measures 5999 ms at one
thread and 14448 ms at sixteen in the window after these cells -- so that 3.1x
gap is not explained by the cap, and it cannot be re-measured until the host is
quiet. `examples/models/naive-in-expert-out/results/2026-10-23-gemm-thread-budget-linux.json`
holds the curve, every cell with the load it was measured at, and this reading -- the run's file,
which stays on the machine that took it (that directory is not in the repository).
d=256 is unaffected either way: every product in that cell is below the 2^30
shape threshold, so the library never runs there.

**The training step with the rows split.** The same step, two copies of each
build, three rounds, `-t 16`, loads 98-175, d=1024 and d=256, median of the four
timed steps. d=1024: library 5,076 ms before and 2,969 ms after (-41.5%, null
15.5%) -- the change the curve predicts, and the before copies span 4.6-8.8 s
against 2.0-2.7 s after. Canonical is the same kernel in both builds and moves
+2.4% (null 0.6%), while at d=256 canonical reads -28.0% (null 20.6%) and its
library arm -- below the 2^30 threshold, so canonical too -- reads -2.0% (null
31.2%). Two opposite reads on unchanged code say this window's null understates
the host; the arm the change touches is the d=1024 library one, and it reads with
the change's size. `2026-10-23-one-pool-rows-linux.json` holds the 84 curve
cells, the step, the pools and this reading; `2026-10-23-one-pool-linux.json` is
the one-thread attempt (A) it replaces.

**What is still open.** The one-pool accounting and the library's parallelism now
coexist, and the price is the library's determinism: its result again depends on
`-t`, because the library's grouping depends on the call's M. If fixed library
bits across `-t` are required, this design is not the one -- the options are A
(one thread, one checksum per shape, 1.6-2.9x slower on wide whole-work products)
or the canonical kernel. If one pool and the library's throughput both are, this
is the design, and the licence covers its regrouping. What remains unmeasured is
the step at a quiet load: the nulls above are the host's, not the change's.

## 7. Delivery Order

1. Kernel layer + `OpDef` registry + static tensor types (the foundation; all
   later work depends on it).
2. Operator coverage and `.npy` I/O.
3. Core traits registry, generic passes, module pass registry, `tensor::fuse`.
4. ONNX exporter.
5. Benchmark harness and results.

Steps 2-4 can proceed in parallel once step 1 has landed. The benchmark
harness's PyTorch/TensorFlow side has no dependency on Camel and can proceed
from the start.

