# 资源足迹分歧表（`test::resource_transition` 对照遍）

这套对照遍对每个程序体问同一个问题：这个体在**冻结图**上会碰到哪些资源（类、名字、绑定位置、模式、区域），
并把它在 builder 侧（编译期测量出的资源签名，`gir::measuredReachOf`）与 runtime 侧（运行期 `rt::footprintOf`）的作答并排打印。
本页是它的逐例读数，供 0.3.0 的 R1、R2 对着比变化；这条对照遍与它的计划在 R2 里会被删掉，所以这份读数只此一次能取。

## 怎么测的

- 树：`e67af139cf` 的临时树（detached），R0 时候的那个尖；这条对照遍只在这里能跑。
- 构建：`-Build release`；跑法：`-Jobs 1` 串行（行与行才可比）；计划 `test/plans/r0/transition.plan.toml`，79 条，一条一个 `test/cases/effects/*.cml`，pass 写 `test::resource_transition`。
- 命令：`pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <临时树> -Plan test/plans/r0/transition.plan.toml -Build release -Jobs 1 -QueueOnTreeLock`。
- 每条读数取自 `MASK <体> builder=<足迹> runtime=<足迹> agree=yes|no` 这一行；一个用例打印几行，取决于它的程序有几个体。
- 打印出来的 stdout 行有长度上限，超长的行被截断；分歧的全文取自同一条失败行的 `DIS:` 段（那里每一条都完整），所以 37 条分歧行一条不少。

## 计数

| 计数 | 值 |
| --- | --- |
| 计划条目 | 79 |
| 到冻结图（打印了 MASK 行） | 42 |
| 两侧一致 | 30 |
| 有分歧 | 12 |
| 没到冻结图（编译期被拒） | 37 |
| mask 行合计 | 114（其中分歧 37 行） |

前四项（79 例、42 例到冻结图、30 例一致、12 例分歧）与 R0 交回时口头报的数一致。这次换到 release 构建、`-Jobs 1` 串行重测，四个数不动：它们不依赖那次用的构建配置与并发宽度。

> **口径（最容易被误引的一处）**：`一致 30` 是**到冻结图的 42 例**的子集口径，不是全 79 例的口径。按 `disagree=0` 直接数全 79 例会得到 **67**：67 = 37（未到冻结图的拒绝用例，它们不打印 mask 行，谈不上一致或分歧）+ 30（到冻结图且两侧一致）。两个数不矛盾：67 是“没有分歧的条目数”，30 是“到冻结图且两侧一致的条目数”。

分歧按用例数：`[ANY]` 11 例、`[CAP]` 8 例、真差 2 例。
分歧按 mask 行数：`[ANY]` 24 行、`[CAP]` 14 行、真差 2 行。
两者相加都超过 37 行，因为同一个用例、甚至同一条 mask 行可以同时带两个类别：一条作答里既有通配写法之差，也有 capture 的表达力之差。

## 类别

| 类别 | 一句话 | 依据 |
| --- | --- | --- |
| `[ANY]` | 两侧说的是同一件事（“碰到某个类不明的资源，改它”），只是写法不同：builder 把它记成五个具名类各一条 `(any)`，runtime 记成一条 `rmw unknown (any)`。 | `ResourceClass::Unknown` 的定义就是“Any of the others”；builder 那五条来自 `unplaceableReach` 与 `readUnknownValue`，runtime 那一条来自它命不出类的通路。 |
| `[CAP]` | 对一个 capture，builder 只能说“第 N 个捕获的变量”，runtime 知道那个捕获实际是什么资源：签名里的 capture 只有序号，没有类与名。 | `ResourceSignature::captures` 记的是序号，测量侧因此写 `rmw variable capture N whole`；runtime 写实际资源的类与名（这里是 `handle state::Ref`），两侧的绑定位置与区域相同。 |
| 真差 | 两侧对同一个体的足迹说法不同，不是写法不同。 | 见「两条真差」一节。 |

## 逐例表

“足迹”一栏是该用例每个体的作答，一个体一行；一致的行两侧相同，分歧的行把两侧分开写。

