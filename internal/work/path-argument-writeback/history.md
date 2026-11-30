# path-argument-writeback

## 2026-11-30T17:00+08:00 立项（`lane-stdlib-reds` 修 `var-record-field-arg` 时实测撞出来的第二层缺陷）

修好"字面量记录的字段能不能传给 `var` 形参"（`var-record-field-arg`）之后，三条字段用例实跑，② 不符：

```
=== field_distinct_roots.cml（var p = { a: 1 }; var q = { a: 2 }; combine(p.a, q.a)）===
14          ← 返回值对：14 = 2 + 12，说明两个值都进去了
p.a=1       ← 应 2
q.a=2       ← 应 12
```

`combine` 体内是 `x = x + 1; y = y + 10; return x + y` ⇒ `var` 形参的"传回新值"没有回到调用方的**路径**上。原则 `docs/design-principles.cn.md:198` 明写「实参必须是 `var` 名字，**或以它开头的路径**（`f(a[i])` 写回 `a[i]`）」⇒ **路径实参的写回没有实现**（目前只对整变量实现）。

**与相邻两件的分工**：
- `var-record-field-arg`（已修）解决"`p.a` **能不能传**"——判定复用之后能传了；
- 本项解决"传了之后**写得回去吗**"——现在写不回去；
- `var-arg-same-root`（在 `lane/exit-path-crash`）解决"同根两次应报错"。

**为什么 ② 的用例暂不入计划**：按当前事实录 `14 / p.a=1 / q.a=2`，等于**用测试把缺陷固化成规范**（原则优先于读数，`AGENTS.md`）。② 留作本项的验收用例，修好后与 `14 / p.a=2 / q.a=12` 一起进 `feat/compile/array_alias`。

**待办**：只读定位"路径实参的写回"这条链（`__assn__`/`__set_field__` 一类在实参绑定处是否有对应生成），先给判定点与改法，再决定派谁做（`src/compile` 的语义面）。
