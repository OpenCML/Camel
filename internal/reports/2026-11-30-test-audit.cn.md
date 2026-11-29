# 测试审计：快层 9,920 条怎么瘦

负责人 2026-11-30："我们应该用不到近万个测试用例，该做一轮审计和清理，尤其是耗时长的，还有 GC 压力测试的，没必要的都不跑，没用的都删了。"

**本页只读审计**：没有改任何计划、用例、选择规则，没有构建，没有提交。两份机读表：

- `internal/reports/2026-11-30-test-audit.tsv`：每个"建议动作"一行（计划 x 动作 x 规则），462 行；列 `id stage action rule plan cases fast_seconds cases_after reason evidence sample_cases`。`stage=A` 是建议落地的，`stage=B` 是可选的。
- `internal/reports/2026-11-30-test-audit-cases.tsv`：9,920 条逐例明细（计划、用例名、动作、规则、阶段、读数秒数、计划文件行号、合并组），施工方照它机械改计划用。

## 一、结论

| | 用例数 | 用例秒数合计 | 备注 |
|---|---:|---:|---|
| 现在的快层 | 9,920 | 3,136 s | 406 个计划；容器 `camel-lanes` 一次整层读数，10 宽，墙钟 507.6 s |
| 阶段 A 之后 | 5,810 | 1,666 s | 墙钟按比例约 270 s（粗估，见第六节） |
| 阶段 A + B 之后 | 4,477 | 1,219 s | 墙钟约 200 s |

**离 3,000 条还差 1,477 条，没有再往下的规则能不丢守护地做到**（第四节说明为什么、再往下要拿什么换）。我的建议是：落地 A（理由充分、证据在表里），B 作为可选，把"3,000 条"改成"墙钟与选择"来量（第四节）。

用例秒数是 `fast-layer.log` 里每条的耗时相加，是 10 宽并发下的子进程墙钟，含排队争用，与墙钟不是一个量；872 条在该主机上因没有原生 JIT 被跳过（`skip_unless have-native-jit`），记 0 秒，所以"之后"的秒数偏低，尤其是被移走的后端副本。另有 54 条在读数里对不上名字，也记 0。

## 二、按动作的合计（快层 9,920 条）

| 动作 | 用例数 | 快层秒数 | 说明 |
|---|---:|---:|---|
| keep-fast（A 之后留下） | 4,455 | 1,214 | 另有 B 阶段可选移走 1,333 条 |
| move-slow，阶段 A | 3,998 | 1,434 | 规则分解见下表 |
| move-slow，阶段 B（可选） | 1,333 | 447 | 同一程序三种以上参数变体，只留前两条 |
| delete | 86 | 29 | 56 条完全重复、30 条与后端无关的后端副本 |
| merge | 48 -> 22 | 12.2 -> 5.4 | 43 条同程序同参数只差断言合成 17 条；5 条按提交号命名的计划并入 `feat/opt/e9`（条数不变） |

合计 4,455 + 3,998 + 1,333 + 86 + 48 = 9,920。快层之后 = 4,455 + 1,333（若不做 B）+ 22 = 5,810；做 B 则 4,477。

另外 `test/plans/probe/` 的 25 个计划（87+11 = 98 条）本来就不在 9,920 里（每合并读的是 `smoke` + `feat`，`probe/` 只有 `--all` 才读）；它们另列，第五节。

### move-slow 阶段 A 的规则分解

