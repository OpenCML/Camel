
## 2026-12-23T17:16+08:00 关卡 C-1216-458（1c3a4615b0）：slow 外提次数对上（5 条慢层归因）；合 1c3a4615b0

## 2026-12-23T17:17+08:00 关卡 C-1216-478（d03dc7d144）：do atomic 一轮做完再停；四引擎用例；三名底上红归 C-463；105z 落 a891a4851e

## 2026-12-23T17:17+08:00 关卡 C-1216-470（0e56d1db7f）：局部模板按声明节点定身份（checker/GIR/manifest 同算一键）；探针 11 通过；合 0c5a0598b4

## 2026-12-23T18:33+08:00 关卡 C-1216-489（3b169d6711）：d72098f132 已落 105ad 3b169d6711；新尖 20× 全 PASS（RUN1 20261223_180021_40868_cmam、RUN2–20 共 20 次，0 red；standalone 20/20；C-478 532 ms）；changed 435 例 9 红同 333 new=0；修 wakeThread 一处（exchange(0,seq_cst)+notify_one）。压力旧代码未复现、gdb 修前复现如实记。

## 2026-12-23T18:53+08:00 不做 C-1216-473：已修并合入：222df23356 exec: let hosted workers borrow the initiator's run（merge 98fa749a07，07:19）；不另开卡

## 2026-12-24T01:15+08:00 C-1216-514 查证结论（lane-fact-layer，只读，无提交；枝 lane/C-1216-514-exit-type-reach @ b8dfd82651 未换底）：**没有合法程序走到 RuntimeDiag::ExitTypeMismatch**。exit_type 计划 19/17/2，两红即 337 两条（已改在编译期 `RuleSidesResultTypeMismatch` 0x03000252 被拒，属 C-511）。路径逐条关：①声明检查 type_checker.cpp:4607/4723（非 ruleset、泛型延后），p2–p8 编译错，导入模块 p9 两错；②泛型实例 builder_generics.cpp:1229-1259，后实例 `'float'` vs `'int'` 在规则声明处拒，守卫律不匹配无实例；③用户 `#ruleset` 模块（声明/实例检查按设计跳过）：rewrite `compileRule` rules.cpp:678-696 拒 `RuleInvalid 'its two sides give different result types'`；④动作规则：`writings_driver.cpp:1499/2605` 答案类型不符按 `RuleActionVoided` 丢（p15e、action_residuals wrong_type），`replace(m, xs)` 只改读者不动 exit 型（p20 仍 `2`），p19 左非算子/常量/参数拒 `RuleInvalid`；⑤transform/jvp：用户 `#ruleset` 是自家族（rule_index.h:25），jvp walk 只问算子（jvp.cpp:4620），p17/p18 stdlib 律作答、用户坏律不被问；⑥旧 `std::opt` vjp 例绿（`value=8.0 / grad=12.0`）；⑦edit 提交路径 `GraphInvalid` 无误。`examples.tsv` 未动（按派工；两例现止于编译、指针已旧，去留交决策者）。**附带新缺陷**：动作规则 `edit { 5 }` 字面量答案 → SIGSEGV exit 139（`DraftWritings::rewrite+0x40e1`，p15a/p15b/p5；检查器不限动作块值为节点）→ 开 **C-1216-516（defects）**；证据 `D:\Temp\c514_run_base.txt`、`D:\Temp\c514_transform_probes.txt`、`D:\Temp\c514_exitplan_build.log`、host `test/results/fetched/20261224_010026_42400_jqbe`。

## 2026-12-24T01:20+08:00 关卡 C-1216-514（a943410d51）：C-514 结论：无合法程序走到 RuntimeDiag::ExitTypeMismatch（exit_type 19/17/2，两红已止于编译期编译规则两侧结果类型检查；七路径全关，证据在 defects/history.md 01:15 行）；examples.tsv 未动；决策者 D-1224-8 定退役并入 C-1216-511，附带缺陷开 C-1216-516

