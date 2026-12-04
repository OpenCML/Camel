# The training permutation slice

The training loop selects `order[offset:offset + batch]` before gathering examples. The attached reproducer keeps the permutation and batch width small and takes the offset from a command-line argument. Run it with `camel --devices 0 --arg offset=2 window.cml tiles::compile std::fvm`; use `--devices cpu` for the reference.

Both executions returned `[33, 44]`. The placement report identifies operand 3 of `:op/slice_sub` as a runtime shape dependency. The three out-of-range calls produced the same located fault with both device selections. The accompanying JSON records each input and diagnostic.

Tiles currently marks the bounds as static plan operands. The reindex implementation needs a concrete output extent and a core-declared access map before generating an address. The current plan cannot pass a varying start as a launch argument while retaining the result extent and the bounds check. Removing the static requirement alone would leave the address and fault semantics unspecified. A device implementation needs to validate the bounds at the original call and instantiate the core slice map with the runtime offset. The general case must also handle empty slices and the core's step rules.
