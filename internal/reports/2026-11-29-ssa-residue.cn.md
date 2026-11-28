# SSA 残留：哪些是"按旧表示假设"的东西，哪些是活机制（只读盘点）

读的是 `origin/integration` 尖 `738ecd4bfd`，全程 `git grep <rev>` 读那一格、未 checkout、未构建、未起计划 —— 没有读数，只有静态盘点。这一页是为了让下一个人**不再从 grep 开始**。

## 一句话结论

**没有 SSA 遍在跑；有 SSA 降法，但只在 `--lowering ssa` 时走，默认 `legacy`。** 精确词形（`\bssa\b` / `\bSSA\b` / `ssa_`）在 `src/stdlib` **0 命中**，没有 `std::ssa` 这类 pass 注册：它不是一遍后处理，是 GIR builder 的一条路径 —— `config.cpp` 的 `--lowering` 解析 → `EntryConfig::ssaLowering`（`src/kernel/include/camel/core/context/context.h`）→ `program.cpp` 里交给 builder 的 `LoweringMode`。

按规范口径，**单元降法本身就是"残留"**：`docs/design-principles.cn.md` 写「`var` 一律化成 SSA … 没有保留单元的情形」。但它是迁移期的账，不是缺陷（见 §②）。

## ① 已消失（尖上 grep 不出，且能指出消失点）

1. **「另一个模块导出的顶层 `var` 在 use 处造版本 / 造 cell」** —— 消失点 `48e12cafcd`。现在 `Builder::importedModuleVariableCell`（`src/compile/src/gir/builder.cpp`）直接返回模块声明的那颗 cell（`moduleVariableResources_`），头文件注释写着「No version of the name is made here and no cell is made where the name is used: the cell the module declares is what the name denotes」。
2. **「名字解析的后备路径会替 imported var 新建一个 place」** —— 随之消失：`Builder::resolveNodeByRef` 的后备现在只剩 `UnresolvedReference`。

这一档的判断口径是「尖上还在不在」，不是从某张旧表逐条勾 —— 手上没有上一轮的盘点表。

## ② 仍在（残留本体，以及为什么它不是缺陷）

1. **规范与默认值相反**：`docs/design-principles.cn.md` 说没有保留单元的情形，而默认是 `LoweringMode::Legacy`（`src/compile/src/gir/lowering_mode.h`，默认值在 `context.h` 的 `EntryConfig::ssaLowering = false`）。
2. **单元机制仍在**：`src` 内 `:var/new` 60 处、`:var/get` 51、`:var/peek` 20、`:op/assn*` 93（`git grep -F -c` 求和）；折叠遍 `Builder::collapseNonEscapingVariableReads`（`src/compile/src/gir/builder_variables.cpp`，由 `builder.cpp` 在收尾调用）。
3. **SSA 路径只答一部分**：`builder_ssa.cpp`（766 行）、`ssa_env.{h,cpp}`、`ssa_lowering.{h,cpp}`。未取的 class 就写在 `ssa_lowering.cpp` 的 `loweringClassName`（flat / a branch arm / a loop-carried `var` / a captured `var` / an exported value / a `var` written through a path / a `var` handed to a call），未取就是拒绝：`LoweringNotImplemented`（`src/kernel/diagnostics/registry.tsv`、`semantic.cpp`），文案由 `loweringRefusalMessage` 拼。
4. **测试按"两套并存"写**：`test/plans/feat/compile/ssa_lowering.plan.toml`（177 行、10 个 `[[tests]]`：legacy/ssa 成对的正例 + 若干"按名拒绝"的钉子 + 一条反向钉"不许出现 `--lowering ssa does not handle`"）。
5. **为什么这不是缺陷**：S3b → S4b → S5 → S7 是排好序的迁移（`docs/roadmap.cn.md`，计划页 `internal/plans/2026-11-16-direct-ssa-construction.cn.md`），`S7` 才是「删整套单元机制」。在那之前，单元是默认路径**要跑**的东西：任何单点"清零"都会让默认降法停摆，或在两套事实之间造出第二份真相。

## ③ 需判断（要有人定口径，不是清单能定的）

1. **`--lowering` 的退场条件挂 S7**：`config.cpp` 的选项说明与 `lowering_mode.h` 自己写着"两种降法对比期才存在、旧路一没就走"。S7 不做，它就一直挂着 —— 它是**迁移期装置**，不是残留。
2. **`ssa_lowering.arm_nested.legacy` 是一条 `known_fail`**，`known_fail_owner` 的原话是"the cell lowering's reading … the default path, which the SSA lowering replaces"，`known_fail_reason` 说三个调用给出 `0 -1 -1` 而程序文本是 `0 1 2`。这是**默认路径上的一条真红**，被 known 钉着等 SSA 取代：任何"残留清零"的账**必须点名它**，否则会被读成"legacy 全绿"。
3. **`docs/technical/63_what_the_348_units_are.md` 的 348 是"一次测量"**：它带着 `list_sha`、口径是 `scripts/check-capture-census.mjs`，但之后未复测，分母会随 S3b/S4b 漂。读它之前先按当天的口径重测，别把 348 当现值（页面上已如此标注）。
4. **`docs/cli.md` 里 "the direct-SSA plan's S3b" 引的是计划页的步骤号**：`check-doc-links` 只查路径与符号，不查步骤号，步骤改名会静默悬空。页面已加一句"步骤号随计划页变、引用前核"。

## 防误删：`:var/get` 与 `:op/assn*` 是活算子

这一节是这一页最要紧的一条。`:var/get`、`:var/new`、`:var/peek`、`:op/assn*` **不是**旧表示的残留，它们是现尖默认降法跑着的算子：

- 执行器注册：`src/stdlib/std/builtin/executors/builtin.cpp`（`{"op/assn", __builtin__assn__}` 一类的表）；
- URI 判定：`src/kernel/include/camel/core/operator_names.h` 的 `isAssignmentUri`（`uri.starts_with(":op/assn")`）；
- 语义：`src/stdlib/std/builtin/executors/builtin_semantics.cpp` 的 `storesIntoCell`。

判据：**先问"这个 URI 在现尖有没有执行器、有没有被登记"，再谈"它是不是旧表示"**。按 `grep -e var/get -e assn` 去"清残留"，拆掉的是 legacy 降法本身 —— 那是把默认路径拆了，不是把 SSA 收尾。

另：`internal/reports` 与 `internal/reviews` 里的 SSA 命中（194 + 231 条）是史料，不入这张账。

## 怎么用这一页

1. 判"某处是不是残留"，判据是**它假设的那个形状在尖上还存不存在**，不是"文件里有没有 `var` 这个词"。反例见上一节。
2. 要清账只有一条路：`S7` 删整套单元机制。单点清零 = 第二份真相。
3. 要动 §③ 任何一条，先读计划页的步骤序；步骤号会变，路径与符号不会。