## 2026-12-24T01:58+08:00 关卡 C-1216-513（c4bb43673c）：落点 c4bb43673c4d（1224-2，01:56；p1 1d1e32f6a1，p2 eb96a04dbc66，pin 4d7356d423 在内）；交回读数：graph_edits 12/12，changed 364/311/0/52/1，对 337 表 new=0，规则 29 改 0 条（5 新例全新增），AST 6234 文件 0 stale，guards 0，traces 0；探针前后见 history

## 2026-12-24T03:48+08:00 开卡 C-1216-540（D-1224-20，决策者只读代码、未跑）：C-1216-506 循环整体余切按成员拆（src/stdlib/transforms/transpose/members/loop.cpp:840-893）四处疑点——① 只有一个被求导状态且同时有收集输出时，843 行把整个元组余切直接当成该状态余切，下面又从同一元组按序号 1 起读收集的余切，两处布局说法矛盾（原 collections == 0 外层条件挡住）；② 收集输出类型按 carriedCount + c 从循环值类型取（316 行按 stateCount + collections 核对循环值成员），有不求导状态（如 int）时会取错成员，且取的是原值类型不是余切类型（状态用 stateCotangentTypes）；③ 无被求导状态、只有收集输出时 carriedCount > 0 不成立，整体余切被悄悄丢掉；④ 类型取不到时 break、拆不出时跳过，都不报拒绝，结果会少加一项梯度。反例：三个小函数（浮点状态+收集；int 状态+浮点状态+收集；只有收集），循环值既整体用又按成员用，与有限差分对照；写不出能走到的程序时说明哪一步先挡住，并删掉走不到的分支。修法一条规则：余切元组布局（哪些成员在、各是什么余切类型）只在一处算好，拆整体与填种子都从它读。C-1216-506 其余部分（整体与成员两种用法先求和）与 C-1216-511 已看过无问题。

## 2026-12-24T03:49+08:00 清理已合车道枝（D-1224-19 后顺手）：17 条已进 develop 且无工作树占用的 lane 枝删除（lane/C-1216-198-s4-value-roots、-198-s5-function-values、-198-s5-report-roots、-467、-487、-495、-496、-497、-499、-501、-502、-503、-504、-507、-510、-513、-514），release-0-3-0/item.toml 的 branches 同时移出这些名字（内容已在 develop）；仍被工作树占用的 5 条（-487、-508、-523、-524、-539 等）未动，待其树干完再删。

## 2026-12-24T04:33+08:00 开卡 C-1216-541（lane-fmt 交回 C-512 时发现的独立现象，非 C-512 范围）
sync 块里第二条语句调用 rest 函数、rest 体返回泛型调用（CALL）→ 运行时 `Runtime graph 'main' breaks its edge invariants (1 violation(s)): graph 'main': sync chain forks at node 1 (kind 11): statements 3, 5 follow it, and a block's statements are one chain`，exit 1。最小复现：`func one::<T>() => int { return 1 }` / `func total(...ts) => int { return one::<int>() }` / `func main() sync { println(0); println(total(1)) }`（期望 `0\n1\n`）。最可能代码点：`Builder::inlineRestCall`（src/compile/src/gir/builder_rest.cpp ~1175）里的 `ExpansionState`（~1080-1134）保存并在返回时恢复 `lastSyncedNode_`；rest 体里泛型调用节点 kind=CALL（非 Func），`Builder::EffectAnalysis::callIsChainStatement`（effect_analysis.cpp:2609）对非 Func 走 `runtime::isChainStatement`，`Call` 的 `carriesOrder` 是 `Always`（src/kernel/facts/chain_place.cpp:267），`Builder::visitCall`（builder_call.cpp:3969-3971）把它链到调用者 `lastSyncedNode_`，展开结束恢复旧 `lastSyncedNode_`，主块下一条语句又链到同一节点 → fork。静 loop 非必需；直接 rest 体返回泛型调用即可。读数 `test/results/fetched/20261224_042917_57840_ptc2`（run.stdout/run.stderr/run.exit，lane-fmt 临时文件已删，工作树未留用例）。
