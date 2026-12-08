# V1 前要改的条目：按断言内容切

本页是 V1 那一笔的改写清单，写给决策者先看、协调者据此放行。口径是决策者的判据（`D-1207-369` 裁定、`D-1207-373` 过表）：**不看名字，看断言内容**。

- **A**：期望输出或 `verify` 里读到“移动 / 晋升 / 年轻代 / 记忆集 / 小回收计数” ⇒ 钉分代行为，改写成 V1 下成立的读数；主题随分代机制一起消失的标 `removed`。
- **B**：只是传 `--gc kind=generational` 去跑别的功能 ⇒ 删 flag，断言一字不动。
- **C**：用 `nursery_mb=` / `growth_percent=` / `large_budget_mb=` 这类分代参数选/调收集器，断言不读任何计数 ⇒ 参数删掉，断言不动。

读自集成树（`std::gc::minor` 删除那一笔之后）。在未含那一笔的树上重跑本节末的脚本会多出 `gc.manual_collect_passes` 一条 A —— 它那时还带着 `"kind":"gc.minor"` needle，于是 A 8 / B 193，总数仍是 214。

## 条数怎么数出来的

```
git grep -c 'kind=generational' -- test/plans          199 处 / 22 个文件
  − 2 处  feat/opt/e9.plan.toml 的注释行
  − 1 处  feat/tools/cli_removed_options.plan.toml 的 desc（讲的正是这个选项被拒）
  = 196 条条目真的在 args 里传了这个 flag
      其中 2 条同时读分代事实（gc.config_and_summary、gc.remembered_set_minor_copying）→ A
      → B = 194
  + 5 条 不传 flag、但断言读分代事实 → A
  + 13 条 用分代参数、不传 flag、断言不读数 → C
  = 214 条 / 24 个 plan 文件
```

没有一条的 flag 写在 plan 的 `[defaults] args` 里：196 条都是自己 `args` 里的那一处，所以 B 是逐条一处的删除。
本页共 **214** 条：**A 7** / **B 194** / **C 13**。

## 参数解析的读数（C 为什么是“删参数”而不是“连条目一起去”）

`--gc` 的键在 `src/tools/camel-cli/config.cpp#applyMachineSpecs` 的 `gcKeys` 表里（第 667-676 行：`kind`、`nursery_mb`、`promotion_age`、`large_threshold_kb`、`large_budget_mb`、`growth_percent`、`heap_limit_mb`、`graph_mb`）。表里没有的键在同一个函数的 `take` 里被拒（第 694-701 行走 `explainCommaSpace`），函数上方的注释把这条写死了：“a key neither knows is refused here rather than silently ignored”（第 630-631 行）。

⇒ V1 把 `nursery_mb`/`growth_percent`/`large_budget_mb` 从 `gcKeys` 里去掉之后，传进来是**报错退出**，不是被忽略；所以 C 的 13 条必须删参数，否则红。

## 删 flag 之后还要多删的一个词：`--gc promotion_age=`

表里 6 条在 `--gc kind=generational` 旁边还带着 `--gc promotion_age=1`。这个词的唯一消费者是晋升年龄（`src/kernel/core/mm/gen.cpp` 第 74、89-91 行设阈值，第 495、545 行的自检按它循环），V1 没有晋升 ⇒ 它也要一起删，否则同样被 `--gc` 的键表拒掉。

同一批里还出现的 `--gc large_threshold_kb=`（3 条）与 `--gc heap_limit_mb=`（3 条）**留**：前者的消费者是大对象分类（`src/kernel/core/mm/mm.cpp` 第 277 行、`src/kernel/include/camel/core/mm.h` 第 124 行“what counts as a large object”），后者是整个堆的上限，都不是“分代”这件事。

## A —— 钉分代行为的 7 条

