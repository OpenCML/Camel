# 一个形参的资源身份：量体按 index 合并、resource_semantics 按三元组认，两套规则要并成一套

## 2026-12-04T21:11+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-04 夜（协调者）

- 2026-12-04 21:35（协调者） **来源**：`lane/cc-eval-readings-multi-resource-signature`（`2f9a9f1010`）补“同一形参两种资源”的诊断时，实测撞到一件事：**前端这条路上“一个形参两种资源”到不了那个诊断**——量体在 `builder_resources.cpp:82 uniteReach` 按 index 合并、类不同并成 `Unknown`；`:241 addParamUse` 也按 index 合并、第二个名字直接丢（`found->name` 只在空时才填）。所以 `measured.params` 里每个形参最多一条。
- 2026-12-04 21:35（协调者） **与此同时 `resource_semantics` 侧按（形参、ResourceClass、资源名）三元组认 `ParamUse`**（`covers`/`paramUseBefore`）⇒ **同一件事两条身份规则并存**，一条按 index、一条按三元组。
- 2026-12-04 21:35（协调者） **决策者裁定（`D-1204-290` ③）**：单开本卡；**不是放宽边界**，是把身份规则并成一套。**第一步必须先答一个问题**：语言里一个形参**能否在不同路径上带两种（类, 名）**——能，量体就按三元组各记一条、同一条内只放宽 mode；不能，就把“一个形参至多一条 use”写成**断言**，`resource_semantics` 那边退回按 index。**两条路只取一条，身份规则全程一份。**
- 2026-12-04 21:35（协调者） **多资源签名那笔按“规则一致、零行为变化”收**（同一裁定）：`builder_diagnostics.cpp:806-812` 一处三元组比较照落，交回里附“今天在 `.cml` 层不可观察”的实测证据（`func f(a: Stream, b: Stream)` 只点一个名是对的；同一形参两种资源名写不出来）。
- 2026-12-04 21:35（协调者） **优先级**：在 `opt-impl-bodies` 之后；开枝前先在 history 写清第一步的问答结论。
- 2026-12-04 21:50（协调者） **等闸位，不派车道**：决策者 `D-286` ② 定“除 `opt-impl-bodies` 那一条，其余新活等 `lane/` 未合回落到 20 以下再开”，现未合 63 条。本卡排在 `opt-impl-bodies` → `slow-cases` 之后，闸位一到就开。
- 2026-12-04 23:1x（协调者） **本轮仍不派车道**：插件提醒“空槽 3 个、这两件事项没人经手”，但**分支闸仍在**（`lane/` 未合 32 条，决策者 `D-286` ② 定“除 `opt-impl-bodies` 一条，其余新活等未合回落到 20 以下”）。所以这两件**继续等闸位**，不占槽；闸位一到先开 `resource-param-identity` 的第一步（先在 history 写清“一个形参能否在不同路径上带两种（类,名）”的结论），再开 `prl-element-grain`（它要先并 `internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md` 那页进 integration）。
- 2026-12-04 23:5x（协调者） **第一步的问答结论（只读，未起构建，`lane-kinds-oper` 交回）**：**A＝“能”，但只有一条路，而且全库 0 例。**
  - **唯一写法**：一个**句柄类型的 `var` 形参**同时（a）被交给 clause 里**点了**这个形参的 callee ⇒ 记 `(Handle, "state::Ref")`，（b）被交给 clause **不点**形参的另一个 callee ⇒ 声明侧 `gct/builder.cpp:1428-1441` 补那条 `(Variable, "")`；量体在 `addParamUse`（`builder_resources.cpp:253-260`）把两条并成 `(Unknown, 先到的名字)`。
  - **2026-12-04 23:5x 机制更正（`lane-kinds-oper` 读 `test/plans/feat/modules/resources.plan.toml:68-72` 后提出，我采纳）**：`(Variable,"")` **不是**“给 cell 赋值”产生的——那里的钉住文本是“a `var` parameter is a value handed in and handed back: the body that writes it reaches nothing outside itself”（`RESOURCES footprint bump result fresh` / `countdown none`），即 body 写 `var` 形参**到不了外面**。所以 `(Variable,"")` **只从声明侧来**：有 clause 却没点这个 `var` 形参时补的那条。
  - **反方向写不出**（每条都读到行）：形参被命名时（类,名）**由形参类型定死**（`src/compile/src/gct/builder.cpp:1342-1353`，句柄→`Handle`+`handleResourceName`，非句柄→`Object`+空名）⇒ 同一形参写不出两个句柄名；同一形参在 `uses` 里写第二次**不报错、直接 `continue`、连 mode 都不并**（`:1354-1361`，而相邻 ambient 分支 `:1397-1403` 是并 mode 的——**不对称**）；`var` 形参在 clause 里被命名被 `SemanticDiag::VariableInUses` 拒（`:1336-1341`），**除非类型是句柄**——这就是上面 `h` 合法的原因。
  - **为什么没暴露**：`var` 形参全库都是值类型（`grep 'var \w+ : (Ref|Graph|Node|Op|Region|Tag|TypeRef|Draft)' --include=*.cml` 0 命中），这条路径**语言可写、库里没人写**；量体的 `Unknown` 兜底正好把它吞了。
  - **旁证（支持走 B，而不是 C）**：检查侧本来就按三元组认——`covers`（`src/kernel/core/resource_semantics.cpp:651-663`）逐条比 `(index, cls, name)` + `coversMode`；**记录侧三处仍在按 index 合并**：`builder_resources.cpp:229-261 addParamUse`、`:77-132 uniteReach`、`resource_semantics.cpp:541-560 signatureOf`，加运行期 `src/kernel/runtime/resources.cpp:1582-1598`（**它连 `Unknown` 都不标**、静默保留先到的 (cls,name)，与编译侧不一致）。
  - **B 的改动面（11 项，方向定了才动）**：编译侧 1/2/3/4（`addParamUse` 合并键、`uniteReach`、`gct/builder.cpp:1354-1361` 重复 entry 改“同三元组并 mode／不同三元组报声明错误”、`:1429-1441` 的 `known` 判定）；kernel 5/6（`signatureOf`、`resources.cpp` 运行期）；连带 7/8/9（`toString` 的 `uses #0` 显示、`resourceKeysOf` 顺序键 `p{index}`、`draft_inline.cpp:972-996` 重编号）；头文件与文档 10（六处“一形参一条”的注释）；搬运点 review 11。
  - **C 的备选写法**（若探针翻盘）：把 1/2/5/6 四处合成一条断言（同一 index 出现不同 (cls,name) 是内部不一致），`resource_semantics` 退回按 index 认（`covers` 去掉 `cls`/`name` 比较），并把 `gct/builder.cpp:1354-1361` 的静默丢弃改成诊断。
  - **三条待验探针（要构建机，等窗口批跑；探针文件已放 `D:\Temp\cw-tip` 的 untracked，仓库零改动）**：① 编“同一 `var` 句柄形参交给 `g`（clause 不点形参，出 `(Variable,"")`）与 `hh`（clause 点形参，出 `(Handle,"state::Ref")`）”的程序，看签名打印是一条（撞 `Unknown`）／两条／编译期报错；② `std::gir` 看实参的 Norm 输入是 **Port** 还是 Gate/load（不成立 A 翻回“不能”，依据 `builder_resources.cpp:434-442`）；③ clause 点形参而声明侧补了 `(Variable,"")` 时是否报 `UsesPromiseViolated`。
  - **只记不修的三条缺陷**：① `gct/builder.cpp:1354-1361` 静默丢弃 + 不并 mode（与 `:1397-1403` 不对等）；② `resources.cpp:1582-1598` 不标 `Unknown`、保留先到 (cls,name)；③ B 落地后 `toString` 在两条同 index 时打成 `uses #0, var #0`（同一个 index 两种类，显示口径要先解决）。`uses x, var x` 的 mode 丢失也只记不修。
