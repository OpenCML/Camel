# 缺陷：`foreach` 的元素函数体没进图，`UnusedPureResult` 也无处可挂（`new_values.dropped_foreach_lambda`）

**类型**：真缺陷。**状态**：只读定位 + 只读探针，未改 `src/`、未改 plan。

## 用例与跑法

- plan：`test/plans/feat/consistency/new_values.plan.toml:279-289`
  - `kind = "negative"`、`args = ["${case}"]`、**`expect_exit = 1`**、
    `expect_diagnostic_name = "SemanticDiag::UnusedPureResult"`、`expect_diagnostic_line = 10`、
    `expect_diagnostic_column = 9`、`expect_output_contains = ["dropped_foreach_lambda.cml:12:33"]`
- 用例 `test/cases/consistency/new_values/dropped_foreach_lambda.cml`：

```camel
func main() sync {
    var out: int[] = []
    (0 .. 3)->foreach<func (i: int) sync { out->append<i> }>   // :9-11  期望在 :10:9 报 UnusedPureResult
    (0 .. 3)->foreach<func (i: int) { out->append<i> }>        // :12-14 期望在 :12:33 再报一次
    println(out)                                              // :15
}
```

## 期望 / 实得

- **期望**：`exit 1` + `SemanticDiag::UnusedPureResult`（`10:9`），输出含 `dropped_foreach_lambda.cml:12:33`。
- **实得**（整层读数）：**`exit 0`**，输出 **`[]`**。

## 只读探针（已删，未进树）

| 程序 | 跑法 | 输出 |
|---|---|---|
| 原文 | `std::nvm` | `[]`（3 字符） |
| 同程序，把 `foreach` 的结果**绑到 `let r =`** 后再 `println(out)` / `println(r)` | `std::nvm` | **空**（0 字符，`exit 0`） |

**第一行是判据**：`out` 打印 `[]` ⇒ **两次 `foreach` 的元素函数一次都没执行**，`out->append<i>` 没有发生。
第二行**只记录不下判**：绑定结果后连 `println` 都没有输出，含义待确认（可能是更大范围的丢弃），**不据此改判**。

## 判类

**主要不是"诊断没挂上"，而是"元素函数体没进图"** —— 正是你给的第三个选项的近亲：**不是把 lambda 体算成空，而是元素函数的体没有成为 `foreach` 的 body**；
诊断挂不上是**它的后果**（body 空 ⇒ 没有"被丢掉的纯结果"可报），不是独立原因。

**为什么不是另两个**：
- **"诊断没挂上（`UnusedPureResult` 存在但此处不触发）"**：该诊断在别处有效（同 plan 的 `new_values.dropped_if_arm` 一族钉的是同一个名字），
  而这里 body 空 ⇒ 报不出；**症状相同、原因在上一层**。
- **"`Each` 的 body 结果被认为有人用"**：若被认为有用的，append 的那次写入仍应发生，`out` 不会是 `[]`；读数否掉它。

## 落点（`file:line`）

- 诊断的产生处（**挂不上的那一环**）：`src/compile/src/gir/builder_diagnostics.cpp:2311`
  `void Builder::rejectUnusedPureResult(const GCT::node_ptr_t &stmt, node_handle_t node)`；
  调用点 `:2296`（`rejectUnusedPureResult(it->second.first, it->second.second);`）与
  `src/compile/src/gir/builder.cpp:2126`；声明与规则说明 `src/compile/src/gir/builder.h:4113-4116`、`:4157`。
- **元素函数体的构建处**是下一层要查的地方（`Each` 的 body 该由谁建）：本页未定位到唯一一行，
  **不写猜的 `file:line`** —— 这一条要另派一次只读取证。

## 边界

不改 `src/`、不改 plan；修哪层归决策者。页里"元素函数的体没有成为 `foreach` 的 body"是**判类**，
它的精确落点仍是下一步取证。