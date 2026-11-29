# C8 第一刀：`#jit` 标签、`tiles::compile` 注释纠偏，与两处墙

日期 2026-11-29。规格 `internal/plans/2026-11-30-jit-compile.cn.md`（取用尖 `origin/fsh-dev`
= `23b4cbd62a1b`，本地 `origin/fsh-dev` 原先停在 `9aaf2c0c32`，为读规格页做了一次只 fetch）。
枝 `lane/jit-compile`（CC 关键，闸门豁免）。

## 落了什么

1. `#jit` 是标准标签：`src/kernel/core/tags.cpp`，`on = Func`，`read_by = {"jit::compile"}`，
   与 `#gpu` 同一套写法（标准标签，程序里不用 import）。标签是声明事实：它不说调用会变成什么，
   那是 `jit::compile` 的改写。
2. `tiles::compile` 的注释与实现不符（规格"顺带"）：`src/stdlib/tiles.cml` 模块头与 `compile`
   的文档都写着 "compiles them and executes/runs the program"，实现是重写遍、不执行
   （`src/stdlib/tiles/src/region_pass.cpp` 的 `RegionPass::apply` 交回改写后的图）。两处都改成
   "把区域换成执行设备内核的算子、交回改写后的图"，`docs/stdlib-reference.md` 的镜像句同步。
3. 读数用的一对：`test/cases/opt/jit_compile/scalar_jit.cml`、
   `test/plans/feat/opt/jit_compile.plan.toml`（`tag_without_reader`）。

## 读数

plan `feat.opt.jit_compile`：见交回行内的 run id 与 `[PASS]`。原文（`stderr`）：

```
():?:?: [Warn]: The tag 'jit' is written, but none of the passes it names () is in the pipeline.
  A tag only allows a pass to do something; with no such pass in the pipeline the tag has no effect.
  Add the pass it names ('read_by'), or remove the tag.
```

`stdout` 是 `49`：标签不改值，程序照常跑。**警告里那个 `()` 不是笔误，是本刀量出来的缺陷**（下条）。

## 发现一：警告的遍名列表是空的，读者拿不到"该加哪个遍"

`src/kernel/execute/pass.cpp:2618-2658`：对每个 `ctx->tagUses()` 的 use，先用
`tag::isReader(reader)` 过滤 `use.readBy`，再拼 `readersText`。`jit::compile` 现在没有模块
注册它自己是 tag 读者（`core::tag::declareReader` 只在 `tiles` 的 `registerRegionPass` 里被调用），
`isReader` 答 false，于是连"声明里确实写了 `jit::compile`"这件事也被滤掉，消息印 `()`。
后果：消息让用户"Add the pass it names"，却正好不印那个名字。

两条修法，需裁一条：

- (a) 消息分两段：声明写明的 reader（不过滤）与这些 reader 里已在流水线的；`()` 变
  `(jit::compile)`，即使该遍不在流水线。
- (b) `read_by` 的名字全印、不按 `isReader` 过滤，另用一个词说明"其中已注册为读者的是谁"。

注意 `#gpu` 的既有负例（`test/cases/gpu/**/placement_no_reader.cml`，断言
`SemanticDiag::TagHasNoReader` 与 `(tiles::compile)`）走的是同一段代码：改文案要同笔改那条断言。
本刀的 plan 因此只断言前缀 `The tag 'jit' is written, but none of the passes it names (`，
两条修法下都成立。

## 发现二：墙——`jit:exec` 的内核拿不到"同一个编译入口"

- JIT 入口按**图版本**缓存在 `camel::runtime::fastVmStateOf(graph).jitEntry`
  （`src/stdlib/std/fvm/fastvm.cpp:84-91`），编译与挂接是 `FastVMSchedPass` 的私有成员
  （`fastvm.h:376-395`：`compileAndCacheGraph` / `jitFnOf` / `attachJitEntry` / `jitEntryCount`）。
- 执行机器码要 `jit::JitContext`，它第一个字段是 `FastVMSchedPass *vm`
  （`src/stdlib/std/fvm/jit/runtime/trampoline.h:18`），所以脱离一个 VM 实例调不了入口。
- 因此"与 `std::jit` 同一个编译入口"要求 fvm 侧开一个公开入口，形如
  `jit::JitEntryFn FastVMSchedPass::jitEntryFor(camel::runtime::GCGraph *)`（内部仍走
  `compileAndCacheGraph`，缓存就是版本缓存）＋ 一个 `invokeJitFrame(entry, frame)`；或者
  `jit:exec` 的内核自建一个 `FastVMSchedPass`、用 `callPrepared(entryPc, frame, ...)` 走
  `invokeCallOrJit`（编译缓存交给 VM，但每次调用一个 VM 实例/线程）。前者小、后者不需改 fvm
  但是第二条执行路径，与"一处不另起"相悖。**推荐前者，需 fvm 负责人对表**。
- 另外，规格第 4 条要"JIT 编不了的函数：遍报诊断点出函数与算子"。现有
  `jitCompileFailedOf` 只记一个 bool（`fastvm.cpp`），没有原因；诊断要入口能回答原因，这也要
  在 fvm 侧一并开口。

## 发现三：墙——"调用换成 OPER"的替换原语不在公开面上

`RuntimeGraphRewritePass` 只给 `apply(program, out) -> const Program *`
（`tiles/src/region_pass.cpp:17-83`）；`tiles::compile` 的替换全部藏在 `outlineRegions`
（`tiles/src/region_outline.cpp`）。stdlib 侧没有"把某个调用节点换成 `OPER jit:exec`、`with` 0
接被调函数的函数常量、数据与同步/顺序边原样转接"的公开函数。下一步要读
`region_outline.cpp` 的替换原语（或 `draft`/`session` 的等价 API）后再写，并按
`docs/design/effects/edges.cn.md` §4 接边。

## 下一步（按依赖）

1. fvm 侧公开入口（发现二）——需对表，是小改动但越模块。
2. 重写原语（发现三）→ `jit::compile` 的 `apply`：遍历调用点，被调函数带 `#jit` 则替换。
3. 模块脚手架：`src/stdlib/jit.cml` + `src/stdlib/jit/` + CMake，`registerModulePass("jit::compile")`
   与 `core::tag::declareReader("jit::compile")`；`jit:exec` 的算子登记照 `tiles:exec` 的放法。
4. 三件读数：`std::jgir` 里出现 `jit:exec` 且无调用残留；`jit::compile std::nvm` 与 `std::jit`
   逐值一致；缓存命中读数（第二次编译同版本不重建）。
5. 负例（不支持的算子 → 诊断点名函数与算子）、`#jit` 无 `jit::compile` 的警告（本刀已有，等发现一
   的裁决后补齐遍名）、RQ2 替身（`benchmarks/rq2/ablation.py` C1 → C0 对照）。

## 本刀不含

`jit:exec` 算子与内核、编译缓存读数、`std::jgir` 的 `jit:exec` 读数、RQ2 替身。按规格要求
"不静默退回解释执行"，在内核没有真机器码之前，本刀不写那条读数，也不声称已编过。