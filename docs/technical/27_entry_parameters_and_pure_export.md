# Entry Parameters and the Export of a Pure Program

This note describes how a `main` with parameters is compiled, run and exported. The normative
text is `docs/design-principles.cn.md` section 9.8 (the rule with parameters,
`with` parameters, automatic module loading, entry and export). User-facing behaviour is in
`docs/cli.md`.

## 1. The entry graph takes the parameters of `main`

The Builder (`compile/src/gir/builder.cpp`, `Builder::build`) wraps the entry function in the
root graph `__root__`, which calls `main` and returns its result. `main` used to be called with
no arguments whatever its signature, so every pipeline stopped with an internal arity error for
a `main` with parameters.

The root graph now has the same parameters as `main`: one PORT per `with` parameter, then one
per ordinary parameter, with the declared names, types and `var` flags, and its function type
says so. The ports are linked to the call of `main` (`with` ports as `with` inputs after the
function value, ordinary ports as ordinary inputs). Nothing else changes for a `main` without
parameters.

Who supplies the values is not decided at compile time. The entry graph is a function of the
program's inputs, and each consumer says what an open parameter means:

| Consumer | An open parameter is |
|---|---|
| a rewriting pass (`std::cxx::*`, `std::macro`, `std::cxx::inline`) | an unknown value, as in any function |
| a dump (`std::rgir`, `std::gir`) | a PORT node named like the parameter |
| a scheduling pass | an error: `EntryArgumentMissing` |
| `onnx::export_model` | an input of the model |

The origin of `main` is also registered apart from the graphs (`DebugMap::registerEntryOrigin`),
because passes replace the entry graph; `execute::entryFunctionOrigin(ctx)` is where a diagnostic
about the entry function is located.

## 2. Binding arguments from outside (`kernel/include/camel/execute/entry_args.h`)

`bindEntryArguments(ctx, root, arguments)` is partial application of the entry graph. For each
`name=text` it finds the parameter, reads the value according to the declared type, and rewrites
the graph in one draft session: the value is materialized as a static constant, the port's uses
are redirected to it, the port is removed, the function type is rebuilt for the remaining ports,
and node types are re-inferred (a tensor read from a file has an exact shape where the
declaration may leave an extent open). The driver calls it before the first pass
(`tools/camel-cli/main.cpp`, `timeit.cpp`; the option is `--arg`).

Reading a value:

- scalars are literals; a struct or tuple is a directory with one file per leaf, named by the
  leaf's dotted path (the layout `nn.save_params` writes); nested aggregates do not nest
  directories;
