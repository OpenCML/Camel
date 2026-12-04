# 图 4（提交被拒）最小版：三支用例的原文，四件判据逐条对

**一句话**：尖 `b3dfabff9e`（含 A4 revert `f5e634f4f6`）的工作站自建装 `Camel v0.2.50 (Build e55d9aaa8dc2_promotion/130_1256_g0e89a0c5d4)`、`bin/camel.exe` sha256 前 16 **`4256e579f29b8503`**、`build configuration: Release`、`load` 20–30 %；三支用例各跑 `std::opt std::fvm` 一次，**全 `EXIT=0`**，原文如下（`test/cases/modules/graph_function/`）。

## ① `inline_lays_the_region_exit_gate_it_was_missing.cml`（A5 两笔）

```
result = 9.0
[call] 9.0
[untouched] 9.0
```

`EXIT=0`。**插入的写挂进了区域出口的 `GATE`**：三行都打出来了（A5 之前这支提交会成功、却一行都不打）。

## ② `inline_leaves_the_writes_unordered_and_the_commit_refuses.cml`（提交被拒 + A1）

```
[refused] GraphInvalid: 'graph::commit' committed a graph whose conflicting effects are not ordered: node 4 of graph 'square' (:io/println), in one region of graph 'square', has no order against node 10 of graph 'square' (:io/println), and at least one of the two writes (write console / write console): no data edge, no sync edge, no order edge and no region's GATE input makes one wait for the other, so the commit would publish two effects on one resource that the program leaves free to happen in either order
square 9.0
[untouched] 9.0
```

`EXIT=0`。两件事在同一次输出里：
- **提交被拒**：`GraphInvalid` + `no data edge, no sync edge, no order edge and no region's GATE input …`（判词就是这条，不是 `GraphCommitConflict`——全仓 0 处，不去改名对齐）；
- **A1（块的值是错误值、程序继续）**：`[refused]` 之后仍然打印 `square 9.0` 与 `[untouched] 9.0`，**拒绝没有终止程序**。

## ③ `inline_hands_the_body_the_value_at_the_node.cml`（A2 + 原函数图不变）

```
result = 9.0
[call] 9.0
square 9.0
[untouched] 9.0
```

`EXIT=0`。**体拿到的是该处的值**（`square 9.0` 与 `[untouched] 9.0` 并列）。

**原函数图不变（同一程序、`#gpu`/宏无关）**：

| 比法 | 宏之前 | 宏之后 | 相同？ |
|---|---|---|---|
| `std::jgir canonical=true std::nop` | 1632 行，sha `c7b5b6787d558680…` | 1632 行，sha `c7b5b6787d558680…` | **逐字节相同** |
| `std::stats std::nop` | `graphs=10 nodes=79 edges=75 opers=35 direct_calls=4 indirect_calls=3 closures=2 branches=3`、`macro` 全 `false` | 同一串 | **相同** |

## 与 A4 的关系

- 上述四件（A5 两笔、A1 错误值、A2 体取该处值、原图不变）**都不属 A4**；A4 那笔（`builder_resources.cpp` +2/−158、删两个用例）摘出后，**`graph_function` 计划回到 20 条**，这三支在其中仍是绿。
- **`GraphCommitConflict` 全仓 0 处** ⇒ 图 4 的判词按实际看到的那条写：**`GraphInvalid`**（这三支里没有出现 `PassEffectContainment`）。
- 装的身份见页首；窗口 `load` 20–30 %，本页**不取时间**，只贴原文。