# This directory holds no plan file

It is golden output, not a plan: `examples/` belongs to `../examples.plan.toml`, which names its
files as `golden/examples/...`.

So `-Plan test/plans/feat/golden` (or `feat/golden`) selects no plan and is refused, by design.
Name a `.plan.toml`, or a directory that holds one.