# promotion-132 的 23 条红：按原因归组（2026-12-04）

> 来源：internal/reports/2026-12-04-promotion-132-reds.tsv（名单）+ 晋级那趟 runner 的日志回流 stream.out（每行一句原文，行号见表）。表由 lane-kinds-oper 只读整理，未跑测试、未构建。

# promotion-132 红表（23 条，按原因归组）

## 材料与出处

- **名单**：`D:\Projects\Camel-wt\docs\internal\reports\2026-12-04-promotion-132-reds.tsv`
  第 1 行原文：`# 25 failed in this layer; 2 taken in as known, 0 as flaky; 23 left in this table`；第 2 行表头 `# plan	test	class	evidence`。23 行名单，`class` 只有 `exit` / `assertion` 两种。
- **record**：`D:\Projects\Camel-wt\docs\internal\reports\2026-12-04-promotion-132.record.json`
  `tip=abc404a133dd474786734e5651454ad9d1398e4f`、`jobs=8`、`red_table_rows=23`、`measured_at=12/04 12:39:51`（UTC，即本地 20:39）、`comparison.against=…-131-reds.tsv`、`new_reds=0`。**record 里没有失败原文**，`red_table` 字段只是指向上面那张 tsv 的路径。
- **失败原文**：`D:\Temp\camel-remote-tree-8508-20261204203414\stream.out`
  这是该趟晋级在构建机上的日志回流（宿主 `zjwei` 的原件在 `/home/zjwei/camel-work/.remote-runs/20261204-203417-2521595.out`）。同一文件里可核：`L783 [camel-run] CAMEL_RUN 88b7913d6 lane=tree branch=camel-sha-abc404a133dd plan jobs=8`、`L770 [STEP] Stamped out/latest/build-info.json: abc404a133 (clean)`、`L11546 [provenance] tip abc404a133dd…`。表里 `stream.out:N` 都指这个文件。
- **逐例目录**（`test/results/log/20261204_203413_8508_m7lt/fail/<plan>/<case>/` 的 `stdout.txt`/`stderr.txt`/`meta.json`）**只在构建机上，没有回流到本机**，所以下面的“失败一句”取自 runner 在同一份 stream 里回显的 `[INFO]`/`[stdout]`/`[stderr]`。runner 自己会把超长行截断成 `...`，凡引用里出现 `...` 都是 runner 截的，不是我删的。

---

## 组 1｜运行时图边不变量：`split_of_jvp_of_*` 的 CALL 值类型与 callee 签名不符（4 条）

四条同一句、同一种图：求导把函数拆成 JVP 前后半时，`CALL` 节点带的值类型比 callee 的签名少一层（`(float, (float) => (float, int, float))` vs `(float, (float, int, float) => float pure)`），运行时校验把它判成 1 处边不变量违例。

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| benchmarks.smoke / benchmarks.rq3.nested_if_recursion | `Pass 'std::fvm' failed with an internal error: Runtime graph 'split_of_jvp_of_run__first_with_as_param_forward' breaks its edge invariants (1 violation(s))` | 求导拆树时 CALL 节点的 value_type 与 callee 签名不一致；`run__first_with_as_param` 这一族首当其冲 | 产出处修（`src/stdlib/transforms/` 的 split/JVP 构树：CALL 赋值类型要按 callee 签名补全；`first_with_as_param` 的返回类型推导） | stream.out:6215 |
| loop_gradient / loop_gradient.recursion_not_in_tail_position.fvm | `Runtime graph 'split_of_jvp_of_power_forward' breaks its edge invariants … calls 'split_of_jvp_of_power_forward', whose value is a (float, (float) => (float, int))` | 同上；`power_forward` 自调用处的值类型少一层 | 同上 | stream.out:7319 |
| loop_gradient / loop_gradient.branch_arms_several_tangents.fvm | `Runtime graph 'split_of_jvp_of_walk__first_with_as_param_forward' breaks its edge invariants … node 35 (10)` | 同上，出现在 `walk__first_with_as_param_forward` | 同上 | stream.out:7326 |
| loop_gradient / loop_gradient.recursion_that_is_not_a_tail_is_not_rewritten.nvm | `Pass 'std::nvm' failed with an internal error: Runtime graph 'split_of_jvp_of_power_forward' breaks its edge invariants (1 violation(s))` | 同上；这例走 `std::nvm`，说明不是 fvm 独有 | 同上 | stream.out:7349 |

