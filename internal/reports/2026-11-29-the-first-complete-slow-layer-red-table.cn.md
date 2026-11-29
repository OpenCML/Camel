# 第一张完整的 slow 层红表：94 个计划文件整份跑完，4047 条，34 条红

**三句口径先说，数字在后。**

1. **分母是 94 个计划文件的整份 4047 条**（`SLOW_PLANS` 点名的文件，按文件点名 ⇒ 整份跑，连里面的 `fast` 条目也一并跑）；这 4047 条里，**条目自己那一行写 `tier = "slow"` 的只有 867 条**。所以本表的 `total`/`fail` 都**不是**"867 条 slow 用例"的口径，别把两个分母混着引。
2. **本表与 [`2026-11-29-slow-layer-reds-feat`](2026-11-29-slow-layer-reds-feat.cn.md)（788 条口径）不是同一层**：那页的 788 是它那次选择里的 slow 条目数，本页分母是 4047。**两页的红数不得并列相加，也不得互为分母**——选择不同，就不是同一个"全量"。
3. **本表不含 GPU 面**：112 条 skip 里 **88** 条是 `no idle CUDA device`（宿主机 8 张卡都被别的进程占满，占用 ≥1024 MiB），**24** 条是 `precondition not met`（Windows-only 工具在 linux 宿主上不适用）。**跳过的 88 条不是绿，也不是红，是没有读数**——它们要等有闲卡时另取。

另：34 条红里 **33 条**的 `tier` 行说 `slow`，**1 条是 `fast`**（`opt/effects_kept` 的计划头就是 `tier = "fast"`，`pass_written.inventory.nvm` 继承它，只因为"文件点名会整份跑"才露出来）——**报账时那 1 条算快层自己的，别记进慢层**。

**量具红的两条（`collfuzz.quick`、`type_identity.corpus`）同因 `402be4b390`；凡是把整份 stdout 当值的量具都受同一偏移影响，已另派全树扫描**——所以 34 条红里可能还有第三、第四条尚未暴露的量具红，读这张表时不要把它当成 34 条彼此独立的语义红。

## 读数

| 项 | 值 |
|---|---|
| 读法 | `-Plan`（94 个计划文件逐个点名，文件点名 ⇒ 整份跑）、`-Jobs 8 -NoGpuWatch`；未按层选 |
| tip / binary | `3eb90b49d07db84bcba745ac71bfbf7e2a2f7652`，binary built `2026-11-29T15:35:42+08:00`，树 `effect-facts-cut-2` |
| 层标签 | `tier fast`（包装脚本记的是**选择层**标签；本次按文件点名，四层全在内） |
| `[SUMMARY]` | `total: 4047, pass: 3897, fail: 34, skip: 112, known failures: 4, re-run: 1, re-run passed: 0` |
| 算术自洽 | `3897 + 34 + 112 + 4 = 4047`；`plan-inventory` 说同样这 94 个文件共 **4047** 条（`3178 fast + 867 slow + 2 milestone`）——两个独立读数同一个数 |
| `[TREE]` | `clean: … 0 before, 0 after, 1002 directories watched`；另有 382 个路径在跑动中出现又消失（`benchmarks/artifacts/**`，跑完已清），开始时与结束时都是 0 |
| `RUN_EXIT` | `1`；`--- check-doc-links: exit 0 ---` |
| run id | `20261129_153535_20968_fcca` |

一行一条的机器可读副本：[2026-11-29-the-first-complete-slow-layer-red-table.tsv](2026-11-29-the-first-complete-slow-layer-red-table.tsv)（34 行 + 表头口径；列是 plan / test / 时间 / 条目自己的 tier / 账 / 首句，`account` 列只有两条不是 `-`，就是下面那两条量具红）。

## 34 条红（按计划分组；首句是运行器打印的第一行判词，超 120 字截断）