| 规则 | 用例 | 秒数 | 计划数 | 依据 |
|---|---:|---:|---:|---|
| backend-copy | 2,598 | 631 | 153 | 每个程序留 nvm 一份，fvm/jit/prl 副本进慢层（见下） |
| gc-pressure | 452 | 184 | 21 | `gc_poison_sweep` 的 266 条抽样副本、155 条 `--gc-stress/--gc-check` 复跑、`feat/mm` 的收集/容量/图空间计划 |
| corpus-sweep | 411 | 160 | 7 | `examples`、`tutorial_examples`、`exemplars`、`showcase_*`：一个文件一条的语料扫 |
| env-bound | 277 | 130 | 10 | onnx 三计划（起 onnxruntime 会话）、`tiles`、`trans/cpp`（C++ 编译链接）、`tools/lsp`、`debugger`、`grammar`、python 绑定 |
| ge-1s | 113 | 221 | 40 | 读数里 >= 1 s 的单例，其余规则没抓到的 |
| tree-wide | 99 | 87 | 19 | 替整棵树做事的驱动：`docs_links`、`docs_headers`、`docs_ai_reference`、`docs/tutorial_images`、`tools/selfchecks` 等、`diag_catalog`、`stdlib_registry` |
| perf-timing | 15 | 21 | 4 | `wall_clock`、`perf_fib`、`gemm_budget`、`opt_second_pass` |
| known-fail | 33 | 0 | 7 | `known_fail` 待实现的功能（见下） |

**gc-pressure 要先问负责人一句**：`internal/backlog.md` D-1124-3 / D-1123-153 在 11-24 裁定"155 条 GC 压力下跑的行为断言不移出快层，单列记账"。今天的话与它相反。我按今天的话走（动作记 move-slow），但这一类建议落到**里程碑层**（`gc_poison_sweep` 其余 4,6xx 条副本本来就在那里，每天 09:00 跑），不是慢层；`docs/test-plans.md` 的 `mm/gc_pacing + gc_soak` 已经是慢层、"每晚整跑"。

**backend-copy 的判断**：同一份程序在 nvm/fvm/jit/prl 各跑一遍，断言一字不差，靠 `backends_agree` 比四边。四条后端共享前端、优化器和变换（这些才是改动最常碰的东西），后端之间的差异是"四边一致"这一条承诺，它进慢层每天读，不删。例外：本身以后端为主题的计划（`linear/jit_*`、`linear/fvm_*`、`para/*`、`mm/*`、`modules/threads`）留全部副本。代价：只在 jit/fvm/prl 上出的缺陷从"合并读到"变成"当天读到"；如要折中，每个程序多留一份 jit 副本要加 818 条。

**known-fail**：35 条标记，**0 条没有 `known_fail_ends_when`**（运行器自己的行 `0 of 35 known failure(s) carry no known_fail_ends_when`），所以没有"超过一周没有归属"的红例可删；它们是未实现功能（`transforms/compositions`、`transforms/nested`、`conv2d_shaped_extent`、`stated_extents`、`onnx` 一条等）。红着占位，建议进慢层。

## 三、delete 的证据（86 条，逐条行号在 TSV 的 `evidence` 列）

没有一条 delete 是某个行为的唯一守护：每一组都留着一个孪生。

1. **完全重复，56 条（26 个计划）**。判据：`case`、`args`、`envs`、后端、`normalizers` 和全部断言（含 `verify_script` 全文）逐字相同，名字不同。绝大多数是 `std::simplify` 改名 `std::opt` 之后留下的一对 `.opt` / `.simplify`，两条的 args 都是 `std::opt`：例如 `feat/linear/var_reference.plan.toml:295 var_tensor.simplify` 与 `:279 var_tensor.opt`（描述末句都写 "Pipeline: std::opt"），同样的有 `sync_order.plan.toml:183`、`captured_writes.plan.toml:104`、`consistency/entering.plan.toml:55`、`consistency/comprehension.plan.toml:56`、`modules/autodiff.plan.toml:1336`、`opt/progen_simplify.plan.toml:525`、`compile/tagged.plan.toml:848`。跨计划的 3 对：`feat/parse/rulings` 的 `rulings.loop_graph` 与 `feat/linear/loops.plan.toml:403 loops.rgir`；`linear/hof_declared.plan.toml:33 macro_rounds.default` 与 `loops.macro:392`；`linear/fvm_nvm_agree.plan.toml:110` 与 `fvm_config` 的 `fvm.defaults:27`。另有 `mm/blocks.plan.toml:24 blocks.selftest_alias`、`mm/complex.plan.toml:38 complex.views_selftest_alias` 这类别名条目。留下较早声明的那条。
2. **与后端无关的后端副本，30 条（5 个计划）**。判据：期望的是 `SemanticDiag::*`（编译期诊断，在任何后端运行之前发出），却被展开到 fvm/jit/prl：`consistency/match`（9）、`consistency/faults` 与 `faults_optimized` 的 `tuple_index_static`、`struct_field_static`（各 6）、`opt/e9` 的 `rc04_seed72`（6）、`compile/transforms` 的三条 `extent_of_*`（3）。nvm 副本留着。运行期的 `RuntimeDiag::*` 559 条副本不算（故障位置按后端报，是真的后端相关），仍按 backend-copy 进慢层。
3. **没有找到的类别**：已删功能的用例、超过一周无人认领的 known_fail。读不到的原因：静态读计划看不出"功能已删"，只能靠覆盖表对比（`scripts/coverage-table.mjs`）；本轮没有构建，没跑它。

