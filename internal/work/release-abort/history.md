# release-abort

## 2026-12-01 立项（冻结前只立账面，冻结后做）

**读数（`D:\Temp\task658-baseline.log`，tip `8195ade7b2`，`-Tier all -Backends all -Jobs 6`）**：`modules.autodiff/grad_captured_var_written.macro.opt` → `SIGABRT (rc=134)`，`meta.json signal=SIGABRT`；判词原文 `Camel Invariant Violation: Location ../src/stdlib/state/module.cpp(106), function boxOf(ArgsView &, size_t)`。

**为什么单独立项**：它不是"Debug 断言被编掉、Release 静默继续"那一类（那种是**静默**），也不是"OOM 报错之后崩"（`capacity.fold_clone_limit` 那种）——它是 **Release 里真的 abort**，第三种形态。它**在旧基线里**（不是今天新增），但形状值得单列，冻结夜读数里要单列一行。

**不做的事**：冻结前不派修（不占格子）；不许把它当成"Debug 专项"的一部分——它是 Release 层的不变量违约。

## 2026-12-01 决策者 `D-1201-082 ②`：立项同意，冻结后做；**并写明这层关系**

**它不是一个孤立的 Release abort：它是"闭包读盒修复"带出来的那一条**——用例 `modules.autodiff/grad_captured_var_written`，即求导用例里"捕获的 `var` 被写"那个形状。事项里必须写清这层关系：读盒（reading box）修好之后，这条路径才走到 `state/module.cpp(106)` 的 `boxOf(ArgsView &, size_t)` 并违约。
⇒ 冻结后开工时，先读读盒修复那一笔，再判 `boxOf` 的前提是被调用方给错 `ArgsView`，还是 `boxOf` 自己的形状检查漏了。

### 2026-12-01 `boxOf`：一个缺陷 + 一处设计张力（未修，三次读数定论）

三棵树、同一计划选择（`-Tier all -Backends all -Jobs 4`）：

| 树 | 目标 `grad_captured_var_written.macro.opt` | `closure_capture_gives_its_box_back`（四后端） | `ref_handle_capture.runs` | 基线外红名数 |
|---|---|---|---|---|
| 基线 `842fd26fc2` | `[FAIL]` SIGABRT（**本来就在 `red-baseline.tsv`**，根因已 bisect 到 `b59dcd8fea`） | 全绿 | PASS | 0 |
| 宽版 `6322cdc9d1` | `[PASS]` 136.01 ms | 四红 `released=0 live=1 disposed=1` | FAIL `released=0 live=2 disposed=2` | 17 |
| 窄版 `65c220c651` | `[FAIL]` SIGABRT | 四红，签名与宽版**逐字相同** | FAIL，逐字相同 | 6 |

**结论**：**缺陷**——`std::macro std::opt` 下模块级 `state::ref` 的句柄在初始化图尾调用处被给回自有引用，第二次求导读到已释放的盒（`state/module.cpp(106)` `!handle->disposed()`）⇒ Release abort。**`.macro` 的绿是"错在最后"的绿**：`PLAN_LAST_USE __root__ at 2 value 1 last-use 6`、`PLAN_REF_ENTRIES … at 6 give …`——pos 6 是唯一摆放 give 的位置，也是两个句柄的最后使用点，其后无读者。

**设计张力**：`keptByProgram` 需要"引用沿尾调用离开图"这条边（第 2 条：kept 的 `Call` 取其入参即 kept）让静态持有的句柄活到程序结束；同一条边让**闭包捕获的盒**活到程序结束，而 `para/core` 要求它在运行中归零释放。窄版是那次"再收窄一点"的实测：第 3 条边收窄 ⇒ 闭包族照样四红（与第 3 条边无关）、目标又炸 ⇒ **两族的要求落在同一条边上、方向相反**。⇒ 需要设计决定（方向：把"模块静态区持有"做成计划里的**显式所有权**，不从 tail 链反推）。

树：`lane/release-abort-boxof` `@ 842fd26fc2`，零改动；两次尝试只留 tag（`lane-impl-wide`/`lane-impl-narrow`）与补丁。

## 2026-12-16 17:02 协调者：安排

从 `internal/backlog.md` 挪入 1 张：`C-1204-106`（`Ref` 作 `var` 形参传递后再读，触发 `state/module.cpp(106)` `boxOf` 的 `!handle->disposed()`）。原状态记已并入 `resource-param-identity`，该事项不在树中；按同一断言归本事项。见 `worklist-from-backlog.md`。