## 组 2｜同一 `first_with_as_param` 一族的拒绝（1 条，疑与组 1 同根）

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| modules.autodiff_library_reverse / autodiff.refuses_nested_grad | `stderr does not contain 'closure captures values that carry directions'`；实际是 `READING_REFUSAL {"transform":"split","function":"jvp_of___g_622____first_with_as_param","cause":"forward","construct":"a tangent of a call"}` + `transforms: split does not build this function (the value half hands the call's linear half on lifted, and this read is not that lifted type:…)` | 用例要的是“嵌套 grad 以 closure 捕获 directions 为由被拒”，实际先撞上 split 构树失败；`__first_with_as_param` 的“线性半被 lift”与组 1 是同一处类型不吻合 | 产出处修（与组 1 一处修：split 构造器对 lifted 线性半的类型判定） | stream.out:5565 |

## 组 3｜tiles 的区域/驻留面（6 条）

全部落在 `tiles::compile` 及其报告上：区域清单为空、报告少一条、驻留没有把两次调用合成一次、`#gpu` scope 拒绝。

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| modules.tiles / call_targets_report | `expected one post-compile call report`（`TILES_RESIDENCY` 行都在，缺的是那一条 call report） | 报告产出口径变了：residency 行还在打，call report 没打或被合并 | 产出处修（`src/stdlib/tiles/src/module.cpp` 的报告出口 + `regions`/`call_targets` 的产出） | stream.out:4911 |
| modules.tiles / call_targets_report_disabled | `expected exit 0, got exit 1`；stderr `GpuScopeUnsupported: '#gpu' scope 'mixed_device': o...` | 同一例在 `mixed_device` 的 `#gpu` scope 上被拒（`report=false` 那支也一样） | 产出处修（`src/stdlib/tiles/src/regions.cpp` 对 mixed body 的 scope 判定） | stream.out:4934 / 4948 |
| modules.tiles / projected_closures | `AssertionError: (['…/bin/camel','--devices','cpu','--arg','mode=0',…,'std::macro','tiles::compile','std::jgir',…])`，即 `tiles::compile` 在 cpu 上非零退出 | 编译期在 cpu 上也要过 regions 判定，现在被拒；与 call_targets_report_disabled 同一条拒绝路径 | 产出处修（同上） | stream.out:4905 |
| modules.tiles / public_region_graph | `AssertionError: tiles:exec_block`（`sum(label == 'tiles:exec_block') == 5` 不成立） | 公共区域图里 `tiles:exec_block` 的条数变了（多了或少了），说明 regions 切分/命名变了 | 产出处修（`src/stdlib/tiles/src/region_outline.cpp`、`graph_regions.cpp`） | stream.out:5002 |
| modules.tiles / gpu_scope.regions_reads_the_segments_of_the_shared_cases | verification `Error: []`（期望的区域/段清单是空的） | `--arg report=true` 的 JSON 里 `regions` 在部分用例上为 `[]`（见 `L5037`、`L5039` 的 `excluded:[{"reason":"unresolved_type"},…]`） | 产出处修（同组的 regions 产出；`unresolved_type` 说明类型没解出来就放弃切分） | stream.out:5029 |
| gpu.tiles / resident_loop_declares_its_blocks | `Error: twice is not one resident call: ["a","tiles:retain_block","DATA","tiles:exec_block","GATE","2.0"]` | 循环两轮各发一次 `exec_block`，驻留没有把第二轮并进第一次调用（正是跨轮驻留那一层） | 产出处修（`src/stdlib/tiles/src/recursive_residency.cpp` / `resident_block.cpp` 的跨轮合并） | stream.out:6176 |