| 计划 | 测试 | 时间 | 首句 |
|---|---|---|---|
| `compile.collections` | `collfuzz.quick` | 3.50 s | `FAIL seed 2 ops 60 size 24 [fvm/flat]: output differs at line 64:` — **量具红**，见"两条红的账" |
| `compile.diag_fixes` | `fixes_apply` | 2.72 s | `FAIL leading-zero-09: the text format names the fix in a help: line:` |
| `compile.type_identity` | `type_identity.corpus` | 15.81 s | `FAIL  int[] and int[?] are one type, but the graph says the opposite` — **量具红**，见"两条红的账" |
| `consistency.runner` | `runner.backend_matrix` | 45.38 s | `[known_fail gate] missing-owner=refused; missing-reason=refused; placeholder-reason=refused; reason-names-no-wall=refuse…` |
| `docs.links` | `docs.snippets_compile` | 72.36 s | `src/stdlib/prelude.cml:1346: a semantic error -- [1, 2, 3]->reduce<func (acc: int, x: int) { acc + x }, 0>` |
| `feat.tools.exit_reporting` | `runner.exit_reporting_names_the_signal` | 5.12 s | `ok   the run is red` |
| `gate.conformance` | `gate.conformance_matrix` | 7.91 s | `[conformance]   case 'same_resource_order_call', fvm: expected exit 123, stdout "1\n2\n3\n", actual exit 0, stdout "1\n2…` |
| `linear.backend_differential` | `backend_differential.tree` | 740 ms cpu | `TypeError [ERR_INVALID_ARG_TYPE]: The "paths[1]" argument must be of type string. Received undefined` |
| `linear.var_reference` | `var_pipelines` | 3.55 s | `FAIL` |
| `modules.checkpoints` | `native_state_checkpoints` | 5.78 s | `actual: 0,` |
| `modules.onnx` | `export_loop_for` | 777 ms | `camel failed (sweep):` |
| `modules.onnx` | `ort_core_slice` | 5.95 s | `rank2: Slice axes=[0] starts=[1] ends=[2] steps=[1] -> declared [1, 2], inferred [1, 2]` |
| `modules.onnx` | `pass_export_equals_export_model` | 840 ms cpu | `export_fold.cml: export_model run failed:` |
| `modules.onnx` | `resnetbn_train_step_export` | 超时 | `timed out on the first pass, failed again on re-run (load 37.43 45.45 44.46 (1m/5m/15m))` — **负载/预算类，不是内容红** |
| `modules.stdlib_registry` | `registry.docs_complete` | 24.78 s | `entered: 'a semantic error' + src/stdlib/prelude.cml#reduce#2 -- (main)/tmp/camel-doc-example-UNRQFH/main.cml:2:69: [Err…` |
| `opt.effects_kept` | `pass_written.inventory.nvm` | 4.33 s | `at histogram (…/test/cases/opt/pass_written/check.mjs:117:15)` — **tier = fast** |
| `opt.gate_value` | `covered_value.graph.false` | 320 ms | `"roles": []` |
| `opt.gate_value` | `covered_value.graph.true` | 285 ms | `"roles": []` |
| `opt.inline_use` | `inline_keeps_stdout.drop.nvm` | 82 ms | `():?:?: [Error]: Pass 'test::inline_use_drop' failed with an internal error: Runtime graph 'main' has GATE node 4 withou…` |
| `perf.step_counts` | `step.count` | 1.98 s | `train_step.cml changed: the timed body is not the expected one` |
| `perf.step_counts` | `step.elementwise` | 2.17 s | `FAIL: tensor:add: 251199 payload bytes per call, expected 495676 (4 times the 123919 elements per call the shape table c…` |
| `tools.arrangeable` | `facts.arrangeable_every_operator_answers` | 70.59 s | `ARRANGEABLE_SKIPPED test/cases/compile/param_defaults/stdlib_group_names_differ.cml refused` |
| `tools.autodiff_migration_ledger` | `tools.autodiff_migration_ledger.ratchet` | 25.09 s | `test/cases/modules/autodiff/vjp_lib.cml  exit=-` |
| `tools.debugger` | `debugger.dap_frames` | 910 ms | `expected "14\n"` |
| `tools.debugger` | `debugger.dap_fusion_group` | 414 ms | `actual   0` |
| `tools.debugger` | `debugger.dap_protocol` | 1.96 s | `expected "10\n"` |
| `tools.debugger` | `debugger.dap_session` | 796 ms | `expected "10\n"` |
| `tools.debugger` | `debugger.dap_stepping` | 2.61 s | `expected "6\n10\n"` |
| `tools.load_class` | `load_class.tree` | 1.03 s | `WARN docs.ai_reference:docs.ai_reference.stale_region names docs/reference/cases/stale.md, which is not a checked-in fil…` |
| `trans.cml` | `print_and_recompile` | 542 ms | `AssertionError: ('linear.cml', 'the printed program does not run like the original', ('bonus = 24\ntwo 23 23 true 24 poi…` |
| `trans.cml` | `print_then_run_agrees_with_the_origin` | 1.09 s | `case=consistency/values/float_special rc=0 stdout=differs at line 24` |
| `trans.cpp` | `agree_with_fvm` | 83.66 s | `test/cases/compile/entry_args/scalars.cml --arg n=3 --arg rate=inf --arg name=hi --arg loud=true: differs: exit fvm 0, c…` |
| `trans.cpp` | `every_expect_program_links_no_runtime` | 84.66 s | `FAIL: std::cpp did not write a program` |
| `trans.cpp` | `every_fault_program_says_what_fvm_says` | 30.09 s | `2    3.8%  differs` |

