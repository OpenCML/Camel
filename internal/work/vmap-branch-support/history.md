# vmap 过分支：共享走查器开分支、区域 API 与两臂重新解释

## 2026-12-03T02:01+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-03T03:30+08:00 协调者：走查器半交回（栈车）

枝 `lane/vmap-branch-support-walk` = `07e2ab5982`，基 `1c5e5e74e8`（`dm/core-transforms` 线尖；`reinterp_walk.*` 在 `origin/integration` 上不存在，所以这是**栈车**：线先落、这车紧随）。两笔：`c78561dfe6` 走查器接分支（`branch_draft` 区域表的共享版本 + `WalkHost::liftBranch`/`closeBranch` 钩子 + 五口 + 默认 `closeBranch` 修好 + 每支一丢）、`07e2ab5982` `jvp` 改用同一张表。`4 files +531/−136`。

读数：`-Plan feat/compile/transforms,rulesets -Tier fast` 得 `337/249/0/88`、空红集，与基逐名相同；五条探针（体内常量条件、两条默认、混合接管、嵌套、带批条件具名拒绝）全绿。默认 `closeBranch` 原先两条缺陷（带批条件建真分支、体内常量拿源图节点号当选择子）都已修：前者具名停，后者取"值"。

换基冲突两处，都是机械并集：`reinterp_walk.h`（线尖把 `acceptsAnswer` 折成两行，我加两个钩子）、`jvp.cpp`（`JvpLift::liftBrch` 处，取 `branch->brch()` + `addMemberReadNode`）。`range-diff` 只吸收线带来的两处改名：`NodeCase::Accs` → `NodeCase::Access`、`addAccsNode` → `addMemberReadNode`。

### 分支的值不能被同一函数体内的节点读（冻结前第一优先，在做）

> 决策者改判：这不是"冻结后"的事——`let y = if …; return y * 2.0` 是最常见的写法，vmap 过不了它，分支支持就等于没做。冻结前做，排在 `vmap-branch-support` 第一。<br>协调者同时撤回自己先前加的"超过 1 小时不进冻结前"那条红线：规矩里没有它。

**症状**（`-Tier fast`，2026-12-03T03:00）：`func f(x: float) => float { let y = if a then x * 2.0 else x * 3.0; return y * 2.0 }` 这类"分支值再被算子读一次"的函数，不在分支上拒，而在算子上拒：

```
[stderr] READING_REFUSAL {"transform":"vmap","function":"two_branches","cause":"body","uri":":op/mul_d"}
         vmap has no rule for `:op/mul_d` (an operand was not lifted …)
```

同一次运行里"分支值直接交给出口"是绿的、嵌套分支也绿，所以不是"分支不支持"，而是**分支值被节点读**这条路径没有 lift。

**原因**：关支是两段式（节点循环走完后再统一关），而臂在节点循环里被走查。循环走到 `y * 2.0` 时 `y` 那条分支还没关、`lift_[y 的支节点]` 还是空的，取操作数的口按"操作数未 lift"具名拒绝。嵌套能过，是因为臂内的支在依赖序里排在父支之前。

**改法**（不动 `dependencyOrderOf` 的排法）：改 `ReinterpWalk::run()` 的节点循环——按现成依赖序走但输入未 lift 的节点先挂起（用 `hasLift` 查 `normInputs`/`withInputs`）；一条支的臂全部就绪时立刻在循环内关它（`takenBranches` 退役）；挂起需要把 `stop` 的"操作数未 lift"标成可重试，与真拒绝区分开，否则挂起会吞掉真拒绝、把首个拒绝的位置挪错。风险面：草稿的 one-writing 约束、以及"首个拒绝挪位"会让 `feat/compile/transforms`/`rulesets` 的红绿名按名移动，必须逐名比。

**工时估计**：3–5 小时（挂起与就绪判断 ≈1h、关支移进循环 ≈1h、`stop` 可重试区分 ≈1h、红绿名梳理 ≈1–2h）。超过冻结前的 1 小时红线，冻结后做。

