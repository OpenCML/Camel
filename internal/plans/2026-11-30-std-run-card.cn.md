# 派工卡：`std::run` 一格（CC 六格之一）

> 读→卡，不写实现。读数取于 `origin/integration = 4f665ceda1`（2026-11-30 08:33，构建树 `lane-each-collect`）。
> 结论先说：**这一格在基上已经成立并已绿**。本卡的价值在于把"成立"的判据钉住、把"候选加强"与"不要装回来"写清，供派工时决定"补钉子"还是"归档"。

## ① 目标一句话

`std::run` 是"运行这个程序"这一步：写下的遍跑完、图还没变空时（一个遍都没写也是这样）交给它；它本身是调度遍，目标是 `.opencmlrc` 的 `passes.run`（未命名时为 `std::fvm`）。目标是**非调度遍**时，必须在**任何东西执行之前**拒绝：stdout 为空（程序唯一的效应从未发生）、退出码非零、诊断同时点名 `passes.run` 与那个遍名。

依据：
- `docs/design-principles.cn.md` 第 9 节"遍的输入与输出都是图"一段（三类遍、不设字段记录类别）与紧随其后的一句"写下的遍跑完、图还没变空时（一个遍都没写也是这样），交给 `std::run`；`std::run` 就是'运行这个程序'这一步"。
- `docs/cli.md` 的 "Default pipeline." 与 "Pass parameters" 两节：无遍时 `std::run` 运行；遍参数写在遍名之后、`key=value` 形式，属于被交付的那个遍。
- `src/stdlib/std.cml` 的 `run` 声明与其上方注释：`export func run::<F>(f: F) => F! when is_function::<F>()`；注释写明"它的 kernel 由 core 注册（`src/kernel/execute/pass.cpp`）；它自己没有参数——参数属于它交付的那个遍"。

## ② 今天的事实（都已在基上成立，逐条给位置）

1. **声明**：`src/stdlib/std.cml` 中 `run` 的导出函数存在（见 ① 引文）。
2. **kernel 注册与"回退"语义**：`src/kernel/execute/pass.cpp:73-76` 的注释写明 `std::run` 代表"跑这个程序"，及 `.opencmlrc` 的 `passes.run` 可以另指一个调度遍。
3. **目标解析与拒绝**：`src/kernel/execute/pass.cpp:2361`（`setRunPassTarget` 一族）与 `:2382`、`:2409`、`:2420` 三处的诊断文本形如
   `"`passes.run` names '{}', which is not a scheduling pass; ..."`。
   ⇒ **"非调度遍当目标 ⇒ 运行前拒绝"这条已经在基上成立**，并且诊断同时点名 `passes.run` 与那个遍名。
4. **用例已存在且已绿**：`test/plans/feat/compile/run_pass.plan.toml` 的 `run_is_a_pass`（python 驱动 `test/cases/compile/run_pass/run_is_a_pass.py`），其中 **C 段**正是本卡的判据：`passes.run` 写 `std::opt` ⇒ 拒绝、`stdout == ""`、`stderr` 同时含 `passes.run` 与 `std::opt`、退出码非零。
   **今晨读数**（`camel-remote.ps1 -Plan test/plans/feat/compile/run_pass.plan.toml`，`-Tier fast`，`-Jobs 2`）：
   `[PASS] run_is_a_pass 802.29 ms`、`[SUMMARY] total: 1, pass: 1, fail: 0`、`BUILD_EXIT=0`、
   `[provenance] tip 4f665ceda1… | binary built 2026-11-30T08:33:54+08:00 | tree /home/zjwei/camel-work/lane-each-collect`。
5. **"不要装回来"**：`741bf4b7f5`（`execute: a program's pass call reads the operator table, and a scheduling pass is a pass`）删除了诊断 `SchedulingPassCalled 0x000113`（见 `src/kernel/diagnostics/registry.tsv`、`messages/semantic.cpp`、`docs/diagnostics.md` 三处的删除）。**派工时不得把这枚诊断或它的语义装回来**：它删除的理由是"调度遍就是一个遍"，不是"少了一条检查"。

## ③ 要改的点

**没有已确认的实现缺口。** ①②③④ 四条判据在基上都已满足（含读数）。

以下三项是**候选加强**，需你裁后才成为活，且都属"加钉子"，不属"加功能"：

- **候选 A**：把 C 段从 python 用例提升为计划级断言？不建议——python 用例已能同时看 stdout/stderr/exit 三件事，计划级 `expect_stdout_exact` 看不到"stdout 为空且 stderr 指名"，重复且更弱。
- **候选 B**：`run_is_a_pass` 目前只跑 `std::opt` 一种非法目标；若要防"某种非法目标恰好被当调度遍放过"，可加第二个非法目标（一个重写遍以外的形状，例如导出的翻译遍）。这是**唯一有边际价值**的加强。
- **候选 C**：给 `passes.run` 的三种取值（未写、写调度遍、写非调度遍）各留一句注释在 `pass.cpp:2361` 附近，说明"为什么只有第三种拒绝"。属文档，不属回归资产。

冲突与顺序：三项互不冲突；若 B 落地，它只碰 `test/cases/compile/run_pass/run_is_a_pass.py` 与可能的计划，**不碰 `src/**`**，与任何车道无写冲突。

## ④ 判据（可执行）

1. `node scripts/test.js test\plans\feat\compile\run_pass.plan.toml`（或经 `internal/tools/camel-remote.ps1 -Plan …`）⇒ `[SUMMARY] total: 1, pass: 1, fail: 0`，且 `[provenance]` 的 `tip` 是本次尖、`dirty: 0`。
2. `run_is_a_pass` 的 C 段三条同时成立：拒绝（`returncode != 0`）、`stdout == ""`、`stderr` 含 `passes.run` 与 `std::opt`。**三条必须一起断言**——只断言"退出码非零"时，一个"先跑完再报错"的实现也能过关。
3. `feat/compile` 与 `feat/opt` 两层整跑，相对 pg94 的名单**逐名新增红 0**（只比名字，不比计数）。
4. `git grep -n 'SchedulingPassCalled' origin/integration -- src` 为 **0**：`741bf4b7f5` 删掉的那枚诊断没有被装回来。
5. `git diff origin/integration -- src/kernel/diagnostics/registry.tsv docs/diagnostics.md` 为 **0 行**（本卡若只加测试，这两处不该动）。

## 附：读数与口径备注

- 本卡所有"已成立"都附了位置或读数；没有一条凭印象。
- 若派工后发现上面任一条不成立，**先怀疑本卡的读数**（比如读到的是别的树/别的 ref），再怀疑代码：本卡写于 `origin/integration = 4f665ceda1`，构建时间 `2026-11-30T08:33:54+08:00`。