| 用例 | builder 侧足迹 | runtime 侧足迹 | 类别 | 说明 |
| --- | --- | --- | --- | --- |
| `effects_a_wait_statement_is_kept` | main: external; write ambient clock | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_atomic_block_list` | main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_atomic_block` | main: external; write ambient console<br>withdraw: rmw handle state::Ref norm 0 whole | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_atomic_blocks_empty` | main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_atomic_called_by_each_round` | main: external; write ambient console<br>withdraw: rmw handle state::Ref norm 0 whole | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_atomic_console` | main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_atomic_each_rounds_counted` | main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_atomic_exclusive_listed` | listed: external; rmw ambient session; rmw handle state::Ref norm 0 whole<br>main: external; rmw ambient session; write ambient console<br>send: none | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_atomic_exclusive_unlisted` | — | — | 未到冻结图 | SemanticDiag::AtomicUnlistedExclusive：编译期被拒，没有冻结图可问 |
| `effects_atomic_list_untouched` | main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_callback_captured_handle_opt` | __g_63__: rmw variable capture 0 whole<br>apply: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console | __g_63__: rmw handle state::Ref capture 0 whole<br>apply: external; rmw unknown (any)<br>main: external; rmw unknown (any); write ambient console | [CAP] + [ANY] | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）（3/3 个体分歧） |
| `effects_callback_write_through_parameter` | __g_63__: rmw variable capture 0 whole<br>__g_64__: rmw variable capture 0 whole<br>apply: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); rmw variable capture 0 whole; write ambient console | __g_63__: rmw handle state::Ref capture 0 whole<br>__g_64__: rmw handle state::Ref capture 0 whole<br>apply: external; rmw unknown (any)<br>main: external; rmw handle state::Ref capture 0 whole; rmw unknown (any); write ambient console | [CAP] + [ANY] | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）（4/4 个体分歧） |
| `effects_clock_clause_is_a_write` | later_than_epoch: external; write ambient clock<br>main: external; rmw ambient clock; write ambient console | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_clock_clause_read_is_refused` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_declared` | main: external; rmw ambient console; rmw ambient db | main: external; rmw ambient console; rmw ambient db; rmw handle (any) | REAL | 说法不同，不是写法不同（1/4 个体分歧） |
| `effects_each_collects_a_handle_read` | main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_each_reads_a_parameter_ref` | main: external; write ambient console<br>read_one_round: read handle state::Ref norm 0 whole | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_effect_through_parameter` | add: rmw variable capture 0 whole<br>dropped: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>guarded: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); rmw variable capture 0 whole; write ambient console | add: rmw handle state::Ref capture 0 whole<br>dropped: external; rmw unknown (any)<br>guarded: external; rmw unknown (any)<br>main: external; rmw handle state::Ref capture 0 whole; rmw unknown (any); write ambient console | [CAP] + [ANY] | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）（4/4 个体分歧） |
| `effects_entries_read_external` | main: external; read ambient clock; rmw ambient console<br>probe: none<br>stamp: external; write ambient console | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_err_atomic_nested` | — | — | 未到冻结图 | SemanticDiag::AtomicNested：编译期被拒，没有冻结图可问 |
| `effects_err_atomic_unknown_footprint` | — | — | 未到冻结图 | SemanticDiag::AtomicUnknownFootprint：编译期被拒，没有冻结图可问 |
| `effects_err_callee_clause_reaches` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_capture_escapes` | — | — | 未到冻结图 | SemanticDiag::FunctionNameAsValue：编译期被拒，没有冻结图可问 |
| `effects_err_closure_capture_pure` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_group_cycle` | — | — | 未到冻结图 | SemanticDiag::ResourceGroupCycle：编译期被拒，没有冻结图可问 |
| `effects_err_handle_not_nominal` | — | — | 未到冻结图 | SemanticDiag::HandleTypeNotNominal：编译期被拒，没有冻结图可问 |
| `effects_err_inferred_invariant_position` | — | — | 未到冻结图 | SemanticDiag::ResourceInferenceConflict：编译期被拒，没有冻结图可问 |
| `effects_err_inferred_not_pure` | — | — | 未到冻结图 | SemanticDiag::NoMatchingFunction：编译期被拒，没有冻结图可问 |
| `effects_err_many_parameters_pure` | — | — | 未到冻结图 | （日志把诊断名截断了；这是一条拒绝用例）：编译期被拒，没有冻结图可问 |
| `effects_err_mutual_recursive_pure` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_promise_note` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_promise_through_parameter` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_pure_and_uses` | — | — | 未到冻结图 | SemanticDiag::PureAndUses：编译期被拒，没有冻结图可问 |
| `effects_err_pure_body` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_pure_body2` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_pure_parameter_write` | — | — | 未到冻结图 | SemanticDiag::NoMatchingFunction：编译期被拒，没有冻结图可问 |
| `effects_err_pure_recursive` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_pure_var` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_read_entry_writes` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_recursive_pure` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_resource_exclusive_readonly` | — | — | 未到冻结图 | SemanticDiag::ExclusiveReadonlyResource：编译期被拒，没有冻结图可问 |
| `effects_err_resource_exclusive_unordered` | — | — | 未到冻结图 | SemanticDiag::ExclusiveUnorderedResource：编译期被拒，没有冻结图可问 |
| `effects_err_resource_not_imported` | — | — | 未到冻结图 | SemanticDiag::UnknownResource：编译期被拒，没有冻结图可问 |
| `effects_err_resource_observed_readonly` | — | — | 未到冻结图 | SemanticDiag::ObservedReadonlyResource：编译期被拒，没有冻结图可问 |
| `effects_err_resource_readonly_write_word` | — | — | 未到冻结图 | SemanticDiag::ReadonlyWriteModifier：编译期被拒，没有冻结图可问 |
| `effects_err_resource_unordered_overwriting` | — | — | 未到冻结图 | SemanticDiag::UnorderedOverwritingResource：编译期被拒，没有冻结图可问 |
| `effects_err_unknown_resource` | — | — | 未到冻结图 | SemanticDiag::UnknownResource：编译期被拒，没有冻结图可问 |
| `effects_err_uses_live` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_variable_in_clause` | — | — | 未到冻结图 | SemanticDiag::VariableInUses：编译期被拒，没有冻结图可问 |
| `effects_err_wide_parameters` | — | — | 未到冻结图 | （日志把诊断名截断了；这是一条拒绝用例）：编译期被拒，没有冻结图可问 |
| `effects_err_write_entry_reaches` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_err_write_readonly_resource` | — | — | 未到冻结图 | SemanticDiag::ReadonlyResourceWritten：编译期被拒，没有冻结图可问 |
| `effects_exported_resource_imported` | main: external; rmw ambient test_support::rendezvous_point; write ambient console<br>meet: none | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_exported_resource_qualified` | main: external; rmw ambient test_support::rendezvous_point; write ambient console<br>meet: none | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_generic_parameter_takes_instantiation` | apply: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console | apply: external; rmw unknown (any)<br>main: external; rmw unknown (any); write ambient console | [ANY] | 同一主张两种写法（五类通配 vs `unknown`）（2/3 个体分歧） |
| `effects_handle_read_after_a_call_in_a_closure` | __g_64__: rmw variable capture 0 whole<br>__g_65__: rmw variable capture 0 whole<br>__g_66__: rmw variable capture 0 whole<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console<br>straight: external; read handle state::Ref norm 1 whole; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>through_a_closure: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any) | __g_64__: rmw handle state::Ref capture 0 whole<br>__g_65__: rmw handle state::Ref capture 0 whole<br>__g_66__: rmw handle state::Ref capture 0 whole<br>main: external; rmw unknown (any); write ambient console<br>straight: external; read handle state::Ref norm 1 whole; rmw unknown (any)<br>through_a_closure: external; read handle state::Ref norm 1 whole; rmw unknown (any) | [CAP] + [ANY] + REAL | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）；说法不同，不是写法不同（6/6 个体分歧） |
| `effects_hof_callback_effect_footprint` | inc: none<br>main: external; rmw ambient console<br>prelude::map<int, int, (item: T) => U pure>: none<br>prelude::map<int, int, (item: T) => U uses var console>: external; rmw ambient console<br>show: external; write ambient console | 同左 | 一致 | 两侧逐体相同（5 个体） |
| `effects_hof_map_effect` | main: external; rmw ambient console<br>prelude::map<int, int, (item: T) => U uses var console>: external; rmw ambient console<br>show: external; write ambient console | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_hof_map_pure` | inc: none<br>main: none<br>prelude::map<int, int, (item: T) => U pure>: none | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_inferred_recursive_is_empty` | main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>show: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any) | main: external; rmw unknown (any)<br>show: external; rmw unknown (any) | [ANY] | 同一主张两种写法（五类通配 vs `unknown`）（2/3 个体分歧） |
| `effects_native_clause_wrong` | — | — | 未到冻结图 | SemanticDiag::UnresolvedReference：编译期被拒，没有冻结图可问 |
| `effects_ok_capture_local_var_as_value` | __g_63__: none<br>main: external; write ambient console<br>total: none | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_ok_capture_local_var` | __g_63__: none<br>main: external; write ambient console<br>total: none | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_ok_recursive_pure` | even: none<br>fact: none<br>main: external; write ambient console<br>odd: none<br>plain: external; write ambient console | 同左 | 一致 | 两侧逐体相同（5 个体） |
| `effects_overcounted_writer_keeps_the_value` | apply: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw handle state::Ref norm 2 whole; rmw object (any); rmw variable (any)<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console | apply: external; rmw handle state::Ref norm 2 whole; rmw unknown (any)<br>main: external; rmw unknown (any); write ambient console | [ANY] | 同一主张两种写法（五类通配 vs `unknown`）（2/3 个体分歧） |
| `effects_pure_parameter_takes_lambda` | __g_63__: none<br>main: external; write ambient console<br>usePure: none | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_pure_parameter_takes_pure` | main: external; write ambient console<br>twice: none<br>usePure: none | 同左 | 一致 | 两侧逐体相同（3 个体） |
| `effects_pure_reads_a_ref` | first: read handle state::Ref norm 0 whole<br>main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_pure_reads_an_external_resource` | exists: external; read ambient fs<br>main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_pure_writes_an_external_resource_is_refused` | — | — | 未到冻结图 | SemanticDiag::UsesPromiseViolated：编译期被拒，没有冻结图可问 |
| `effects_read_write_entries` | main: external; rmw ambient acc; rmw ambient console; rmw ambient scale<br>maybe: none<br>reads: none<br>shout: external; write ambient console<br>writes: none | 同左 | 一致 | 两侧逐体相同（5 个体） |
| `effects_readonly_resource_read` | main: external; read ambient graph; write ambient console<br>twice: none | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_resource_modifier_words` | main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（1 个体） |
| `effects_two_calls_through_values_keep_both_writes` | __g_63__: rmw variable capture 0 whole<br>__g_64__: rmw variable capture 0 whole<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console<br>run: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw handle state::Ref norm 2 whole; rmw object (any); rmw variable (any) | __g_63__: rmw handle state::Ref capture 0 whole<br>__g_64__: rmw handle state::Ref capture 0 whole<br>main: external; rmw unknown (any); write ambient console<br>run: external; rmw handle state::Ref norm 2 whole; rmw unknown (any) | [CAP] + [ANY] | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）（4/4 个体分歧） |
| `effects_two_references_write_one_object_unsynced` | __g_63__: rmw variable capture 0 whole<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console<br>twice: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw handle state::Ref norm 2 whole; rmw object (any); rmw variable (any) | __g_63__: rmw handle state::Ref capture 0 whole<br>main: external; rmw unknown (any); write ambient console<br>twice: external; rmw handle state::Ref norm 2 whole; rmw unknown (any) | [CAP] + [ANY] | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）（3/3 个体分歧） |
| `effects_two_references_write_one_object` | __g_63__: rmw variable capture 0 whole<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console<br>twice: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw handle state::Ref norm 2 whole; rmw object (any); rmw variable (any) | __g_63__: rmw handle state::Ref capture 0 whole<br>main: external; rmw unknown (any); write ambient console<br>twice: external; rmw handle state::Ref norm 2 whole; rmw unknown (any) | [CAP] + [ANY] | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）（3/3 个体分歧） |
| `effects_uses_ambient_covers_body` | main: external; rmw ambient console<br>shout: external; write ambient console | 同左 | 一致 | 两侧逐体相同（2 个体） |
| `effects_var_parameter_write_outside_sync` | __g_63__: none<br>__g_64__: none<br>bump: none<br>main: external; write ambient console | 同左 | 一致 | 两侧逐体相同（4 个体） |
| `effects_writer_table_through_callee` | __g_63__: rmw variable capture 0 whole<br>apply: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any)<br>main: external; rmw ambient (any); rmw foreign (any); rmw handle (any); rmw object (any); rmw variable (any); write ambient console | __g_63__: rmw handle state::Ref capture 0 whole<br>apply: external; rmw unknown (any)<br>main: external; rmw unknown (any); write ambient console | [CAP] + [ANY] | capture 只有序号，类与名在签名里不可知；同一主张两种写法（五类通配 vs `unknown`）（3/3 个体分歧） |

## 两条真差

1. `effects_declared` 的 `main`：runtime 多出 `rmw handle (any)`，builder 侧没有这一条。runtime 的走法在一个声明过的体上碰到了它说不出名字的 handle，编译期测量出的签名里没有对应的通配；这不是同一件事的两种写法，是 runtime 多认了一项资源。
2. `effects_handle_read_after_a_call_in_a_closure` 的 `through_a_closure`：builder 侧给五个类各一条 `(any)`，runtime 侧给 `read handle state::Ref norm 1 whole` 加 `rmw unknown (any)`。runtime 点名了一个具体的 handle 读（模式 `read`），builder 只给「五个类之一、写」；资源的具体程度与读/写都不同，不是写法之差。

## 给 R1、R2 的话

- 这张表的可比前提是同一棵树、同一构建配置、`-Jobs 1`；比的是每个体（`MASK` 行的第一列）的答案，不是行序，也不是行数。
- R1/R2 若改 builder 侧的足迹测量或 runtime 的 `footprintOf`，逐例比这张表。`[ANY]` 与 `[CAP]` 是已知的写法/表达力差：它们换了形状（消失、或两侧变一致）说明其中一侧改了表达方式，那本身要进红表。
- 没到冻结图的 37 条是**拒绝用例**（`err_*`、`pure_*`，以及几条 `atomic`/`clause` 的拒绝）：编译期给了诊断、`exit=1`，不产生冻结图。它们在这份对照里的作用是“这些程序仍然被拒”，不是足迹比较的对象。