分类只到"这是哪一类"，不到"该谁修"：**31 条内容红 + 1 条负载红**（`resnetbn_train_step_export`，`re-run: 1, re-run passed: 0`）+ **2 条量具红**（`collfuzz.quick`、`type_identity.corpus`，下节）。

## 两条红的账：都是量具落后于同一条已下的裁定

这张表只报"红在哪、说什么"，不报"谁的账"；这一条是例外，因为账落在量具上而不是引擎上，而且只有 `git log` 能证明。

- **读法**：`-Plan test/plans/feat/compile/collections.plan.toml -Jobs 1`，三次，同一棵树（`27efe3f5fa`），三次取回的模糊器报告**逐字节相同**（4017 B，SHA-256 `940F32DF21E3AC07…`）⇒ **稳定复现，不是噪声、不是把种子或时钟带进比较**。
- **形状**：整份报告是 `0 of 128 runs agree with the reference (8 programs x 16 configurations)`——**8 个种子 × 16 种配置，每一条都红在同一处：最后一行**。第 64 行两侧是 `expected: ''` / `printed: 0`。`fvm/tree`、`fvm/flat`、`nvm`、带不带 `--coll validate=on` 的 stdout **逐字节相同**（91892 B）⇒ **不存在"同一程序两个后端给出不同输出"**。
- **定位**：`main` 声明了返回类型，驱动程序就在 `main` 之后把这个值作为一次输出效应写出来；不声明就不写。三条控制实验：`func main() sync { println("hi") }` → `hi`；`func main() sync { println("hi"); return 0 }` → `hi`；`func main() => int sync { println("hi"); return 0 }` → `hi` 然后 `0`。
- **归属**：`402be4b390`（**2026-11-28 08:03**，"main: a declared return type is the ask to write the value, whatever the type"）按 [`docs/design-principles.cn.md`](../../docs/design-principles.cn.md) §9.8（负责人 **2026-11-26** 裁定）取消了"状态类不打印"的抑制；它改了 `docs/cli.md`、`docs/technical/06`、`/27`，并把 `entry.declared_int` 的期望改成 `'a\n3\n'`，**没改 `test/tools/collfuzz/collfuzz.py`**（生成器自 `906100e63c`（11-23）起就写 `func main() => int sync` + `return 0`）⇒ **`expected()` 比驱动程序少一行** ⇒ 本测从 11-28 08:03 起红。
- 所以**引擎侧不用修**：同一判定已被 `entry.declared_int` 锁住（`test/plans/feat/consistency/entry.plan.toml`，`stdout === 'a\n3\n'`，描述"the value is written out as any other value is"）。要修的是**量具**（`expected()` 在程序输出后补那行，分母仍是 128/128）；顺带一处**文档**冲突：`docs/cli.cn.md:147-148` 还写着"状态类值不打印"，与 §9.8 及 `src/kernel/execute/entry_args.cpp:596-635`（注释 "not held back as a status"）冲突——中文版是权威版，已按缺陷另派。

## 跳过（112 条，两类）

| 类 | 条数 | 原文 |
|---|---|---|
| `no idle CUDA device` | 88 | `all 8 cards on this host are held by another process (memory.used >= 1024 MiB each): card 0 24116/24576 MiB, … The test needs a card of its own, so it is skipped rather than run on a card it would have to share` |
| `precondition not met` | 24 | `no 'pwsh' on this host (linux)` / `this host is linux: the tools these self-checks measure are Windows-only (SystemRoot, drive-letter paths, FileShare::None)` |