## 组 4｜期望值过时：输出契约变了、语义面没坏（3 条）

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| opt.rounds_warning / rounds.opt | verification `Error: …[Warn]: 'std::opt' stopped short of a fixed point: all 16 round(s) changed the program, the last changed no graph…` | 用例按“没有警告”验；`std::opt` 新增了 `OptimizationStoppedShort` 警告，且警告正文自己写明“it used to be reported as one（指把花掉预算当收敛）”——这是刻意的契约变更，用例期望没跟上 | 期望值过时（依据：`RuntimeDiag::OptimizationStoppedShort` 的警告正文与 `-Wno-optimization-stopped-short` 开关；改 `test/plans/feat/opt/rounds_warning.plan.toml` 的 verify，不要改实现） | stream.out:2982 |
| modules.operator_semantics / declared_numeric_semantics | verification `Error: tensor:matmul: key tensor:matmul@1.2` | 算子注册键带上了版本后缀 `@1.2`，用例按裸键 `tensor:matmul` 查表；`OPERATOR {...}` 行本身都还在打 | 期望值过时（**已核**：`ee822c00a1` 把 matmul 的语义记录升到 `@1.2` 并同步改了 `index_semantics.plan.toml:98`，漏了本条；用例按 `uri` 找 `OPERATOR` 行再比记录里的 `key`，**不是“按裸键查表”**，改的是 `test/plans/feat/modules/operator_semantics.plan.toml:126` 的版本表 **与 `:138` 的 faults 断言**；依据 `docs/design/op-semantics/README.cn.md:181`） | stream.out:4603 |
| transforms / vjp_api.the_transpose_import_is_load_bearing | `rulesets.transpose is not guarded the way this case claims: the walk's own reading does not say 'skip=rule uri=:op/add_d reason=no-such-family'` | 用例拿“walk 的读数文字”当判据；读数里那条 skip 记录的措辞/字段变了（实际 `:op/add_d` 仍被跳过，见同段 `LAW_APPLIED …` 仍在） | 期望值过时（依据：读数字段改名；改用例的字符串断言，或把读数固定成契约） | stream.out:6979 |

## 组 5｜导出器拒因换了路径（1 条）

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| modules.onnx / export_transform_refused_by_name | `output does not contain 'is a run-time transform of the language'` / `does not contain 'transforms:transpose'`；实际 `export_refused: { kind: ExportUnsupported, message: an array fold cannot be exported: the function has an effect, location: <onnx::export_model> }` | 用例要求“按名字拒运行时变换”，实际先被“函数带效应”拒掉；要么拒因判定顺序退化，要么程序先被判成不可导出 | 归决策者（拿不准：是导出器拒因顺序该修，还是“带效应先拒”是新契约、用例该改写成两条判据） | stream.out:4576 |

## 组 6｜声明表与算子注册不一致（1 条）

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| modules.stdlib_registry / registry.verify_ops | `1 difference(s) between the declarations and the registered operators`；明细含 `print (:io/print): the registered signature '(x: T, ...rest) => T uses var console' writes a pack without a type`、`slice (:op/slice_bytes): the declaration states 1 parameter(s) and the operator 6`、`first_with_as_param (transforms:first_with_as_param): parameter 1: the operator takes '(...) => any', which is not a type this checker reads` | 检查器读的是 `src/stdlib` 里的声明与 C++ 注册表；两边在 pack 类型、参数个数、函数型参数上不一致，且有些类型形态检查器还不认识 | 产出处修（把 `src/stdlib/io.cml`/`op.cml` 的声明与注册表对齐；若确属检查器读不了的新类型形态，则修检查器 `test/cases/modules/stdlib_registry/`） | stream.out:5196 / 5207 |

