# core-no-publish

语义层没有程序对象；图的释放只有一条路。

- 主人：决策者（子代理 `dev-release`，枝 `dm/core-no-publish`、`dm/core-release`）。
- 判据原文在 `internal/plans/2026-12-04-freeze-acceptance.cn.md` 第二节。

## 记录

- 2026-12-02 16:45（协调者）立项（`D-1202-165`）：①语义层没有程序对象——**提交只交回新函数值、不替换上下文的"当前运行程序"**，删提交间比较并交换/`rebase`/冲突合并，游离程序的手工登记删掉、生命周期只看可达；②**图的释放只有一条路**——`capacity.fold_clone_limit` 的段错误（`SIGSEGV`，伴 `std::opt constant_budget=100000000` 的 "block space (data blocks) is exhausted"）与 Debug 两处内核断言。

## 22:45 五条 poison 红判为本枝真缺陷

- `dm/core-no-publish-2@a8db16a3e2` 合 `ff0eb4ae84` 的读数 `total 10974 / fail 21 (known 12, new 9)`；其中 `catalog.doc_is_generated` 是机械红（随 `cli-pass-defaults` 落地消，不归本枝），`provenance`/`integration_readings`/`promote` 三条归工具侧。
- **五条 `poison:` 判为真缺陷**：`poison:modules.rules:rules.rewrite_pass`、`…:rules.rewrite_pass_on_every_backend.fvm`、`poison:modules.rules_libraries:rules.accuracy_log_of_softmax_rule`、`…_of_softmax_values`、`poison:modules.selected_protection:pure.direct.11`。**机理**：上下文不再持有"当前程序"之后，改写遍造出的值在仍被使用时没有根。**修法**：在产出处补根（**谁持有谁作根**；流水线把结果当值传就是根），**不恢复上下文的程序根**。
- 修完推新尖，**当轮重读这 5 条（nvm、fvm 下 poison）**。
- `rewrite_inline` 已 PASS、**不并判**；上轮两条真红 `frontend.ast_record_changed`、`rewrite_inline` 均转 PASS；`graph_pass_function` 记为 6/6（子代理的 5/5 少算了后端三条之一）。

## 23:35 `core-release` 可落；补用例排在毒化修复之后

- `dm/core-release@5d1a45be13` 枝面读数：`reading tree = merge of 5d1a45be13 onto 255dab4937 as 8c0bc4c134ea`，`total 3167 / pass 3160 / fail 2 (known 2, new 0) / skip 3`，两红为 `linear.var_reference/var_pipelines` 与 `consistency.runner/runner.backend_matrix`（均在已收录表），`TREE clean 0→0`，`dirty=0`。**可落**（决策者确认）。
- **8 个源文件带成 `100755`**（`context.cpp/.h`、`runtime/graph.h`、`runtime/program.cpp`、`fvm/fastvm.cpp/.h`、`prl/taskflow.cpp/.h`）：`dm/` 枝不改历史，**可执行位在合并时去掉**（合并位执行）。
- **缺一条用例**：这枝两个非合并提交只改 8 个源文件、没加测试，"释放时清缓存条目"目前只有"3167 条不回归"的间接读数；**补一笔用 `FreedGraphWatch` 断言条目被清的用例，交 `dev-release`，排在毒化修复之后**。
- 旁证：这份读数里两条 catalog 红（`doc_is_generated`/`coverage_zero`）消失 ⇒ 重生成已在尖 `255dab4937` 生效。

## 00:35 送测 `dm/core-no-publish-2@d584de1a45`（`D-1202-326`）