**在此之前的口径**：vmap 的分支支持适用于"分支值直接接到出口"与"嵌套分支"两种形状；`select` 一类宿主用例走嵌套形状（探针 `mixed_take_and_default`/`nested` 已绿），顺序 `if` 且后者读前者暂不支持。

### 读数规矩（协调者定）

这是栈车，`-AsMerge` 会把未落的 `dm/core-transforms` 整条线拉进合并树，那份读数就不是"一枝一车"。终判改为：**`transforms` 线落地后由合并位在合并树上读一次**（`reading tree = merge of 07e2ab5982 onto <新尖>`）。排车顺序：`transforms` 线 → 这车紧随。
## 2026-12-03 04:5x（协调者）gap 修好：把"关支"提前到臂就绪的那一刻（枝 `lane/vmap-branch-support-walk @ 5520db7f0c`）

`lane-witness` 第三笔（`4 files`）把 `run()` 由"一趟依赖序遍历 + 循环后统一关支"改成**扫掠**：每个节点先查它的 norm 输入是否都有 lift，没有就**挂起**；每 lift 完一个节点立刻 `closeReadyBranches(true)`，臂全就绪的支**当场关**；扫掠有进展就再扫，`pass 2` 什么都不挂起（所以"这层 lift 不了的身体"仍停在**原来那个节点、原来那句话**上），循环后 `closeReadyBranches(false)` 兜底报 `an arm of the branch was not lifted`。

**偏离派工的一处，我认**：原四步里第 3 步（把 `stop` 的"操作数没 lift"标成可重试、与真拒绝分开）**没做**——就绪检查放在调用 lift 之前，根本不会产生那种 stop，`WalkState::stop` 一字未动。好处是**既有拒绝的原文与位置一个没动**，正好消掉"首个拒绝挪位"的风险；证据是判据 `337/249/0/88` 空红集、逐名相同。

**读数（`-Plan feat/compile/transforms.plan.toml, feat/compile/rulesets.plan.toml -Tier fast -Jobs 8`，`TREE clean`）**：`[SUMMARY] total 337 / pass 249 / fail 0 / skip 88`；探针 **7/7**，新增两条并拿到确定值（`xs = [5.0, 6.0, 7.0]`）：`value_read_by_an_operator` = `[20.0, 24.0, 28.0]`（`y = if flag then x*2.0 else x*3.0; return y*2.0`）、`second_branch_reads_the_first` = `[100.0, 120.0, 140.0]`（两个顺序 `if`，后者读前者）。改前同形状是 `READING_REFUSAL … ":op/mul_d"` + `an operand was not lifted`。**one-writing 没破**：节点 lift 成功即打标、扫掠跳已打标者；337 条 plan + 7 条探针里 `requireOneWriting` 一次 abort 都没有。

**两条钉值用例暂不进车**：共享走查器只有 `vmap` 一个客户，`VmapHost::liftBranch` 是兄弟车道 `lane-stdlib-reds` 那一半（`select` 通路），`jvp` 不走共享走查器所以测不到这笔。用例文本（`.cml` 与 plan 条目）已转给该车道，并进它那一车；落地后由 `lane-witness` **终判**"钉的是这一笔、不是 `select`"。

**兄弟车道的两个卡点与结论**：① `select` 的"按类型拿函数实例"没有公开口（库函数在 C++ 侧是"按程序 + 入口图"调用的，`camel_pass_applier.cpp` 注释写死了这条），已要求限时查 `instantiateGenericAs` / `genericRuleInstance` 同族 / `StaticProgramFunction`，找不到就报候选签名、由决策者定要不要给走查器加一个 `callNamed` 口；② "臂里有副作用"的具名拒绝预扫不到节点——正解是**别预扫**：臂在源图里是一个 call 节点（`GCRegion::callSite` 注释："Arm: the call of the graph that is the arm, until it is inlined"），且 `nodeRegion(at) == 臂区域号` 是**相等**判据而臂里的块带 tags 时会再开一个 `Block` 注释区域（必漏），应在 lift 那一刻用 `isAncestorOf(armRegion, nodeRegion(ref))` 判断。