## 组 7｜edit 块的拒绝没走诊断通道（3 条）

三条同一形态：期望 `exit 1` 且 stderr 有诊断，实际 `exit 0`，拒绝以**错误值**打在 stdout。

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| probe.editview / editview.sec2_log_effect_exceeds_declared | `expected exit 1, got exit 0`；`stderr does not contain 'graph::commit'`；stdout `the commit refused the block: { kind: GraphInvalid, message: 'graph::commit' committed a graph that reaches past the effect its own type declares: node 8 of graph 'add_one' (:io/println) … }` | `graph::commit` 的拒绝变成了可打印的错误值，进程不失败、诊断不进 stderr | 产出处修（`graph::commit` 的拒绝路径与诊断注册：`src/stdlib/…/graph`，产出 `RuntimeDiag::DeclaredEffectExceeded`） | stream.out:7447 / 7450 |
| probe.editview / editview.declared_effect_exceeds_block_type | `expected exit 1, got exit 0`；`stderr does not contain 'committed a graph that touches resource 'fs''`；stdout `answer = error GraphInvalid: …which the edit block's declaration does not name` | 同上 | 同上 | stream.out:7457 / 7461 |
| probe.editview / editview.declared_signature_mismatch | `expected exit 1, got exit 0`；`expected diagnostic RuntimeDiag::DeclaredSignatureMismatch`；stdout `[declared-signature] refused: { kind: GraphInvalid, message: … }` | 同上，连带诊断号没产出 | 同上 | stream.out:7465 / 7468 |

## 组 8｜量具/机器（3 条）

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| runtime.cost_probes / cost_probes.commit_counts_all_asks_the_whole_program | `no [commit-check-count] line with commit_check_counts=true: profile not recorded: … kept only by a profile build (npm run profile), and this build is not one` | 晋级跑的是 Release 装，profile 计数只有 profile 装才记；这例在晋级层永远读不到那一行 | 环境/量具（构建机 `zjwei`、Release 装 `abc404a133`；要么这两例移出 fast 层，要么晋级改用 profile 装跑它们） | stream.out:6001 |
| runtime.cost_probes / cost_probes.commit_counts_tiered_asks_fewer | 同上一句 | 同上 | 同上 | stream.out:6014 |
| gpu.profile / explicit_device_synchronization | `AssertionError: (synchronize)…: CUDA device 0 was named by --devices but is not available: this machine has ...` | 这一例拿不到 CUDA 设备 0；但同一趟里 `conditional_observer_cuda`、`adam_zero_rounds_cuda`、`narrow.device_has_no_kernel_for_the_element` 都是绿的，所以不是“这台机没有 GPU”，是这一例的取设备路径/占用 | 环境/量具（构建机 `zjwei`，同上趟 CUDA 用例绿；先查 `synchronize.py` 的 `--devices 0` 与占用，不要先改代码） | stream.out:6245 |

## 组 9｜单条待定（1 条）

| 红 | 失败一句 | 疑似原因 | 建议归谁 | 原文 |
|---|---|---|---|---|
| opt.camel_passes / camel_passes.dce.by_cpp | `snapshot differs from golden` | 同一 plan 里 `camel_passes.dce.subject` 绿、`fold.*`/`cse.*` 也都绿，只有 C++ DCE 的快照与 golden 不同；差异形态是 `N09 [label="Function(graph=main, tupleSlots=0)", type="DATA", origin=8670 …]` 这类函数值节点进了图 | 归决策者（拿不准：是 golden 早于 SSA/函数值下降该更新，还是 `std::cxx::dce` 的产出形态退化；两条判据都不足） | stream.out:2206 |

---

## 汇总