- 内容：语义层不再有"程序对象"——提交只交回新函数值、流水线把遍的结果当值传、比较并交换与 rebase 与冲突合并删除；上轮 5 条 poison 红的根因是 Lang 遍交回的函数值放在 C++ 局部槽里不作根，**修在产出处**（遍执行期间持有它读出的程序；流水线在 `apply` 一返回、任何安全点之前就钉住返回的程序），没有恢复上下文级的根。
- 枝内含毒化修复 `9046bbc27f` 与合尖。
- 作者自报读数：5 条 poison 全过、`edges 18/18`、`graph_facts 13/13`、`graph_function 9/9`、`rules 110/110`——**读数车道要复现或否证**。
- 读法：新口径（默认后端 + 按改动选计划；改动碰运行时/回收 ⇒ 按后端所属路径表）+ **5 条 poison 在 `--gc-check poison` 下**。
- 队列位置：**批 A 之后单独一车**（与 `release` 都动 `program`/`draft_session`）。


## 2026-12-04 07:16 协调者：定版前不改语义，重开后第一顺位

- 状态：开发一天无新提交（已 1d1h）。
- 处置：同上——**定版前不碰语义**；定版后换底再判。
- 依据：插件 `item-overrun` 提醒。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：搁置（决策者 `D-1204-293`）

- 2026-12-04 21:35（协调者） **暂息改判为「搁置」**（决策者原话）：本事项是核心层收敛，归决策者的子代理在 dm/ 枝上做；**今晚排在 opt-impl-bodies、slow-cases、esource-param-identity 之后**，眼下没人在做，阶段写「开发」不真。**不删不取消。**
- 2026-12-04 21:35（协调者） **恢复方式**：截稿后先修 std::opt 交回语义与两张测试卡（slow-cases、esource-param-identity）；恢复时由决策者子代理从
本事项最后那一笔
接着做，并在本 history 写清「从哪接着做」。
- 2026-12-04 21:35（协调者） **枝**：
枝 `dm/core-no-publish`、`dm/core-release`、`dm/core-program-tables`
；清单按实际存在的枝重写（保留 **1** 条
，移除 **3** 条已删/已被取代的（dm/core-no-publish、dm/core-release、lane/core-release-freegraph）
）。
- 2026-12-04 22:1x（协调者） 清理 D-1204-301：枝 $branch 已删，存档标签 $tag（-d) @ d0abf49036）。**删的是枝，不是这件事**：恢复时从标签重开（git switch -c dm/core-program-tables (已合）。

## 2026-12-06 清理线：阶段由「搁置」改为「等第三阶段」

- 依据：\internal/plans/2026-12-05-to-0-3-0.cn.md\ 主线条 1 / 9 / 11 与「顺序」四阶段——主线条 1 的八件之一；顺序表第三阶段点名「`Program` 退场与环境表」。
- 搁置的理由（截稿与合并队列没有车道）已经消失；本项属于 0.3.0，不再作为搁置项挂着。

## 2026-12-10T14:18+08:00 lane-misc：安排

无归属枝登记：branches 加上今天无归属清单里归本事项的 1 条 —— "lane/C-1210-701-held-graphs-rewrite"。

## 2026-12-10T14:32+08:00 lane-misc：交接

把 "lane/C-1210-701-held-graphs-rewrite" 从 branches 摘掉：它做的是卡片 701 的方案 1（held-graphs 见证从库里读体），而 701 挂在 release 的退场清单里，归 release-0-3-0；本事项那条（语义层没有程序对象）是另一个目标。此处 branches 退回空。

## 2026-12-16 16:35 协调者：从 backlog 收一张 kind 身份卡

`C-1204-207` 移入 [worklist-from-backlog.md](worklist-from-backlog.md)。Loop 的三字段、`bodyBytes` 的 Oper 定长、`valueTypeSource` 退出表和 `-Werror=switch` 已落（表见 `ab4460a2b8`，告警开关见 `2fb7781e84`）；仍欠的是 Call/Func 按名/按值的身份规则，`fact_persist` 现在对 Call 只哈希 `callKind`、对 Func 只哈希被调图名，正等本事项按环境表结构地给出“按名/按值”后再改。