## 四、为什么到不了 3,000，再往下要拿什么换

A 之后 5,810 条；B（同程序、同 `envs`、只差参数的变体，每组只留前两条）再移 1,333 条，到 4,477 条。B 的代价：同一份程序在 `std::opt`、`std::cxx::inline`、`macro` 等不同遍链下的读数晚一天；它不丢东西（都在慢层），但改动遍的人会晚一天看到某些链的红。我把它标成可选，不是推荐项。

再往下，数据说"一个程序一条"也到不了 3,000：B 之后有 3,685 个不同的（计划，用例文件）。要到 3,000 只能整程序地拿走，也就是整个行为不再每合并读：

| 候选 | 条数 | 秒数 | 风险 |
|---|---:|---:|---|
| 每个程序只留一条（去掉第二条） | 792 | - | 同程序不同遍链的第二个断言晚一天 |
| 单次运行的编译期/诊断否定用例（`kind=negative`，无后端展开） | 1,084 | 230 | 每条钉一条诊断；诊断目录和设计文档各条规则的唯一守护多在这里，**最危险**，改动最常碰编译器前端，最需要每合并读 |
| 金标快照 | 196 | - | 金标换行与格式类，晚一天可接受，但面小 |
| 最大的几个计划整块（`compile/transforms` 186、`modules/autodiff` 156、`native_declarations` 120、`modules/rules` 112、`compile/stream` 110、`opt/screens` 107） | 791 | 约 240 | 这些是变换、规则、流的主要行为面 |

我的判断：1,477 条要靠拿走整块行为面，违反"守住设计文档的每条承诺"。**建议把"3,000 条"改成按选择读**：`test/plan-selection.json` 已经让合并读"这批碰得到的"（`2026-11-30-test-load.cn.md`），整层只在晋级读；整层 4,477 条、墙钟约 200 s 对晋级与每日全量够了。要硬拿 3,000，需要负责人在上表四行里挑，我不替他选。

## 五、`test/plans/probe/` 的 25 个计划

它们不在 9,920 条里。判据：问题是否已回答，近两周内有没有加或改过（缺陷回归一律不删）。

