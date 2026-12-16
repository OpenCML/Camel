# 从 backlog 移入的工作清单

`internal/backlog.md` 里日期早于 2026-12-07、状态不是完成且判为「真还没做」的卡，移入核心层分支区域。
每张保留原卡号、原日期、原车道、来源、内容与判据；进来后的状态是 `待做`。原行里的后续备注一并保留。
## C-1204-214

- 原日期：2026-12-06
- 原状态：`blocked`
- 原车道：`runtime`
- 现状态：`待做`

**来源**

`D-1206-30` ②（12-06 08:45）

**内容与判据**

**`std::cxx::inline` 产出的图违反"分支臂不变量"**：`attempt.library.inline_opt.{jit,nvm,prl}` 三条同一句 `Pass 'std::cxx::inline' failed with an internal error: Runtime graph 'main' breaks the branch-arm invariant: OPER 334 (:op/idx_take) runs in the body (region 0) and reads GATE 341, which lies in the body of EACH 337`。**已核不是 140 引入**：`test/plans/feat/consistency/attempt.plan.toml` 那条 entry 在 `93e06f31d5`（139 的 tip）与今天**逐字相同**，而 139 的 record 明写 `backends.read = "fvm"`、**3666 份别的后端副本未读** ⇒ 这三份**在 139 从未被读过**，是**久已存在的缺陷首次被读到**（139 只红 `.fvm`）。**判据（决策者给）**：inline 之后**提交检查通过**、**三后端同答**。**归属：`core-brch-regions`（决策者那边的区域归属线）**，不由 release 车道改。

**原备注**

`core-brch-regions`（决策者线）