| 组 | 条数 | 归谁 |
|---|---|---|
| 1 运行时图边不变量（split/JVP 类型不符） | 4 | 产出处修（transforms 构树） |
| 2 `first_with_as_param` split 拒绝 | 1 | 产出处修（与组 1 同处） |
| 3 tiles 区域/驻留 | 6 | 产出处修（`src/stdlib/tiles/`） |
| 4 期望值过时 | 3 | 期望值过时（rounds 警告 / 注册键版本 / 读数措辞） |
| 5 onnx 拒因换路径 | 1 | 归决策者 |
| 6 声明表 vs 注册表 | 1 | 产出处修（stdlib 声明或检查器） |
| 7 edit 块诊断通道 | 3 | 产出处修（`graph::commit`） |
| 8 量具/机器 | 3 | 环境/量具（Release 装不记 profile ×2、CUDA 设备取用 ×1） |
| 9 DCE 快照 | 1 | 归决策者 |
| **合计** | **23** | |

**没有“后端缺席”这一类**：`std::cpp`/`std::nvm`/`std::jit`/`std::prl` 缺席的用例在日志里是 `[SKIP] … back end not selected`（例：`L10267-10269`），不计入这 23 条。

## 最没把握的三条

1. **`modules.onnx / export_transform_refused_by_name`**：拒因从“按名字拒运行时变换”变成“函数带效应不能导出”，我看不出是导出器判定顺序退化（该修），还是这已成为新契约（该改用例）。决定性证据只在宿主 `stdout.txt`，本机没有。
2. **`opt.camel_passes / camel_passes.dce.by_cpp`**：`snapshot differs from golden` 没给 diff 行；我按“`dce.subject` 绿 + 差异含 `Function(… tupleSlots=0)` 节点”猜是 golden 早于新的函数值形态，但同 plan 里 `by_cpp` 只此一例红，也像 C++ DCE 自己的问题，两说都能自圆。
3. **组 3 里 `call_targets_report*` 与 `gpu_scope.regions_*` 是否同一个 seam**：我把 6 条都归到 tiles 的区域切分/报告上，但 `GpuScopeUnsupported`（拒绝）与 `regions: []`（切不出）可能是两处独立缺陷；只有拿到宿主的 `stderr.txt` 才能分开。


## 更正（2026-12-04 22:5x，只读 git 考古后）

- **组 4 的 `declared_numeric_semantics` 一行的判词与建议有两处不准**（原表照抄了 runner 回显）：① 用例**不是**“按裸键查表”——它 `camel inspect --ops` 拿 `OPERATOR` 行，按 `o.uri` 找行、再比该行 `semantics.key`；② `test/cases/modules/operator_semantics/` **不存在**（用例程序是 `test/cases/modules/tensor/numeric_contract.cml`，断言在计划里）。
- **来由**：`ee822c00a1`（12-04 14:13，已在 `origin/develop`）给 `matmul` 补 `faults = {{ShapeMismatch, 0xFF}}` 与 `key.minor = 2`，同步改了 `index_semantics.plan.toml:98`（`@1.1`→`@1.2`），**漏了 `operator_semantics.plan.toml`**。
- **依据**：`docs/design/op-semantics/README.cn.md:181`（主版本＝结果/故障/访问/效应改变；次版本＝只多声明事实）；`docs/technical/09_operator_registration.md:195`。**`docs/design-principles.cn.md` 未覆盖版本键形状**（`:561`/`:679`/`:680` 只说记录按算子编号索引、URI 是唯一身份、URI 语法 `模块:路径`）。
- **改法**：`operator_semantics.plan.toml:126` 版本表加 `'tensor:matmul' → '1.2'`，**且 `:138` 的 faults 断言改成 `["shape_mismatch"]`**（必须同时改），注释写由来。
- **留给决策者的疑点**：若按 `09_operator_registration.md:195` 的严格读法“故障改变⇒主版本加一”，这次应是 `@2.0`，那么 `index_semantics.plan.toml:98` 也错。默认按现行做法（次版本）判。