| 动作 | 计划（条数） | 依据 |
|---|---|---|
| delete | `sce_probe`（4）、`gc_pacing_probe2`（1）、`dpack5ok`（5）、`resnet_block_space`（1，debug 层） | `sce_probe` 只断言退出码 0（提交 45cd8edf8d "the loss probes read only the loss"），值由 `feat/modules/nn.plan.toml:289 softmax_cross_entropy_sanity` 钉；`gc_pacing_probe2` 只打印 "probe "，它问的"`0 .. n` 分配什么"已在 `internal/reports/2026-11-29-grad-loop-collect-blast-radius.cn.md:78-84` 回答并由 `loops/grad_loop_collect.cml` 钉住；`dpack5ok` 是 11-04 的 `...` 迁移的接受面，五种形状 `rest_params`、`type_packs`、`array_shape` 已在跑；`resnet_block_space` 自己的开头写"读数，不是检查"，问题已由 `internal/reports/2026-11-27-resnet-block-space.cn.md` 回答 |
| move-slow | `dpack`（3）、`dpack5`（5） | 旧写法被拒的唯一守护（`design-principles.cn.md:491`），拿不准，不删 |
| move-slow | 其余 19 个：`editview*`（4 个计划共 31 条加 debug 的 `editview_b`）、`blockscope`、`cml_printable`、`foreach_lambda*`、`index_axis`、`rule_branch`、`fill_slots`、`t301/t317/t345`、`pools`、`header_weight`、`frame_header`、`refleak` | 都在 11-26 至 11-29 加或改过，多半是刚修好的缺陷或设计文档（`docs/design/graph-editing`）的见证；不删。它们本就在每合并读之外，位置不变，动作只是确认；`probe/` 这个目录名与 `tier="fast"` 的组合让它们在 `--all` 里被当快层读，建议把仍有守护价值的（`editview`、`foreach_lambda*`、`index_axis`）改名搬进 `feat/` 对应特性计划 |

删 `probe/dpack5ok` 时要同步改 `test/plan-selection.json:117` 那条列出三个 dpack 计划的规则。

## 六、合并（merge）与其他

- 同程序同参数只差断言的 43 条合成 17 条（10 个计划，最多的是 `modules/graph_values`、`linear/loops_in_arms`、`opt/regions`、`mm/writings`、`modules/rules`，各约 5 条）：判据是组内没有 `verify_script`、没有金标、不是 differential，所以并起来不丢任何独立断言。另有 25 条同程序同参数、但带 `verify_script` 或金标的，不算"明显安全"，没列。
- `feat/opt/adb67e081`（以提交号命名，`docs` 的重构计划第 2 条要求并进特性计划）：5 条并入 `feat/opt/e9`（同一族 E9 缩减程序），条数不变。
- `compile/range_functions` 开头写"Temporary probe"，但条目是精确输出断言，是正常的回归，留快层，只需改描述。
- 墙钟估计：用例秒数比 A 之后 0.53、A+B 之后 0.39，乘 507.6 s，得约 270 s 和约 200 s；这是线性外推，没有实跑。
- 慢层会膨胀：现有 902 条 slow 加 A 的 3,998 条（其中 gc 452 条应去里程碑层）加 B 的 1,333 条，合计约 5,800 条（A 的 3,998 去掉 gc 的 452 后加 B 的 1,333）。`release-gate` 的 `SLOW_PLANS` 与 `docs/test-plans.md` 里的数字（"76 行 / 3,156 条"、"整层约 9,500 条"）落地时都要改。建议把 backend-copy 与 variant-matrix 另立一个"矩阵"层每天跑，不塞进发布门的慢层。

## 七、落地时的先后与检查

1. 先做零风险的两类：56 条完全重复和 30 条后端无关副本（删），然后 4 个 probe 计划。覆盖表比对整理前后（`2026-11-24-test-suite-refactor.cn.md` 的验收：覆盖到的文件与函数不减少）。
2. 再做 tier 改动：`tier = "slow"` 写在计划或条目上（env-bound、tree-wide、perf、ge-1s、known-fail、corpus），gc 类写 `tier = "milestone"`；backend-copy 靠 `backends` 拆开（nvm 留快层、其余另写一条慢层条目），这一类是工作量最大的，建议运行器加一个"快层只展开 nvm"的开关，不改计划文件。
3. 同时更新 `docs/test-plans.md`、`test/plan-selection.json`（`slowCaseOwners`）、`scripts/plan-inventory.mjs#SLOW_PLANS`。

方法与口径：用例清单来自 `test/tools/run-tests.mjs#loadPlans` 对 `test/plans/{smoke,feat}` 的展开（9,920 条，与读数 `[tier] fast: 406 plan file(s), 9920 declared test entries` 一致）；耗时来自 `camel-lanes:/work/dm/fast-layer.log`；重复判据与合并判据由脚本按 `case + args + envs + 后端 + 全部断言字段` 比较。判据脚本在本机临时目录，未入库。
