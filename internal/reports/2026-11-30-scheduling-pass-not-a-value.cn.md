# 2026-11-30 第 5 步：调度遍只在流水线上用，靠的是导出面

**出处**：`internal/plans/2026-11-26-pass-as-function.cn.md` 第 5 条；决策者 `D-1130-146`（Camel 遍不进执行器分区）。
**读数**：原地取的探针（`let f = std::nvm; let g = f(subject) !! subject`，`cse_call.cml` 同形），
探针已删，未入库。

## 一、程序里写 `std::nvm` 今天是拒绝的（原文）

```
(nvm_value)/…/test/cases/probe/nvm_value/nvm_value.cml:11:13: [Error]: Reference 'std::nvm' is
declared as imported but is not exported by its module. Check that the module exports the name
'std::nvm' or remove the import declaration. (name=SemanticDiag::ImportNameNotExported, code=0x03000015)
```

拒绝码 `0x03000015` 与 `std::jgir` 当值用时**同一个**（`SemanticDiag::ImportNameNotExported`）。

## 二、为什么是这条码而不是 `SchedulingPassCalled`

`semantic SchedulingPassCalled 0x000113`（"The pass '{0}' is a step of the pipeline, not a function
a program calls."）由 `4599a61b8b` 加入，又被 **`741bf4b7f5` 删除**，理由写在该笔提交里：它读的是当时被
写错的第四参（同一位置上邻接重载给的是 `readsTags`，这一个给了 `scheduling`），于是把 `std::opt` 误判成
调度遍、把可以命名 `std::opt` 的程序拒掉；"程序能不能命名一个调度遍"是**流水线的问题**（设计原则 9.1），
不是对一个名字的检查。那一笔同时删掉了它的诊断行、样例与三条钉它的用例。

⇒ **今天挡住"程序里调调度遍"的不是那条诊断，而是导出面**：

- `src/stdlib/std.cml:262` `export func nvm::<F>(f: F) => F!`
- `src/stdlib/std.cml:279` `export func fvm::<F>(f: F) => F!`
- `src/stdlib/std.cml:186` `export func jit::<F>(f: F) => F!`

这三行（以及 `prl`、`run`）**没有 `#op` 值面**，同 `jgir`；有 `#op` 的遍（如 `std.cml:419-420` 的
`cse`）才是程序可命名的值。名字解析到模块导出这一层就断了，所以是 `ImportNameNotExported`。

## 三、流水线自己的那一面（已绿，不新做）

`test/plans/feat/compile/run_pass.plan.toml:11` 的 `run_is_a_pass`，其 C 段
（`test/cases/compile/run_pass/run_is_a_pass.py:88-97`）钉的是：`.opencmlrc` 的 `passes.run` 写了
**不是调度遍**的 `std::opt` ⇒ 拒绝、stdout 为空、stderr 含 `passes.run` 与 `std::opt`。
这是"调度遍只在流水线上用"今天唯一有代码支撑的那一面，保持绿即可。

## 四、结论与不变式

- 不变式：**调度遍（`nvm`/`fvm`/`jit`/`prl`/`run`/`nop`）没有值面**，凡在程序里当值用一律
  `ImportNameNotExported`（`0x03000015`）。
- **不要**把 `SchedulingPassCalled 0x000113` 装回来：它已被判为读错标志的产物。
- 若将来要让某条调度遍成为可命名的值，那是给它 `#op` 值面 + 一个运行期执行器的决定，属新功能。

## 五、这一条为什么是"一页"而不是"一个用例"

本轮尝试把它落成 `test/cases/modules/pass_as_value/scheduling_pass_is_not_a_value.py`
（`tool = "python"`，写临时 `.cml` 再调编译器），计划运行器给的结果是
`[output] both empty: the run produced no explanation`（46 ms），即该 python 用例根本没被执行到。
没有在夜里追运行器的 python-tool 接线，故按"一页"交付；落成用例是一件小事，留给下一位：
`kind = "behavior"` + 一个能跑起来的 python 入口，或直接登记一个 `.cml` 用例并**同笔重录 AST 记录**。