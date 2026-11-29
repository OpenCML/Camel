# 第 8 条 `skip=state`：`floatgate.f32_loop_state_cotangent_port.nvm`（在另一个 plan 里）

**类型**：`skip=state` 家族（缺功能面）的第 8 条。**状态**：只读，未改 `src/`、未改 plan。

## ① stderr 原文与 plan 行

- plan：**`test/plans/feat/transforms/floatgate.plan.toml:46`** 起，`name = "floatgate.f32_loop_state_cotangent_port"`；
  `kind = "behavior"`、`args = ["--trace", "transforms", "${case}", "${backend}"]`、`backends = ["nvm"]`、
  **`expect_exit = 0`**、`expect_stdout_contains = ["loop f32 value=27.0", "loop f32 transpose d=27.0"]`、
  `expect_stderr_contains = ["type=(f32) => (f32,)"]`、`case = "…/cases/transforms/transpose/floatgate_f32_loop.cml"`。
- 实测（stderr-25 里这条的 `diagnostics` 原文）：

```
"path": "TRANSPOSE function=f skip=state(floatgate_f32_loop)/…/test/cases/transforms/transpose/floatgate_f32_loop.cml",
"line": 28, "column": 16, "name": "RuntimeDiag::RuntimeError", "code": "0x04000000"
```

- 判据器 `failures`：`expected exit 0, got exit 1`、`stdout does not contain 'loop f32 value=27.0'`、
  `stdout does not contain 'loop f32 transpose d=27.0'`、`stderr does not contain 'type=(f32) => (f32,)'`。

## ② 与那 7 条逐字段对照

| 字段 | 第 8 条（本 plan） | 那 7 条（`feat/compile/transforms.plan.toml`） |
|---|---|---|
| plan | `feat/transforms/floatgate.plan.toml:46` | `feat/compile/transforms.plan.toml`（`transpose_loop_escape.*` 6 条 + `transpose_runs_a_loop_rounds_backwards`） |
| 记录形态 | `TRANSPOSE function=f skip=state(<graph>)`（**转置**一侧拒绝） | `READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}`（**jvp** 一侧拒绝，原因是 `cause=loop`） |
| `function` 名 | `f`（graph 名 `floatgate_f32_loop`） | `int_escape`（已取到的一条） |
| `node` / `state` 数 | 诊断带 `line 28 / column 16`；**`node=` 与 `state=` 数未取到**（stderr-25 只给了 `path` 与位置） | 同样**未逐条取到** |
| plan 期望 | `expect_exit = 0`（**期望成功**）+ 三处 `contains` | 同族，期望转置给出答案 |
| `known_fail=` 写法 | **两个 plan 里都没有任何 `known_fail`**（`git grep known_fail` 在两个 plan 上 0 命中） | 同左 |
| 两个词 | **`skip=state`** | **`cause=loop`** |

## ③ 结论：**同一缺口家族，但红得"更硬"**

- **同一缺口**：都落在"loop 携带的状态在转置里没有落点"这一族（`skip=state` 与 `cause=loop` 是**两个词**，
  前者是转置的读法、后者是 jvp 的读法，已在前一页写明）。
- **但它红得"更硬"**：这一条是 `kind = "behavior"`、**`expect_exit = 0`** ——它期望的是**成功**，
  所以拿到的是"期望成功却 exit 1"，比那 7 条"期望给了但没给"更直接；**而且没有任何 `known_fail` 标记**，
  它现在是**纯粹的红**，不是被登记的已知缺口。

## ④ 为什么它单独留在一个 plan 里

**因为它测的不是转置覆盖面，是 f32 的闸门**：`args = ["--trace", "transforms", …]`、
断言 `stderr contains 'type=(f32) => (f32,)'`（f32 的转置类型），只是**恰好用了一个"loop 携带 f32 状态"的程序**当载体。
没人"把它排在外面"——它被挡住是因为那个载体撞上了同一缺口。**没有任何 `known_fail` 把它登记为已知。**

**建议（不替决策者裁）**：**不必并进那 7 条**（它测的是 f32 闸门，并进去会让那一族失去"这是 f32 用例"的信息）；
建议**在同一缺口名下加一条交叉引用**，并在缺口修好时一并复测这一条。