## 已知红（4 条，全部 `[XFAIL]`）

`modules.autodiff/second_order_refused_vjp`、`modules.onnx/ort_loop_values_dynamic`、`modules.onnx/ort_loop_loaded_weights`、`exemplars/08_structured_control_flow`；末行 `0 of 4 known failure(s) carry no known_fail_ends_when` ⇒ 四条都记了结束条件。

## 交叉引用与边界

- 与更早的 [`2026-11-29-slow-layer-reds`](2026-11-29-slow-layer-reds.cn.md) 那页（5 条）里 **4 个 `modules.onnx` 名字重合**——**同一批红，不要两边相加**。
- `opt.gate_value` 的两条在**本页这棵树**（`52f9b43d41` + 记录件那 5 笔）上红；今晚另一条卡已按"控制边不再存在"的裁定把判据换成 `control||sync||order` 转绿，**那笔不在本页这棵树里**——读数按本树报，**不做跨树合并**。
- **只读**：未改任何计划/用例/`src/`，未标 `known_fail`，**未重生成 `coverage-table`**（留给晋级位在尖上做）。
- 唯一没覆盖到的面是 GPU（88 条跳过）；要补需在有闲卡时重跑 `test/plans/gpu/tiles*` 三个计划文件。

## 一条操作教训：探针目录是被跟踪的，删探针要逐个文件删

取上面那次判词时，我在 `test/cases/probe/` 和 `test/plans/probe/` 里放了探针用例与探针计划（跑完就该删）。收尾时我用了 `Remove-Item -Recurse` 删这两个目录——`git status` 立刻冒出 100+ 条删除：**这两个目录在这棵树里是被 git 跟踪的**，别的车道的探针就住在里面。`git checkout -- test/cases/probe test/plans/probe` 之后 `status` 回到 0 行，别人的探针一个没丢。

记在这里而不是只记在脑子里：**探针目录里放东西可以（那里本来就是探针的家），收尾必须按名字逐个删自己放进去的那几个文件；`-Recurse` 会把整条车道共用的东西一起删掉。** 这种事不会在读数里露出来——它只在 `status` 里露出来，而那时你可能已经在看别的东西了。


### 第二条：`type_identity.corpus`，同一笔裁定的另一个受害者

`188 checks, 8 that fail`，8 条全是同一句 `X and Y are one type, but the graph says the opposite`——而 `test/cases/compile/type_identity/identity.mjs:31-40` 的 `PAIRS` 里标成"同一类型"的行**正好是 8 行**，标成"不同类型"的 14 行一条没报，`accepts` 的接受/拒绝检查也一条没报。判成"相反"的不是节点，是**读法**：`identity.mjs:142` 用 `result.out.trim() === 'true'` 读整份 stdout，而探针程序的 `main` 声明了返回类型（`identity.mjs:131`），所以那行 `0` 现在跟在 `true` 后面，`trim()` 得到 `"true\n0"`。

- **动手前先做了一次判别读**（untracked 探针，跑完逐个文件删掉）：同样的两图两端口，`type_name` 两边都是 `(a: int) => int pure`，`p == q` 是 **true**，stdout 末尾**多出一行 `0`** ⇒ 类型身份没坏，是量具把驱动程序写出的那行也算进去了。这也否掉了"参数名进了身份"这个更早的猜想：同一个拼写与自身比较是 true。
- **起点**：`identity.mjs` 的探针 `main` 在 `402be4b390^` 就已声明 `=> int sync`，那时 stdout 只有 `true`；同一天 08:03 之后多一行 ⇒ **与 `collfuzz.quick` 同日同因**。
- 修法（不在本页范围内，量具归决策者）：读首行，或把探针 `main` 改成不声明返回类型；`PAIRS` 与 `SPELLINGS` 不动。
- 影响面：全树只有这一个文件用 `out.trim() === 'true'`；`test/cases/modules/stdlib/python_site_packages.mjs:89/92/95` 是同一形状（`trim() === '42'`），今晚它是绿或跳过，没验证，只作提示。

