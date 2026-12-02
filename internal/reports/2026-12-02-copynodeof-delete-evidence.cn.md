# `copyNodeOf` 按甲删去：证据与风险（停手待裁定）

尖 `b0fe320ec26e`。枝 `lane/ssa-residue-check`（零改动，`status` 0 行）。

## 1. 现状：`copyNodeOf` 仍在尖上
`git grep -n 'copyNodeOf' -- src` 共 6 处：

| 位置 | 角色 |
|---|---|
| `src/compile/src/gir/builder.h:4359` | 声明 |
| `src/compile/src/gir/builder_control.cpp:269` | 定义（造 `:op/copy` 算子节点，`linkNodes(LinkType::Norm, value, node)`） |
| `src/compile/src/gir/builder_expr.cpp:116` | 调用点（类型化表达式） |
| `src/compile/src/gir/builder_expr.cpp:373` | 调用点（数据读） |
| `src/compile/src/gir/builder_expr.cpp:1691` | 调用点（转换） |
| `src/compile/src/gir/builder_literal.cpp:765` | 调用点（字面量） |

引入提交 `2a6c269a19`（"refactor(gir): build a copy as a call of `:op/copy`"）、`685d798316`（"a construction is a call in the compiler too"），**均已在尖**。⇒ **"按甲删去"这一项没有做。**

## 2. 判据读数（尖 `b0fe320ec26e`，构建机，`feat/compile/var`，fast，`-Jobs 4`）
```
[SUMMARY] total: 43, pass: 37, fail: 0, skip: 6, back end not selected: 6 (jit,nvm,prl)
```
分母行：43 例里通过 37、失败 0、跳过 6（跳过全是后端 jit/nvm/prl 未选）⇒ **判据面没有红**。

## 3. 为什么是"要设计判断"而不是"改动小"（丙）
- `copyNodeOf` 造的 `:op/copy` 正是**分支携带**的载体：`internal/reports/2026-11-28-progen-findings/README.md:107` —— "That is the shape `builder_control.cpp:268` (`copyNodeOf`) makes the copy for; **the copy keeps the region of the arm it was made in**, and the block that continues after the `if` reads it from the other side of the JOIN."
- 同一份报告 `:159` 定位了**已知未修缺陷**："the introducing step is not where the copy is made … it is where **the arm's value gate is built with the arm-0 copy as its value operand**"（`addArm` → `readArmCellValue`，`builder_control.cpp:2212`/`:862`）。
- ⇒ 删 `copyNodeOf` 与"分支携带收尾"**改的是同一段区域/闸门语义**，且串联着 `GATE 16` 那个未修缺陷。**先删它会把这个缺陷的定位点掀掉**，故需裁定：是"先收尾分支携带、再删"，还是"删与收尾同一笔"。

## 4. 分支携带收尾的现状（同一套办法核出来的）
- 11 例全绿：`var.branch_carry_taken_arm_writes`、`…_untaken_arm_keeps_the_value_from_before`、`…_both_arms_then/else`、`…_value_written_before_the_branch`、`…_is_a_value_not_a_cell`、`var.arm_shadow_is_a_value_not_a_cell`、`var.arm_declares_the_name_again_…`（上一轮当尖 `bef07a5268` 的逐名读数，本尖 `[SUMMARY]` 同）。
- 但 **`lane/ssa-arm-bindings` @ `296481a481`（"ssa: an arm's binding is its own"，+69 行：`builder_control.cpp` 13、`ssa_env.cpp` 38、`ssa_env.h` 18）不在尖上**（`git merge-base --is-ancestor` = False）。

## 5. 顺带：`var` 写回的旧路径残留
`git grep -n 'alias' -- src/compile/src/gir/builder_call.cpp src/compile/src/gir/builder_calls.cpp` 只有一条注释：
`builder_call.cpp:2409` "// imported name and an alias reach the same one, and a step of 0 is the same fault" —— **与"可变实参别名特化"无关，没有旧路径残留**。

## 6. 待裁定
1. `copyNodeOf` 的"甲删去"与"分支携带收尾"是否同一笔做（现有证据显示两者改同一段语义）；
2. `lane/ssa-arm-bindings` 那 69 行是否并入尖（判据已绿，但它是这条线唯一不在尖的实现）。