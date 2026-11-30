# var-record-field-arg

## 2026-11-30T16:37+08:00 立项（`lane-stdlib-reds` 实测撞出来的）

`lane-stdlib-reds` 按 `D-1130-266` 去实测字段路径 `f(p.a, p.b)`（`var p = { a: 1, b: 2 }`），两种形状都在**更早**的检查上被拦：

```
=== fieldref: var p = { a: 1, b: 2 }; combine(p.a, p.b) ===
error[SemanticDiag::ImmutablePassedToVarParam]: 'p' is immutable and cannot be passed to a var parameter of 'combine'.
=== fieldok: var p = { a: 1 }; var q = { a: 2 }; combine(p.a, q.a) ===
error[SemanticDiag::ImmutablePassedToVarParam]: 'p' is immutable and cannot be passed to a var parameter of 'combine'.
```

**这是缺陷，不是"不可达"**：`docs/design-principles.cn.md:198` 明写"实参必须是 `var` 名字，**或以它开头的路径**（`f(a[i])` 写回 `a[i]`）"——`p.a` 以 `var p` 开头，本来就是合法可写实参。而同一个 `p` 的 `p.x = 9` 赋值**能过**（`test/cases/linear/byref/field_assigned.cml` 就是这条），⇒ 赋值侧的"根是否可变"判定与实参侧的判定**不一致**（第二份真相）。

**现状**：`VarArgumentSameRoot` 的字段路径实测**挂起**，等本项修好后由 `var-arg-same-root` 接着做；本项先只读定位（谁判 immutable、为什么不看路径根），不给改法也不动别的枝。

**口径**：与原则冲突以原则为准（`AGENTS.md`）；不为了让用例变绿改语义。

## 2026-11-30T17:07+08:00 并入 `path-argument-writeback`（决策者 `D-1130-278`）

本项与 `path-argument-writeback` 是**同一机制**：实参侧另写了一份"根是不是 var"的判定（`immutableNameOf`，`builder_with.cpp:49` L57-63）且写错，同时"写回"没有接到路径赋值上。决策者裁定合成一件，由他那边子代理在 `dm/path-writeback` 上做（不占分支闸），负责方记为 decision-maker。本项不再单独派工；字段用例（`combine(p.a,p.b)` 应报同根、`combine(p.a,q.a)` 应干净并写回 `p.a=2 / q.a=12`、`combine(p.a,p.a)` 应报）随它一起录。

## 2026-11-30T19:40+08:00 决策者：已修好

并入 `path-argument-writeback`：实参侧判定改成与路径赋值同一份根判定，随 06b816a026 合入。协调者在宿主上重测 `take(p.a)` 通过，`let` 侧仍拒。