- a number text is read by the language's whole-token grammar (`camel/utils/number_text.h`) at
  the width the parameter is declared with: an `i32` is an int32 and an `f32` a float all the
  way, so a value the declared type cannot hold is refused rather than read wider and narrowed
 . Text that is not a number is `RuntimeDiag::InvalidNumberText`, and a number the
  declared type cannot hold (overflow or underflow) is `ConversionOutOfRange`, whose reason
  names the declared type and gives its range; a complex text is two such numbers read at the
  width of its parts (a c64's parts are floats) and the reason names the part. The refusal is
  the sentence of that diagnostic, not a phrase of the reader, so `std::cpp`'s
  `EntryArguments` says the same (the translator renders the sentences into the generated
  program);
- a module-defined type is read by the loader its module registered with
  `registerEntryArgumentLoader(typeCode, loader)`. The core knows no tensor: the tensor module
  registers a loader that reads a `.npy` file and checks it against the declared type with the
  type's own `castSlotFrom`.

Values are rooted while the others are read (reading allocates and may move objects), and every
bound object stays rooted for the life of the process. `boundEntryArguments()` lists them with
the parameter they were given for; a translation uses the list to name what it emits.

The pass driver (`applyPassesDetailed`, `kernel/execute/pass.cpp`) checks
`unboundEntryParameters(graph)` before a scheduling pass runs and reports
`RuntimeDiag::EntryArgumentMissing` at `main`, naming them. The check is in the driver, not in
each scheduler, so it holds for every scheduling pass, present and future.

The value `main` returns goes out through the output of the command line (`-o` / `--output <file>`,
standard output by default). It is an ordinary function's value, not a result of the program
(design principles 9.8): a declared return type is the declaration asking for it to be written out,
and the type says nothing else.

| `main` declares | standard output (no `-o`) | `-o file` |
|---|---|---|
| no return type, or `void` | nothing | `EntryResultNotWritten` |
| any type (`int`, `int64`, `bool`, `byte`, `float`, `string`, a tensor, a tuple, a struct) | its `println` form, one line, after the program's own output | the layout the loaders read |

**A number is a number**: a `main` declared `int` that returns `0` prints `0`, and neither `0` nor
any other return value is an exit code — the exit code is only what `process::exit(code)` gives, so
a program that needs one calls it. The file layout is the one the loaders read
(`registerEntryResultSaver` for module-defined types: the tensor module writes `.npy`), so a value
can be given back as an argument. On standard output there is no refusal: every value has a
`println` form.

## 3. Passes of modules the program does not import

`requireKnownPasses(passes, ctx)` (`kernel/execute/pass.cpp`) checks every pass name before
anything runs. For a name `<module>::<pass>` that is not known it first imports `<module>`
through the context, exactly as an `import` statement would; a module registers its passes
when it loads. Failure to find the module is not reported by itself: the name stays unknown and
gets the usual `UnrecognizedGraphPass`.

## 4. `onnx::export_model` translates the entry function (`src/stdlib/onnx/passes/export.cpp`)

The pass translates the entry graph itself, that is the computation of `main`
(`translateEntryGraph`, `src/stdlib/onnx/exporter.cpp`). It has no other source for the
function to translate: `main` is the model, and a function other than `main` is exported from
the program with `model(fn, example)->save<out: ...>`.

`translateEntryGraph`:

1. declares the model inputs from the function type of the entry graph, `with` parameters
   first (`DeclaredInputBinder`): a tensor type must carry its element type and shape, a
   negative extent becomes a symbolic dimension `<name>_dim<axis>`, a scalar is a rank-0
   input, a struct or tuple is flattened to one input per leaf (`p_fc1_w`). Nothing is read
   from an example value: the declared types are the examples;
2. names the constants that came from `--arg` after their parameter and fields
   (`boundEntryArguments`), so they appear as named initializers;
3. hands the graph to the part of the exporter shared with the function entries
   (`translatePrepared`) with `Preparation::ShapesOnly`: the export simplification runs with
   the declared types bound (`exportRewriteConfig` inlines calls that are not recursive,
   including the call of `main`, unrolls recursion the types make static, and folds), then
   the effect check, the node-by-node translation, and one output per leaf of the result.
   Macros are not expanded; a call that remains after this simplification is refused.

The pass performs no purity analysis of its own. What makes a program untranslatable is found
where the translation meets it and reported there; the message of such a refusal adds that
the pass was translating `main` as a whole and that a program that does more than compute is
not a function of its inputs.

### What decides between initializer and input

Nothing in the exporter. A parameter is an input when it is still a parameter of the entry
graph and an initializer when it has become a constant, and it becomes a constant when its
value is given with `--arg` at export. The convention the language suggests (data as ordinary
parameters, weights as `with` parameters) therefore reads naturally on the command line:

    # weights baked in, data as input
    camel model.cml --arg p=weights std::macro std::opt 'onnx::export_model out="m.onnx"'
    # weights as inputs (and, for a training step, as outputs)
    camel step.cml std::macro std::opt 'onnx::export_model out="m.onnx"'

An ordinary parameter given with `--arg` is baked in the same way; the exporter does not treat
the two kinds differently beyond their order.

## 5. Limits

- An element type or shape that the declaration leaves out is not defaulted (no implicit
  float32); the parameter is refused unless its value is given.
- Dynamic axes come from the declared types only; there is no `dynamic_axes` or `target`
  option for the entry export (the target is the default, `onnxruntime-cpu`).
- The parameter `out` of the pass is the way to name the file (passes take parameters, design principles 9.3).
- The result of `main` is neither printed nor written under `--timeit`.
- `std::cpp` translates a `main` with parameters of type int, i32, float, f32, c64, c128, bool or
  string: the generated program reads them from its command line as `--arg name=value`, with the
  same reports as `camel` (design principles 10.6; `lib/std/cpp/include/camel/standalone/entry.h`). Each
  integer and float is read at the width it is declared with (`rt::EntryKind::Int32` for an
  `i32`, `Float32` for an `f32`), and a float and each part of a complex number are one whole
  number token by `camel::utils::parseWholeFloat` at that width; a complex parameter reads the
  language's complex text (`1+2i`, `-2i`) or a real number as its real part (`1.5` is `1.5+0i`).
  A parameter of another type (a tensor, a struct) is refused with `TranslationRefused` at
  `main`.
- An optimizer state (`nn` Adam state) is not accepted as a parameter type on the command line
  or as a declared model input.