| # | `plan :: entry` | 判它的那一行原文 | 今天 | V1 后 | 名字里过时的词 | 结论 |
|---|---|---|---|---|---|---|
| 1 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.promoted_fvm` | ["gc_promoted_blocks base=0"] | expect_exit = 0 \| expect_stdout_contains = ["gc_promoted_blocks base=0"] | 晋升计数 V1 没有，条目的主题是分代节奏 | `promoted` | `removed`：`moved-entries` 行 `{old, plan, removed: true, why}`，不带 `new` |
| 2 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.promoted_steps` | ["gc_promoted_blocks base=0"] | expect_exit = 0 \| expect_stdout_contains = ["gc_promoted_blocks base=0"] | 晋升计数 V1 没有，条目的主题是分代节奏 | `promoted` | `removed`：`moved-entries` 行 `{old, plan, removed: true, why}`，不带 `new` |
| 3 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.promoted_floor` | ["gc_promoted_blocks base=0"] | expect_exit = 0 \| expect_stdout_contains = ["gc_promoted_blocks base=0"] | 晋升计数 V1 没有，条目的主题是分代节奏 | `promoted` | `removed`：`moved-entries` 行 `{old, plan, removed: true, why}`，不带 `new` |
| 4 | `feat/mm/moves.plan.toml` :: `mm.moves.mark_sweep_moves_nothing` | ["--gc", "kind=mark-sweep", "--gc-check", "moves", "${case}", "--arg", "reps=600000"] | expect_stdout_contains = ["alloc_small total=", "MOVED moved=0 promoted=0"] \| expect_output_not_contains = ["Segmentation fault", "dumped core", "[Error]"] | 不变：已经断 MOVED moved=0 promoted=0，V1 让这句话继续真 | — | 不动（它已经断 MOVED moved=0 promoted=0，V1 让这句话继续真） |
| 5 | `feat/mm/moves.plan.toml` :: `mm.moves.generational_moves` | ["--gc-check", "moves", "${case}", "--arg", "reps=600000"] | expect_stdout_contains = ["alloc_small total=", "MOVED moved="] \| expect_output_not_contains = ["Segmentation fault", "dumped core", "[Error]", "MOVED moved=0 promoted=0"] | "MOVED moved=" → "MOVED moved=0 promoted=0"，not-contains 那句删 | `generational` | `"MOVED moved="` → `"MOVED moved=0 promoted=0"`，not-contains 那句删；改名见名字一节 |
| 6 | `stress/mm/gc.plan.toml` :: `gc.config_and_summary` | ["\"youngCopying\": true", "\"allocInterval\": 7", "GC summary", "mode: young-copying", "\"regions\""] | expect_exit = 0 \| expect_stdout_contains = ["\"youngCopying\": true", "\"allocInterval\": 7", "GC summary", "mode: young-copying", "\"regions\""] | 两个 needle 换成 V1 打印的 mode 词（或删掉这两个 needle），allocInterval/GC summary/regions 留 | — | 删 `"youngCopying": true` 与 `mode: young-copying` 两个 needle，其余 needle 不动 |
| 7 | `stress/mm/gc.plan.toml` :: `gc.remembered_set_minor_copying` | ["\"ok\":true", "\"kind\":\"gc.remembered_set\"", "Fibonacci(10) = 55"] | expect_exit = 0 \| expect_stdout_contains = ["\"ok\":true", "\"kind\":\"gc.remembered_set\"", "Fibonacci(10) = 55"] | 记忆集 pass 随写屏障一起删，条目失去主题 | `remembered`, `minor`, `copying` | `removed`：`moved-entries` 行 `{old, plan, removed: true, why}`，不带 `new` |

### `removed` 的四条与它们的 `why`

形状：`{ "old": "<plan id>/<name>", "plan": "<path>", "removed": true, "why": "<一句>" }`，**不带 `new`**（带 `new` 是矛盾）。

| 条目 | `why` |
|---|---|
| `gc.remembered_set_minor_copying` | the remembered set goes with the write barrier; after V1 a value is never copied between spaces, so an old object holding a young child is not a case that can exist |
| `gc_pacing.promoted_fvm` | there are no promotions to pace: a value is not copied from a young space to an old one, so a promoted-block budget bounds nothing |
| `gc_pacing.promoted_steps` | the same window at 600 steps measures the same gone thing: no promotion, no promoted-block budget to keep at its floor |
| `gc_pacing.promoted_floor` | large_budget_mb is the floor of a promoted-block budget, and V1 has no promotions for it to floor |

**检查器还有一条要求，第四条满足不了，要决策者定。** `test/selection/moved-entries.json` 的 `removed` 行要求“批后没有任何条目还跑它用过的 `case` 文件”（`scripts/check-moved-entries.mjs` 第 36-40 行）。读数是：`gc_promoted_blocks.cml` 只有这 3 条在跑 ⇒ 三条一起删满足；`gc_fib10.cml` 还有 6 条存活条目在跑（`gc.verify_stress_nvm`、`gc.verify_stress_fvm`、`gc.snapshot_json`、`gc.config_and_summary`、`gc.foreign_resource_lifetime`、`gc.poison_selftest`）⇒ `gc.remembered_set_minor_copying` 的 `removed` 行会被检查器拒。二选一：换 `merged` 行，或放开这条检查（都超出车道，报给决策者）。

## B —— 只传 flag 的 194 条

| # | `plan :: entry` | 那一处 flag 的原文 | 结论 | 名字里过时的词 | 按现在测什么起的名字 |
|---|---|---|---|---|---|
| 1 | `feat/compile/enum.plan.toml` :: `gc_generational` | ["--diag-format", "short", "--gc", "kind=generational", "${case}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 去词后只剩一个词，名字要另起 |
| 2 | `feat/compile/ref.plan.toml` :: `ref.content_survives_collection` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "poison,verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 3 | `feat/compile/ref.plan.toml` :: `ref.boxes_are_counted` | ["--gc-stress", "alloc=7,safepoint=3,kind=both", "--gc-check", "foreign,verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 4 | `feat/compile/ref.plan.toml` :: `ref.boxes_loop_ten` | ["--gc-stress", "alloc=7,safepoint=3,kind=both", "--gc-check", "foreign,verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 5 | `feat/compile/ref.plan.toml` :: `ref.boxes_loop_thousand` | ["--gc-stress", "alloc=7,safepoint=3,kind=both", "--gc-check", "foreign,verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 6 | `feat/compile/ref.plan.toml` :: `ref.boxes_made_per_call_ten` | ["--gc-stress", "alloc=7,safepoint=3,kind=both", "--gc-check", "foreign,verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 7 | `feat/compile/ref.plan.toml` :: `ref.boxes_made_per_call_thousand` | ["--gc-stress", "alloc=7,safepoint=3,kind=both", "--gc-check", "foreign,verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 8 | `feat/consistency/new_values.plan.toml` :: `new_values.rebinding_loop.gc_generational_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | `new_values.rebinding_loop.gc_nvm`（现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名）） |
| 9 | `feat/consistency/new_values.plan.toml` :: `new_values.rebinding_loop.gc_generational_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | `new_values.rebinding_loop.gc_fvm`（现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名）） |
| 10 | `feat/consistency/new_values.plan.toml` :: `new_values.rebinding_loop.gc_generational_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | `new_values.rebinding_loop.gc_prl`（现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名）） |
| 11 | `feat/consistency/new_values.plan.toml` :: `new_values.peek.gc_generational` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | `new_values.peek.gc`（现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名）） |
| 12 | `feat/consistency/new_values.plan.toml` :: `new_values.sort_rebinding.gc_generational` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | `new_values.sort_rebinding.gc`（现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名）） |
| 13 | `feat/linear/jit_framed.plan.toml` :: `framed.operators.moving.compiled` | ["--gc", "kind=generational", "-vv", "${case}", "std::cxx::inline", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | `framed.operators.poison.compiled`（现在测：safepoint 毒化下编译代码跨过安全点不留过期引用） |
| 14 | `feat/linear/loops.plan.toml` :: `loops.native_callback` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "test::native_callback", "std::prl"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 15 | `feat/linear/loops.plan.toml` :: `loops.native_callback.scheduler` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "test::native_callback", "std::prl bytecode=false"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 16 | `feat/linear/loops.plan.toml` :: `loops.native_callback.fault` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "test::native_callback", "std::prl"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 17 | `feat/linear/loops.plan.toml` :: `loops.native_callback.fault.scheduler` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "test::native_callback", "std::prl bytecode=false"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 18 | `feat/linear/loops.plan.toml` :: `loops.compiled.moving` | ["--gc-check", "poison", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | `loops.compiled.poison`（现在测：safepoint 毒化下编译代码跨过安全点不留过期引用） |
| 19 | `feat/linear/loops.plan.toml` :: `loops.compiled.round_safepoint` | ["--gc-stress", "safepoint=1", "--gc-check", "poison", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 20 | `feat/mm/context_lifetime.plan.toml` :: `context_lifetime.second_context_is_destroyed` | ["--gc", "kind=generational", "${case}", "test::context_lifetime", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 21 | `feat/mm/context_lifetime.plan.toml` :: `context_lifetime.second_context_is_destroyed_fvm` | ["--gc", "kind=generational", "${case}", "test::context_lifetime", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 22 | `feat/mm/context_lifetime.plan.toml` :: `context_lifetime.two_contexts_each_own_rule` | ["--gc", "kind=generational", "${case}", "test::resolver_owner", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 23 | `feat/mm/process_state.plan.toml` :: `process_state.two_contexts_nvm` | ["--gc", "kind=generational", "${case}", "test::contexts", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 24 | `feat/mm/process_state.plan.toml` :: `process_state.two_contexts_fvm` | ["--gc", "kind=generational", "${case}", "test::contexts", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 25 | `feat/mm/process_state.plan.toml` :: `process_state.stw_sleep_leaves_its_region` | ["--gc", "kind=generational", "--threads", "${cores}", "--arg", "millis=2500", "--arg", "rounds=4000", "${case}", "${run_prl}", "gc_stats=1"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 26 | `feat/mm/process_state.plan.toml` :: `process_state.stw_give_up_escalates` | ["--gc", "kind=generational", "--threads", "${cores}", "--arg", "millis=2500", "--arg", "rounds=4000", "${case}", "${run_prl}", "gc_stats=1", "blocking_leaves=false"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 27 | `feat/modules/json_value.plan.toml` :: `json.gc.generational.nvm` | ["--gc", "kind=generational", "${case}", "--arg", "n=20000", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 28 | `feat/modules/json_value.plan.toml` :: `json.gc.forced_minor.nvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "promotion_age=1,kind=generational", "${case}", "--arg", "n=300", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor` | `json.gc.forced.nvm`（现在测：构造这些值时强制一次收集） |
| 29 | `feat/modules/json_value.plan.toml` :: `json.gc.generational.fvm` | ["--gc", "kind=generational", "${case}", "--arg", "n=20000", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 30 | `feat/modules/json_value.plan.toml` :: `json.gc.forced_minor.fvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "promotion_age=1,kind=generational", "${case}", "--arg", "n=300", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor` | `json.gc.forced.fvm`（现在测：构造这些值时强制一次收集） |
| 31 | `feat/modules/json_value.plan.toml` :: `json.gc.generational.prl` | ["--gc", "kind=generational", "${case}", "--arg", "n=20000", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 32 | `feat/modules/json_value.plan.toml` :: `json.gc.forced_minor.prl` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "promotion_age=1,kind=generational", "${case}", "--arg", "n=300", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor` | `json.gc.forced.prl`（现在测：构造这些值时强制一次收集） |
| 33 | `feat/modules/json_value.plan.toml` :: `json.gc_macro.generational.nvm` | ["--gc", "kind=generational", "${case}", "--arg", "n=20000", "std::macro", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 34 | `feat/modules/json_value.plan.toml` :: `json.gc_macro.forced_minor.nvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "promotion_age=1,kind=generational", "${case}", "--arg", "n=300", "std::macro", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor` | `json.gc_macro.forced.nvm`（现在测：构造这些值时强制一次收集） |
| 35 | `feat/modules/json_value.plan.toml` :: `json.gc_macro.generational.fvm` | ["--gc", "kind=generational", "${case}", "--arg", "n=20000", "std::macro", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 36 | `feat/modules/json_value.plan.toml` :: `json.gc_macro.forced_minor.fvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "promotion_age=1,kind=generational", "${case}", "--arg", "n=300", "std::macro", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor` | `json.gc_macro.forced.fvm`（现在测：构造这些值时强制一次收集） |
| 37 | `feat/modules/tensor.plan.toml` :: `reshape_view_gc.nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 38 | `feat/modules/tensor.plan.toml` :: `reshape_view_gc.fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 39 | `feat/modules/tensor.plan.toml` :: `reshape_view_gc.jit` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${run_jit}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 40 | `feat/modules/tiles.plan.toml` :: `compiled_region_fresh_inputs` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--devices", "cpu", "--gc", "kind=generational", "${case}", "tiles::test_outline_compiled", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 41 | `feat/modules/tiles.plan.toml` :: `compiled_region_tuple_and_embedded_axis` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--devices", "cpu", "--gc", "kind=generational", "${case}", "tiles::test_outline_compiled", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 42 | `feat/modules/tiles.plan.toml` :: `compiled_region_parallel` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--devices", "cpu", "--gc", "kind=generational", "${case}", "tiles::test_outline_compiled", "std::prl bytecode=false"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 43 | `feat/modules/tiles.plan.toml` :: `host_resident_region_execution` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_host_resident", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 44 | `feat/modules/tiles.plan.toml` :: `outlined_region_execution` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 45 | `feat/modules/tiles.plan.toml` :: `native_region_invocation` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_native", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 46 | `feat/modules/tiles.plan.toml` :: `native_region_invocation.jit_hot` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_native", "std::jit hot_threshold=0"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 47 | `feat/modules/tiles.plan.toml` :: `host_resident_parallel` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_host_resident", "std::prl bytecode=false"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 48 | `feat/modules/tiles.plan.toml` :: `native_parallel` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_native", "std::prl"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 49 | `feat/modules/tiles.plan.toml` :: `native_parallel.scheduler` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_native", "std::prl bytecode=false"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 50 | `feat/modules/tiles.plan.toml` :: `native_parallel.linear` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_native", "std::prl linear=true"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 51 | `feat/modules/tiles.plan.toml` :: `gpu_preference.no_device` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 52 | `feat/modules/tiles.plan.toml` :: `preferred_resident_execution` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_preferred", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 53 | `feat/modules/tiles.plan.toml` :: `public_region_pass` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::compile", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 54 | `feat/opt/e9.plan.toml` :: `rc02_seed9.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 55 | `feat/opt/e9.plan.toml` :: `rc02_seed9.specialize_inline_fold` | ["${case}", "--gc", "kind=generational", "std::cxx::specialize", "std::cxx::inline", "std::cxx::fold", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 56 | `feat/opt/e9.plan.toml` :: `rc04_seed251.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 57 | `feat/opt/e9.plan.toml` :: `rc04_seed251.inline` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 58 | `feat/opt/e9.plan.toml` :: `rc05_seed256.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 59 | `feat/opt/e9.plan.toml` :: `rc05_seed256.opt` | ["${case}", "--gc", "kind=generational", "std::opt", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 60 | `feat/opt/e9.plan.toml` :: `rc07_seed140.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 61 | `feat/opt/e9.plan.toml` :: `rc07_seed140.inline_dce` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "std::cxx::dce", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 62 | `feat/opt/e9.plan.toml` :: `rc09_seed15.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 63 | `feat/opt/e9.plan.toml` :: `rc09_seed15.inline_fold` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "std::cxx::fold", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 64 | `feat/opt/e9.plan.toml` :: `rc24_seed131.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 65 | `feat/opt/e9.plan.toml` :: `rc24_seed131.devirtualize_inline_fold` | ["${case}", "--gc", "kind=generational", "std::cxx::devirtualize", "std::cxx::inline", "std::cxx::fold", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 66 | `feat/opt/e9.plan.toml` :: `rc25_seed141.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 67 | `feat/opt/e9.plan.toml` :: `rc25_seed141.inline_fold` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "std::cxx::fold", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 68 | `feat/opt/e9.plan.toml` :: `rc26_seed417.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 69 | `feat/opt/e9.plan.toml` :: `rc26_seed417.inline_fold` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "std::cxx::fold", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 70 | `feat/opt/e9.plan.toml` :: `rc27_seed419.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 71 | `feat/opt/e9.plan.toml` :: `rc27_seed419.inline_cse` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "std::cxx::cse", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 72 | `feat/opt/e9.plan.toml` :: `rc28_seed484.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 73 | `feat/opt/e9.plan.toml` :: `rc28_seed484.inline_fold` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "std::cxx::fold", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 74 | `feat/opt/e9.plan.toml` :: `rc29_seed311.without_the_pass` | ["${case}", "--gc", "kind=generational", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 75 | `feat/opt/e9.plan.toml` :: `rc29_seed311.macro_inline` | ["${case}", "--gc", "kind=generational", "std::macro", "std::cxx::inline", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 76 | `feat/opt/e9.plan.toml` :: `rc29_seed311.macro_only` | ["${case}", "--gc", "kind=generational", "std::macro", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 77 | `feat/opt/e9.plan.toml` :: `rc29_seed311.inline_only` | ["${case}", "--gc", "kind=generational", "std::cxx::inline", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 78 | `feat/para/handoff.plan.toml` :: `shapes.prl_gc_stress_generational` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "-t", "4", "${case}", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 79 | `feat/para/prl_handoff_functional.plan.toml` :: `prl.gc_stress_generational` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "-t", "4", "${case}", "${run_prl_gc_stats1}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 80 | `gpu/tiles.plan.toml` :: `aggregate_outputs.nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::nvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 81 | `gpu/tiles.plan.toml` :: `aggregate_outputs.fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 82 | `gpu/tiles.plan.toml` :: `aggregate_outputs.jit` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 83 | `gpu/tiles.plan.toml` :: `value_gradient.nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::nvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 84 | `gpu/tiles.plan.toml` :: `value_gradient.fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 85 | `gpu/tiles.plan.toml` :: `value_gradient.jit` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 86 | `gpu/tiles.plan.toml` :: `resident_transfers.nvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::nvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 87 | `gpu/tiles.plan.toml` :: `resident_transfers.fvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 88 | `gpu/tiles.plan.toml` :: `resident_transfers.jit` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 89 | `gpu/tiles.plan.toml` :: `resident_compute.nvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::nvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 90 | `gpu/tiles.plan.toml` :: `resident_compute.fvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 91 | `gpu/tiles.plan.toml` :: `resident_compute.jit` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 92 | `gpu/tiles.plan.toml` :: `resident_outputs.nvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::nvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 93 | `gpu/tiles.plan.toml` :: `resident_outputs.fvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 94 | `gpu/tiles.plan.toml` :: `resident_outputs.jit` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 95 | `gpu/tiles.plan.toml` :: `resident_scalars.nvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::nvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 96 | `gpu/tiles.plan.toml` :: `resident_scalars.fvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 97 | `gpu/tiles.plan.toml` :: `resident_scalars.jit` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 98 | `gpu/tiles.plan.toml` :: `scalar_arithmetic.nvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::nvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 99 | `gpu/tiles.plan.toml` :: `scalar_arithmetic.fvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 100 | `gpu/tiles.plan.toml` :: `scalar_arithmetic.jit` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "std::jit"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 101 | `perf/gc.plan.toml` :: `gc_timeit_cycles.generational` | ["--passes", "std::profile gc_stats=1 report=false hints=false,std::nvm", "--gc", "kind=generational", "--timeit", "std::nvm/10", "${case}", "--arg", "reps=200000", "--diag-format", "json"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 102 | `perf/gc.plan.toml` :: `gc_soak_long.generational` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "rows=20000", "--arg", "reps=2000000", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 103 | `perf/gc.plan.toml` :: `gc_live_gb.generational` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "mb=1024", "--arg", "reps=20", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 104 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_major_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 105 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_major_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 106 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_major_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 107 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_minor_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 108 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_minor_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 109 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_minor_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 110 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_both_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 111 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_both_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 112 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_both_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 113 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_major_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 114 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_major_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 115 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_major_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 116 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_minor_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 117 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_minor_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 118 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_minor_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 119 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_both_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 120 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_both_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 121 | `perf/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_both_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 122 | `stress/gpu/tiles_regions.plan.toml` :: `compiled_region_fresh_inputs_and_captures` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::compile", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 123 | `stress/gpu/tiles_regions.plan.toml` :: `resident_cpu_gpu_chain` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 124 | `stress/gpu/tiles_regions.plan.toml` :: `resident_fallback_fault` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 125 | `stress/gpu/tiles_regions.plan.toml` :: `outlined_execution` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_gpu", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 126 | `stress/gpu/tiles_regions.plan.toml` :: `outlined_resident_execution` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_resident", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 127 | `stress/gpu/tiles_regions.plan.toml` :: `preferred_resident_execution` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::test_outline_preferred", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 128 | `stress/gpu/tiles_regions.plan.toml` :: `public_region_pass` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "tiles::compile", "${backend}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 129 | `stress/mm/gc.plan.toml` :: `gc.manual_collect_passes` | ["--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::major", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 130 | `stress/mm/gc.plan.toml` :: `gc.young_copying_major_stress_heap` | ["--gc-stress", "alloc=5,safepoint=1,kind=major", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young`, `copying` | 现在测：年轻代拷贝下的堆存活；V1 后没有年轻代，条目本身要重设 |
| 131 | `stress/mm/gc.plan.toml` :: `gc.young_copying_both_stress_heap` | ["--gc-stress", "alloc=5,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young`, `copying` | 现在测：年轻代拷贝下的堆存活；V1 后没有年轻代，条目本身要重设 |
| 132 | `stress/mm/gc.plan.toml` :: `gc.foreign_resource_lifetime` | ["--gc-check", "poison,verify=both", "--gc", "kind=generational", "${case}", "std::gc::foreign_resource"] | 删 `"--gc", "kind=generational"`，断言不动 | — | 名字不动 |
| 133 | `stress/mm/gc.plan.toml` :: `gc.macro_constants.moving_stress.nvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 134 | `stress/mm/gc.plan.toml` :: `gc.macro_constants.moving_stress.fvm` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 135 | `stress/mm/gc.plan.toml` :: `gc.macro_constants.moving_stress.prl` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 136 | `stress/mm/gc.plan.toml` :: `gc.macro_constants.moving_stress.jit` | ["--gc-stress", "alloc=1,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_jit}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 137 | `stress/mm/gc.plan.toml` :: `gc.born_old.moving_stress.nvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc", "large_threshold_kb=4,kind=generational", "${case}", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 138 | `stress/mm/gc.plan.toml` :: `gc.born_old.moving_stress.fvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc", "large_threshold_kb=4,kind=generational", "${case}", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 139 | `stress/mm/gc.plan.toml` :: `gc.born_old.moving_stress.prl` | ["--gc-stress", "safepoint=1,kind=minor", "--gc", "large_threshold_kb=4,kind=generational", "--threads", "${cores}", "${case}", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 140 | `stress/mm/gc.plan.toml` :: `gc.runtime_graph_constants.moving.nvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 141 | `stress/mm/gc.plan.toml` :: `gc.runtime_graph_constants.moving.fvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 142 | `stress/mm/gc.plan.toml` :: `gc.live_table.generational.nvm` | ["--gc", "kind=generational", "${case}", "--arg", "rows=56000", "--arg", "reps=2", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 143 | `stress/mm/gc.plan.toml` :: `gc.live_table.generational.fvm` | ["--gc", "kind=generational", "${case}", "--arg", "rows=56000", "--arg", "reps=2", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 144 | `stress/mm/gc.plan.toml` :: `gc.live_table.generational.prl` | ["--gc", "kind=generational", "${case}", "--arg", "rows=56000", "--arg", "reps=2", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 待定（需要 V1 后读一次断言） |
| 145 | `stress/mm/gc.plan.toml` :: `gc.macro_round_lifetime.moving_stress.nvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 146 | `stress/mm/gc.plan.toml` :: `gc.macro_round_lifetime.moving_stress.fvm` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 147 | `stress/mm/gc.plan.toml` :: `gc.macro_round_lifetime.moving_stress.jit` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_jit}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 148 | `stress/mm/gc.plan.toml` :: `gc.macro_round_lifetime.moving_stress.prl` | ["--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::macro", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 149 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_major_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 150 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_major_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 151 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_major_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 152 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_both_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 153 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_both_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 154 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_both_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 155 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_major_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 156 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_major_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 157 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_major_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 158 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_minor_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 159 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_minor_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 160 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_minor_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 161 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_both_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 162 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_both_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 163 | `stress/mm/gc_collections.plan.toml` :: `gc.collections_tiny_both_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 164 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_major_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 165 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_major_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 166 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_major_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 167 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_minor_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 168 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_minor_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 169 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_minor_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 170 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_both_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 171 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_both_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 172 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tree_both_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 173 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_major_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 174 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_major_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 175 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_major_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=major", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 176 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_minor_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 177 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_minor_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 178 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_minor_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=minor", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `minor`, `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 179 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_both_young_nvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 180 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_both_young_fvm` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "${case}", "std::gc::verify", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 181 | `stress/mm/gc_collections.plan.toml` :: `gc.collection_trees_tiny_both_young_prl` | ["--gc-stress", "alloc=3,safepoint=1,kind=both", "--gc-check", "verify=both", "--coll", "validate=on,leaf=2,fanout=4", "--gc", "kind=generational", "--threads", "${cores}", "${case}", "std::gc::verify", "std::prl gc_stress=true"] | 删 `"--gc", "kind=generational"`，断言不动 | `young` | --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 |
| 182 | `stress/mm/gc_root_window.plan.toml` :: `root_window.gru_lite.moving_stress` | ["--gc", "kind=generational", "--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "${case}", "std::cxx::specialize", "std::opt", "tensor::fuse", "std::cxx::dce", "std::cxx::fold", "std::macro", "std::cxx::devirtualize", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 183 | `stress/mm/gc_root_window.plan.toml` :: `root_window.residual_mlp.moving_stress` | ["--gc", "kind=generational", "--gc-stress", "safepoint=1,kind=minor", "--gc-check", "verify=both", "${case}", "std::cxx::specialize", "std::opt", "tensor::fuse", "std::cxx::dce", "std::cxx::fold", "std::macro", "std::cxx::devirtualize", "std::fvm"] | 删 `"--gc", "kind=generational"`，断言不动 | `moving` | 待定（需要 V1 后读一次断言） |
| 184 | `stress/mm/gc_soak.plan.toml` :: `gc_soak.generational.3000.nvm` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "rows=20000", "--arg", "reps=3000", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 185 | `stress/mm/gc_soak.plan.toml` :: `gc_soak.generational.3000.fvm` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "rows=20000", "--arg", "reps=3000", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 186 | `stress/mm/gc_soak.plan.toml` :: `gc_soak.generational.3000.prl` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "rows=20000", "--arg", "reps=3000", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 187 | `stress/mm/gc_soak.plan.toml` :: `gc_soak.generational.12000.fvm` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "rows=20000", "--arg", "reps=12000", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 188 | `stress/mm/gc_soak.plan.toml` :: `gc_live_large.generational.nvm` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "mb=48", "--arg", "reps=10", "${run_nvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 189 | `stress/mm/gc_soak.plan.toml` :: `gc_live_large.generational.fvm` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "mb=48", "--arg", "reps=10", "${run_fvm}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 190 | `stress/mm/gc_soak.plan.toml` :: `gc_live_large.generational.prl` | ["--gc", "kind=generational", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "mb=48", "--arg", "reps=10", "${run_prl}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 191 | `stress/mm/gc_soak.plan.toml` :: `gc_prl_blocked_worker.generational` | ["--gc", "kind=generational", "-t", "2", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "millis=1200", "--arg", "rounds=4000", "${run_prl_gc_stats1}"] | 删 `"--gc", "kind=generational"`，断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 192 | `stress/mm/gc_soak.plan.toml` :: `gc_heap_limit.generational.nvm` | ["--gc", "kind=generational,heap_limit_mb=64", "${case}", "--arg", "mb=256", "--arg", "reps=10", "${run_nvm}"] | 删 `kind=generational,` 一词，`heap_limit_mb=64` 留；断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 193 | `stress/mm/gc_soak.plan.toml` :: `gc_heap_limit.generational.fvm` | ["--gc", "kind=generational,heap_limit_mb=64", "${case}", "--arg", "mb=256", "--arg", "reps=10", "${run_fvm}"] | 删 `kind=generational,` 一词，`heap_limit_mb=64` 留；断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |
| 194 | `stress/mm/gc_soak.plan.toml` :: `gc_heap_limit.generational.fits` | ["--gc", "kind=generational,heap_limit_mb=64", "${case}", "--arg", "mb=16", "--arg", "reps=300", "${run_fvm}"] | 删 `kind=generational,` 一词，`heap_limit_mb=64` 留；断言不动 | `generational` | 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 |

## C —— 分代参数、不读数、不传 flag 的 13 条

| # | `plan :: entry` | 参数原文 | 结论 |
|---|---|---|---|
| 1 | `feat/benchmarks/smoke.plan.toml` :: `benchmarks.rq3.rnn_residual` | ["--gc", "nursery_mb=4,large_budget_mb=4,growth_percent=100", "${case}", "std::fvm", "--arg", "n=10"] | 删参数 `nursery_mb=4` `large_budget_mb=4` `growth_percent=100`，断言不动 |
| 2 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.live_fvm` | ["--gc", "nursery_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=200", "--arg", "temp=100000", "${run_fvm}"] | 删参数 `nursery_mb=4`，断言不动 |
| 3 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.live_steps` | ["--gc", "nursery_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=600", "--arg", "temp=100000", "${run_fvm}"] | 删参数 `nursery_mb=4`，断言不动 |
| 4 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.live_nvm` | ["--gc", "nursery_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=200", "--arg", "temp=100000", "${run_nvm}"] | 删参数 `nursery_mb=4`，断言不动 |
| 5 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.churn_fvm` | ["--gc", "nursery_mb=4,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=600", "--arg", "temp=300000", "${run_fvm}"] | 删参数 `nursery_mb=4` `large_budget_mb=4`，断言不动 |
| 6 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.churn_nvm` | ["--gc", "nursery_mb=4,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=600", "--arg", "temp=300000", "${run_nvm}"] | 删参数 `nursery_mb=4` `large_budget_mb=4`，断言不动 |
| 7 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.churn_prl` | ["--gc", "nursery_mb=4,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=600", "--arg", "temp=300000", "std::prl", "gc_stress=true"] | 删参数 `nursery_mb=4` `large_budget_mb=4`，断言不动 |
| 8 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.churn_mark_sweep` | ["--gc", "kind=mark-sweep,nursery_mb=4,growth_percent=100,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=600", "--arg", "temp=300000", "${run_fvm}"] | 删参数 `nursery_mb=4` `growth_percent=100` `large_budget_mb=4`，断言不动 |
| 9 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.churn_nursery8` | ["--gc", "nursery_mb=8", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=600", "--arg", "temp=300000", "${run_fvm}"] | 删参数 `nursery_mb=8`，断言不动 |
| 10 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.views_once` | ["--gc", "nursery_mb=4,growth_percent=25,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=40", "--arg", "temp=100000", "${run_fvm}"] | 删参数 `nursery_mb=4` `growth_percent=25` `large_budget_mb=4`，断言不动 |
| 11 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.adopted_block` | ["--gc", "nursery_mb=4,growth_percent=25,promotion_age=1,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "pause=20", "--arg", "rounds=3000", "--arg", "grow=450000", "${run_fvm}"] | 删参数 `nursery_mb=4` `growth_percent=25` `large_budget_mb=4`，断言不动 |
| 12 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.training_400` | ["--gc", "nursery_mb=4,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=400", "--arg", "batch=1024", "--arg", "width=512", "${run_fvm}"] | 删参数 `nursery_mb=4` `large_budget_mb=4`，断言不动 |
| 13 | `feat/mm/gc_pacing.plan.toml` :: `gc_pacing.training_800` | ["--gc", "nursery_mb=4,large_budget_mb=4", "${case}", "std::profile gc_stats=1 report=false hints=false", "--arg", "steps=800", "--arg", "batch=1024", "--arg", "width=512", "${run_nvm}"] | 删参数 `nursery_mb=4` `large_budget_mb=4`，断言不动 |

## 交叉读数：`--gc-check poison` 的条目

毒化只在“对象会搬家”时有内容：`src/kernel/core/mm/gc_debug.cpp#GenerationalAllocatorWithGC::configureDebug` 第 26-31 行，`poisonAtSafepoints` 且没有年轻代拷贝时直接抛 `safepoint poisoning needs the moving collector (--gc-check poison implies the generational collector)`。所以 V1 之后，凡是要 poison 的条目**启动即抛错**，与它们读不读计数无关。

本表 214 条里有 **5** 条要 poison：`ref.content_survives_collection`、`loops.compiled.moving`、`loops.compiled.round_safepoint`、`gc.remembered_set_minor_copying`、`gc.foreign_resource_lifetime`。它们分布在 A/B 里，不另立一栏；V1 那一笔必须先决定 poison 这个 check 是删掉、还是换成一个分代机制不存在也能读的检查，否则这 5 条会以“抛错”而不是“断言不符”红。

## 名字：说得出“现在测什么”的与说不出的

名字里带过时词的有 **110** 条：能一句话说清现在测什么、给出新名的 **13** 条，待定 **93** 条，名字不含过时词 **104** 条（含 4 条 `removed`，不需要新名）。改名是 V1 的第二笔，每改一条要一条 `moved-entries` 行：`{"old": "<plan id>/<name>", "new": "<plan id>/<new>", "plan": "<path>", "split": false}`。

| 条目 | 新名 | 现在测什么 |
|---|---|---|
| `new_values.rebinding_loop.gc_generational_nvm` | `new_values.rebinding_loop.gc_nvm` | 现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名） |
| `new_values.rebinding_loop.gc_generational_fvm` | `new_values.rebinding_loop.gc_fvm` | 现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名） |
| `new_values.rebinding_loop.gc_generational_prl` | `new_values.rebinding_loop.gc_prl` | 现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名） |
| `new_values.peek.gc_generational` | `new_values.peek.gc` | 现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名） |
| `new_values.sort_rebinding.gc_generational` | `new_values.sort_rebinding.gc` | 现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名） |
| `framed.operators.moving.compiled` | `framed.operators.poison.compiled` | 现在测：safepoint 毒化下编译代码跨过安全点不留过期引用 |
| `loops.compiled.moving` | `loops.compiled.poison` | 现在测：safepoint 毒化下编译代码跨过安全点不留过期引用 |
| `mm.moves.generational_moves` | `mm.moves.nothing_moves` | 现在测：一次运行结束时没有任何对象被搬动 |
| `json.gc.forced_minor.nvm` | `json.gc.forced.nvm` | 现在测：构造这些值时强制一次收集 |
| `json.gc.forced_minor.fvm` | `json.gc.forced.fvm` | 现在测：构造这些值时强制一次收集 |
| `json.gc.forced_minor.prl` | `json.gc.forced.prl` | 现在测：构造这些值时强制一次收集 |
| `json.gc_macro.forced_minor.nvm` | `json.gc_macro.forced.nvm` | 现在测：构造这些值时强制一次收集 |
| `json.gc_macro.forced_minor.fvm` | `json.gc_macro.forced.fvm` | 现在测：构造这些值时强制一次收集 |

**待定的按家族列一句为什么**（不硬编名字）：

- 去词后只剩一个词，名字要另起 —— 1 条：`gc_generational`
- 待定（需要 V1 后读一次断言） —— 28 条：`json.gc.generational.nvm`、`json.gc.generational.fvm`、`json.gc.generational.prl`、`json.gc_macro.generational.nvm`、`json.gc_macro.generational.fvm`、`shapes.prl_gc_stress_generational`、`prl.gc_stress_generational`、`gc_timeit_cycles.generational`、`gc_soak_long.generational`、`gc_live_gb.generational`、`gc.macro_constants.moving_stress.nvm`、`gc.macro_constants.moving_stress.fvm`、`gc.macro_constants.moving_stress.prl`、`gc.macro_constants.moving_stress.jit`、`gc.born_old.moving_stress.nvm`、`gc.born_old.moving_stress.fvm`、`gc.born_old.moving_stress.prl`、`gc.runtime_graph_constants.moving.nvm`、`gc.runtime_graph_constants.moving.fvm`、`gc.live_table.generational.nvm`、`gc.live_table.generational.fvm`、`gc.live_table.generational.prl`、`gc.macro_round_lifetime.moving_stress.nvm`、`gc.macro_round_lifetime.moving_stress.fvm`、`gc.macro_round_lifetime.moving_stress.jit`、`gc.macro_round_lifetime.moving_stress.prl`、`root_window.gru_lite.moving_stress`、`root_window.residual_mlp.moving_stress`
- --gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并 —— 51 条：`gc.collection_trees_tree_major_young_nvm`、`gc.collection_trees_tree_major_young_fvm`、`gc.collection_trees_tree_major_young_prl`、`gc.collection_trees_tree_minor_young_nvm`、`gc.collection_trees_tree_minor_young_fvm`、`gc.collection_trees_tree_minor_young_prl`、`gc.collection_trees_tree_both_young_nvm`、`gc.collection_trees_tree_both_young_fvm`、`gc.collection_trees_tree_both_young_prl`、`gc.collection_trees_tiny_major_young_nvm`、`gc.collection_trees_tiny_major_young_fvm`、`gc.collection_trees_tiny_major_young_prl`、`gc.collection_trees_tiny_minor_young_nvm`、`gc.collection_trees_tiny_minor_young_fvm`、`gc.collection_trees_tiny_minor_young_prl`、`gc.collection_trees_tiny_both_young_nvm`、`gc.collection_trees_tiny_both_young_fvm`、`gc.collection_trees_tiny_both_young_prl`、`gc.collections_major_young_nvm`、`gc.collections_major_young_fvm`、`gc.collections_major_young_prl`、`gc.collections_both_young_nvm`、`gc.collections_both_young_fvm`、`gc.collections_both_young_prl`、`gc.collections_tiny_major_young_nvm`、`gc.collections_tiny_major_young_fvm`、`gc.collections_tiny_major_young_prl`、`gc.collections_tiny_minor_young_nvm`、`gc.collections_tiny_minor_young_fvm`、`gc.collections_tiny_minor_young_prl`、`gc.collections_tiny_both_young_nvm`、`gc.collections_tiny_both_young_fvm`、`gc.collections_tiny_both_young_prl`、`gc.collection_trees_tree_major_young_nvm`、`gc.collection_trees_tree_major_young_fvm`、`gc.collection_trees_tree_major_young_prl`、`gc.collection_trees_tree_minor_young_nvm`、`gc.collection_trees_tree_minor_young_fvm`、`gc.collection_trees_tree_minor_young_prl`、`gc.collection_trees_tree_both_young_nvm`、`gc.collection_trees_tree_both_young_fvm`、`gc.collection_trees_tree_both_young_prl`、`gc.collection_trees_tiny_major_young_nvm`、`gc.collection_trees_tiny_major_young_fvm`、`gc.collection_trees_tiny_major_young_prl`、`gc.collection_trees_tiny_minor_young_nvm`、`gc.collection_trees_tiny_minor_young_fvm`、`gc.collection_trees_tiny_minor_young_prl`、`gc.collection_trees_tiny_both_young_nvm`、`gc.collection_trees_tiny_both_young_fvm`、`gc.collection_trees_tiny_both_young_prl`
- 现在测：年轻代拷贝下的堆存活；V1 后没有年轻代，条目本身要重设 —— 2 条：`gc.young_copying_major_stress_heap`、`gc.young_copying_both_stress_heap`
- 同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并 —— 11 条：`gc_soak.generational.3000.nvm`、`gc_soak.generational.3000.fvm`、`gc_soak.generational.3000.prl`、`gc_soak.generational.12000.fvm`、`gc_live_large.generational.nvm`、`gc_live_large.generational.fvm`、`gc_live_large.generational.prl`、`gc_prl_blocked_worker.generational`、`gc_heap_limit.generational.nvm`、`gc_heap_limit.generational.fvm`、`gc_heap_limit.generational.fits`

## 附：生成本页的脚本

````js
// 生成 internal/work/release-0-3-0/v1-assert-table.cn.md：V1 前要改的条目表，按“断言内容”切。
//
// 口径（决策者的判据，D-1207-369 裁定、D-1207-373 过表）：不看名字，看断言内容——
//   A：期望输出或 verify 里读到“移动 / 晋升 / 年轻代 / 记忆集 / 小回收计数” ⇒ 钉分代行为；
//   B：只是传 `--gc kind=generational` 去跑别的功能 ⇒ 删 flag，断言一字不动；
//   C：用 `nursery_mb=`/`growth_percent=`/`large_budget_mb=` 这类分代参数选/调收集器、断言不读数。
//
// 跑法：node v1-assert-table.mjs [仓库根]（本脚本放在 internal/work/release-0-3-0/ 里时，省略参数即可）
//   读 test/plans 整棵树；输出写到标准输出，重定向即成页（见文件末尾）。
//   本脚本不 import 仓库里的任何东西，只用 Node 自带的 fs / path / url。
import fs from 'node:fs'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const here = path.dirname(fileURLToPath(import.meta.url))
const ROOT = process.argv[2] ? path.resolve(process.argv[2]) : path.resolve(here, '../../..')
const PLANS = path.join(ROOT, 'test/plans')

function* planFiles(dir) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true })) {
    const p = path.join(dir, e.name)
    if (e.isDirectory()) yield* planFiles(p)
    else if (e.name.endsWith('.plan.toml')) yield p
  }
}
function blocks(text) {
  const out = []
  let cur = { lines: [], isDefault: true }
  for (const line of text.split(/\r?\n/)) {
    if (/^\s*\[\[tests\]\]\s*$/.test(line)) { out.push(cur); cur = { lines: [], isDefault: false }; continue }
    if (/^\s*\[[^\[]/.test(line)) { out.push(cur); cur = { lines: [], isDefault: true }; continue }
    cur.lines.push(line)
  }
  out.push(cur)
  return out
}

const MARK = {
  move: /MOVED |gc-check",\s*"moves"/,
  minor: /gc\.minor/,
  young: /youngCopying|young-copying/,
  remembered: /gc\.remembered_set/,
  promoted: /gc_promoted_blocks/,
  flag: /kind=generational/,
  knobs: /nursery_mb|growth_percent|large_budget_mb/,
}

const rows = []
for (const file of planFiles(PLANS)) {
  const bs = blocks(fs.readFileSync(file, 'utf8'))
  const defText = bs.filter((b) => b.isDefault).map((b) => b.lines.join('\n')).join('\n')
  const defArgs = (defText.match(/^\s*args\s*=\s*(.+)$/m) || [])[1] || ''
  for (const b of bs) {
    if (b.isDefault) continue
    const t = b.lines.join('\n')
    const nm = t.match(/^\s*name\s*=\s*"([^"]*)"/m)
    if (!nm) continue
    const field = (f) => { const m = t.match(new RegExp('^\\s*' + f + '\\s*=\\s*(.+)$', 'm')); return m ? m[1].trim() : '' }
    const ownArgs = field('args')
    const args = ownArgs || defArgs
    const expects = ['expect_exit', 'expect_stdout_contains', 'expect_stdout_starts_with', 'expect_output_contains', 'expect_stderr_contains', 'expect_output_not_contains', 'expect_stdout_exact']
      .map((f) => [f, field(f)]).filter(([, v]) => v)
    const all = args + '\n' + expects.map(([, v]) => v).join('\n')
    const hit = (k) => MARK[k].test(all)
    const reads = ['move', 'minor', 'young', 'remembered', 'promoted'].filter(hit)
    const verdict = reads.length ? 'A' : hit('flag') ? 'B' : hit('knobs') ? 'C' : null
    if (!verdict) continue
    rows.push({
      file: path.relative(ROOT, file).replace(/\\/g, '/'),
      name: nm[1],
      args: args.replace(/\s+/g, ' '),
      reads,
      verdict,
      evidence: (all.split('\n').find((l) => reads.some((k) => MARK[k].test(l)))
        || all.split('\n').find((l) => MARK.flag.test(l))
        || all.split('\n').find((l) => MARK.knobs.test(l)) || '').trim(),
      expect: expects.map(([f, v]) => f + ' = ' + v).join(' | '),
      ownArgs: ownArgs !== '',
      compound: (all.match(/"kind=generational,([^"]*)"/) || [])[1] || '',
      knobs: [...new Set((all.match(/(nursery_mb|growth_percent|large_budget_mb)=[0-9.]+/g) || []))],
    })
  }
}

const SEG = /^(generational|promoted|young|minor|copying|remembered|moving)$/i
const planId = (file) => file.replace('test/plans/', '').replace(/\.plan\.toml$/, '').replace(/\//g, '.')

// 决策者 D-1207-373 ①：这 4 条的主题随分代机制一起消失，标 removed，why 写“谁把主题带走”。
const REMOVED = {
  'gc.remembered_set_minor_copying': 'the remembered set goes with the write barrier; after V1 a value is never copied between spaces, so an old object holding a young child is not a case that can exist',
  'gc_pacing.promoted_fvm': 'there are no promotions to pace: a value is not copied from a young space to an old one, so a promoted-block budget bounds nothing',
  'gc_pacing.promoted_steps': 'the same window at 600 steps measures the same gone thing: no promotion, no promoted-block budget to keep at its floor',
  'gc_pacing.promoted_floor': 'large_budget_mb is the floor of a promoted-block budget, and V1 has no promotions for it to floor',
}

function nameDecision(r) {
  const stale = [...new Set(r.name.split(/[._]/).filter((w) => SEG.test(w)))]
  if (!stale.length || REMOVED[r.name]) return { stale, newName: '', why: '' }
  const n = r.name
  if (n === 'mm.moves.generational_moves') return { stale, newName: 'mm.moves.nothing_moves', why: '现在测：一次运行结束时没有任何对象被搬动' }
  if (/gc_generational/.test(n)) return { stale, newName: n.replace('gc_generational', 'gc'), why: '现在测：同一用例在一次强制收集下（收集器只剩一个，不必再点名）' }
  if (/forced_minor/.test(n)) return { stale, newName: n.replace('forced_minor', 'forced'), why: '现在测：构造这些值时强制一次收集' }
  if (/numeric_permissions_moving_gc/.test(n)) return { stale, newName: n.replace('moving_gc', 'gc'), why: '现在测：权限判定与一次收集的组合' }
  if (/moving/.test(n) && /framed|loops/.test(n)) return { stale, newName: n.replace(/moving/g, 'poison'), why: '现在测：safepoint 毒化下编译代码跨过安全点不留过期引用' }
  if (/^(gc_soak|gc_live_large|gc_prl_blocked_worker|gc_heap_limit)\./.test(n)) return { stale, newName: '', why: '同 plan 里有 mark_sweep 孪生条目；V1 后两半的差别消失，先要判合并' }
  if (/gc_collections/.test(r.file) && /young|minor|both|major/.test(n)) return { stale, newName: '', why: '--gc-stress kind= 是另一张卡；V1 后 both/major/minor 与 young/stable 的区分不存在，先要判合并' }
  if (/young_copying/.test(n)) return { stale, newName: '', why: '现在测：年轻代拷贝下的堆存活；V1 后没有年轻代，条目本身要重设' }
  return { stale, newName: '', why: '待定（需要 V1 后读一次断言）' }
}

function afterV1(r) {
  const t = []
  if (r.reads.includes('move')) t.push(/"MOVED moved="/.test(r.expect)
    ? '"MOVED moved=" → "MOVED moved=0 promoted=0"，not-contains 那句删'
    : '不变：已经断 MOVED moved=0 promoted=0，V1 让这句话继续真')
  if (r.reads.includes('young')) t.push('两个 needle 换成 V1 打印的 mode 词（或删掉这两个 needle），allocInterval/GC summary/regions 留')
  if (r.reads.includes('remembered')) t.push('记忆集 pass 随写屏障一起删，条目失去主题')
  if (r.reads.includes('promoted')) t.push('晋升计数 V1 没有，条目的主题是分代节奏')
  if (r.reads.includes('minor')) t.push('"kind":"gc.minor" needle 与 std::gc::minor 词删')
  return t.join('；')
}

function conclusion(r) {
  if (r.verdict === 'A') {
    if (REMOVED[r.name]) return '§removed§：§moved-entries§ 行 §{old, plan, removed: true, why}§，不带 §new§'
    if (r.name === 'gc.config_and_summary') return '删 §"youngCopying": true§ 与 §mode: young-copying§ 两个 needle，其余 needle 不动'
    if (r.name === 'mm.moves.mark_sweep_moves_nothing') return '不动（它已经断 MOVED moved=0 promoted=0，V1 让这句话继续真）'
    if (r.name === 'mm.moves.generational_moves') return '§"MOVED moved="§ → §"MOVED moved=0 promoted=0"§，not-contains 那句删；改名见名字一节'
    return '改写断言'
  }
  if (r.verdict === 'C') return '删参数 ' + r.knobs.map((k) => '§' + k + '§').join(' ') + '，断言不动'
  return r.compound
    ? '删 §kind=generational,§ 一词，§' + r.compound + '§ 留；断言不动'
    : '删 §"--gc", "kind=generational"§，断言不动'
}

const BQ = (s) => s.replace(/§/g, '`')
const page = []
const push = (s) => page.push(BQ(s))
// 名字的二次判定：去词后只剩一个词的、或与同 plan 另一条去词后同名的，都退回“待定”。
const decisions = new Map()
for (const r of rows) decisions.set(r, nameDecision(r))
const taken = new Map()
for (const r of rows) {
  const d = decisions.get(r)
  if (!d.newName) continue
  if (d.newName.split(/[._]/).filter(Boolean).length < 2) { d.newName = ''; d.why = '去词后只剩一个词，名字要另起'; continue }
  const key = r.file + '::' + d.newName
  taken.set(key, (taken.get(key) || 0) + 1)
}
for (const r of rows) {
  const d = decisions.get(r)
  if (d.newName && taken.get(r.file + '::' + d.newName) > 1) { d.newName = ''; d.why = '与同 plan 的条目去词后同名，名字要另起' }
}
const fmt = (v) => (v === '' ? '—' : v.replace(/\|/g, '\\|').replace(/\n/g, ' '))
const by = (v) => rows.filter((r) => r.verdict === v)
const A = by('A'), B = by('B'), C = by('C')
const named = rows.filter((r) => decisions.get(r).newName !== '')
const pending = rows.filter((r) => { const d = decisions.get(r); return d.stale.length && d.newName === '' && !REMOVED[r.name] })
const noStale = rows.filter((r) => decisions.get(r).stale.length === 0)
const staleCount = rows.filter((r) => decisions.get(r).stale.length).length

push(`# V1 前要改的条目：按断言内容切`)
push('')
push('本页是 V1 那一笔的改写清单，写给决策者先看、协调者据此放行。口径是决策者的判据（`D-1207-369` 裁定、`D-1207-373` 过表）：**不看名字，看断言内容**。')
push('')
push('- **A**：期望输出或 `verify` 里读到“移动 / 晋升 / 年轻代 / 记忆集 / 小回收计数” ⇒ 钉分代行为，改写成 V1 下成立的读数；主题随分代机制一起消失的标 `removed`。')
push('- **B**：只是传 `--gc kind=generational` 去跑别的功能 ⇒ 删 flag，断言一字不动。')
push('- **C**：用 `nursery_mb=` / `growth_percent=` / `large_budget_mb=` 这类分代参数选/调收集器，断言不读任何计数 ⇒ 参数删掉，断言不动。')
push('')
push('读自集成树（`std::gc::minor` 删除那一笔之后）。在未含那一笔的树上重跑本节末的脚本会多出 `gc.manual_collect_passes` 一条 A —— 它那时还带着 `"kind":"gc.minor"` needle，于是 A 8 / B 193，总数仍是 214。')
push('')
push('## 条数怎么数出来的')
push('')
push('```')
push("git grep -c 'kind=generational' -- test/plans          199 处 / 22 个文件")
push('  − 2 处  feat/opt/e9.plan.toml 的注释行')
push('  − 1 处  feat/tools/cli_removed_options.plan.toml 的 desc（讲的正是这个选项被拒）')
push('  = 196 条条目真的在 args 里传了这个 flag')
push('      其中 2 条同时读分代事实（gc.config_and_summary、gc.remembered_set_minor_copying）→ A')
push('      → B = 194')
push('  + 5 条 不传 flag、但断言读分代事实 → A')
push('  + 13 条 用分代参数、不传 flag、断言不读数 → C')
push('  = 214 条 / 24 个 plan 文件')
push('```')
push('')
push('没有一条的 flag 写在 plan 的 `[defaults] args` 里：196 条都是自己 `args` 里的那一处，所以 B 是逐条一处的删除。')
push(`本页共 **${rows.length}** 条：**A ${A.length}** / **B ${B.length}** / **C ${C.length}**。`)
push('')
push('## 参数解析的读数（C 为什么是“删参数”而不是“连条目一起去”）')
push('')
push('`--gc` 的键在 `src/tools/camel-cli/config.cpp#applyMachineSpecs` 的 `gcKeys` 表里（第 667-676 行：`kind`、`nursery_mb`、`promotion_age`、`large_threshold_kb`、`large_budget_mb`、`growth_percent`、`heap_limit_mb`、`graph_mb`）。表里没有的键在同一个函数的 `take` 里被拒（第 694-701 行走 `explainCommaSpace`），函数上方的注释把这条写死了：“a key neither knows is refused here rather than silently ignored”（第 630-631 行）。')
push('')
push('⇒ V1 把 `nursery_mb`/`growth_percent`/`large_budget_mb` 从 `gcKeys` 里去掉之后，传进来是**报错退出**，不是被忽略；所以 C 的 13 条必须删参数，否则红。')
push('')
push('## 删 flag 之后还要多删的一个词：`--gc promotion_age=`')
push('')
push('表里 6 条在 `--gc kind=generational` 旁边还带着 `--gc promotion_age=1`。这个词的唯一消费者是晋升年龄（`src/kernel/core/mm/gen.cpp` 第 74、89-91 行设阈值，第 495、545 行的自检按它循环），V1 没有晋升 ⇒ 它也要一起删，否则同样被 `--gc` 的键表拒掉。')
push('')
push('同一批里还出现的 `--gc large_threshold_kb=`（3 条）与 `--gc heap_limit_mb=`（3 条）**留**：前者的消费者是大对象分类（`src/kernel/core/mm/mm.cpp` 第 277 行、`src/kernel/include/camel/core/mm.h` 第 124 行“what counts as a large object”），后者是整个堆的上限，都不是“分代”这件事。')
push('')
push(`## A —— 钉分代行为的 ${A.length} 条`)
push('')
push('| # | `plan :: entry` | 判它的那一行原文 | 今天 | V1 后 | 名字里过时的词 | 结论 |')
push('|---|---|---|---|---|---|---|')
A.forEach((r, i) => {
  const d = decisions.get(r)
  push(`| ${i + 1} | \`${r.file.replace('test/plans/', '')}\` :: \`${r.name}\` | ${fmt(r.evidence)} | ${fmt(r.expect)} | ${fmt(afterV1(r))} | ${d.stale.length ? d.stale.map((w) => '`' + w + '`').join(', ') : '—'} | ${conclusion(r)} |`)
})
push('')
push('### `removed` 的四条与它们的 `why`')
push('')
push('形状：`{ "old": "<plan id>/<name>", "plan": "<path>", "removed": true, "why": "<一句>" }`，**不带 `new`**（带 `new` 是矛盾）。')
push('')
push('| 条目 | `why` |')
push('|---|---|')
for (const [n, why] of Object.entries(REMOVED)) push(`| \`${n}\` | ${fmt(why)} |`)
push('')
push('**检查器还有一条要求，第四条满足不了，要决策者定。** `test/selection/moved-entries.json` 的 `removed` 行要求“批后没有任何条目还跑它用过的 `case` 文件”（`scripts/check-moved-entries.mjs` 第 36-40 行）。读数是：`gc_promoted_blocks.cml` 只有这 3 条在跑 ⇒ 三条一起删满足；`gc_fib10.cml` 还有 6 条存活条目在跑（`gc.verify_stress_nvm`、`gc.verify_stress_fvm`、`gc.snapshot_json`、`gc.config_and_summary`、`gc.foreign_resource_lifetime`、`gc.poison_selftest`）⇒ `gc.remembered_set_minor_copying` 的 `removed` 行会被检查器拒。二选一：换 `merged` 行，或放开这条检查（都超出车道，报给决策者）。')
push('')
push(`## B —— 只传 flag 的 ${B.length} 条`)
push('')
push('| # | `plan :: entry` | 那一处 flag 的原文 | 结论 | 名字里过时的词 | 按现在测什么起的名字 |')
push('|---|---|---|---|---|---|')
B.forEach((r, i) => {
  const d = decisions.get(r)
  const newCol = d.newName ? '`' + d.newName + '`（' + d.why + '）' : (d.stale.length ? d.why : '名字不动')
  push(`| ${i + 1} | \`${r.file.replace('test/plans/', '')}\` :: \`${r.name}\` | ${fmt(r.evidence)} | ${conclusion(r)} | ${d.stale.length ? d.stale.map((w) => '`' + w + '`').join(', ') : '—'} | ${fmt(newCol)} |`)
})
push('')
push(`## C —— 分代参数、不读数、不传 flag 的 ${C.length} 条`)
push('')
push('| # | `plan :: entry` | 参数原文 | 结论 |')
push('|---|---|---|---|')
C.forEach((r, i) => push(`| ${i + 1} | \`${r.file.replace('test/plans/', '')}\` :: \`${r.name}\` | ${fmt(r.args)} | ${conclusion(r)} |`))
push('')
push('## 交叉读数：`--gc-check poison` 的条目')
push('')
push('毒化只在“对象会搬家”时有内容：`src/kernel/core/mm/gc_debug.cpp#GenerationalAllocatorWithGC::configureDebug` 第 26-31 行，`poisonAtSafepoints` 且没有年轻代拷贝时直接抛 `safepoint poisoning needs the moving collector (--gc-check poison implies the generational collector)`。所以 V1 之后，凡是要 poison 的条目**启动即抛错**，与它们读不读计数无关。')
push('')
const poisonRows = rows.filter((r) => /poison/.test(r.args))
push(`本表 214 条里有 **${poisonRows.length}** 条要 poison：${poisonRows.map((r) => '`' + r.name + '`').join('、')}。它们分布在 A/B 里，不另立一栏；V1 那一笔必须先决定 poison 这个 check 是删掉、还是换成一个分代机制不存在也能读的检查，否则这 ${poisonRows.length} 条会以“抛错”而不是“断言不符”红。`)
push('')
push('## 名字：说得出“现在测什么”的与说不出的')
push('')
push(`名字里带过时词的有 **${staleCount}** 条：能一句话说清现在测什么、给出新名的 **${named.length}** 条，待定 **${pending.length}** 条，名字不含过时词 **${noStale.length}** 条（含 4 条 \`removed\`，不需要新名）。改名是 V1 的第二笔，每改一条要一条 \`moved-entries\` 行：\`{"old": "<plan id>/<name>", "new": "<plan id>/<new>", "plan": "<path>", "split": false}\`。`)
push('')
push('| 条目 | 新名 | 现在测什么 |')
push('|---|---|---|')
for (const r of named) { const d = decisions.get(r); push(`| \`${r.name}\` | \`${d.newName}\` | ${fmt(d.why)} |`) }
push('')
push('**待定的按家族列一句为什么**（不硬编名字）：')
push('')
const fams = new Map()
for (const r of pending) { const d = decisions.get(r); if (!fams.has(d.why)) fams.set(d.why, []); fams.get(d.why).push(r.name) }
for (const [why, names] of fams) push(`- ${why} —— ${names.length} 条：${names.map((n) => '`' + n + '`').join('、')}`)
push('')
push('## 附：生成本页的脚本')
push('')
// 四个反引号开栏：脚本自己含三反引号的围栏行，三反引号会被它截断；这一行直接用原文，不过 § 的转换。
push('````js')
page.push(fs.readFileSync(fileURLToPath(import.meta.url), 'utf8').trimEnd())
push('````')
push('')

process.stdout.write(page.join('\n'))
````
