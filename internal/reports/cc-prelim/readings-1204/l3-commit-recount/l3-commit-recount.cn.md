# L3 的提交次数：重数（两程序 × 两流水线）

L3 的“提交数”是**遍层提交了几次**：每一次提交，profile 装打一行
`[commit-check-count] tier=tiered committed_graphs=N before_graphs=M encoded=E asked=E`。
**提交次数就是这类行的个数**，不是 `committed_graphs` 的和——后者是“这一批提交里有多少张图”，
两个量不同纲，混起来会把 7 报成 390。这一页按前一种口径重数，并给出每一步的原文。

## 1. 读在哪、怎么读

装：`fc-fetch/out/profile-f555a`（RelWithDebInfo，rev `f555af72e1`，`dirty=false`），
`bin/camel` sha256 `004913a23676467bf449ee932f078dc609a40ad26a2d16d77ee1da5ad3c0e6d3`。
这行只在 profile 装上编译进去，Release 装上没有。

命令（每条流水线一次）：

```
camel --devices cpu <program> <pipeline passes> std::profile commit_check_counts=true std::fvm
```

末位必须是 `std::fvm`——**程序要真的跑**。用 `std::nop` 替掉执行会把运行期的提交整段省掉：
`training-chain-n4.cml` 从 **7 次掉到 1 次**，小链不变（2 次，本来就只在编译期提交）。
所以“只数编译期提交”不是这个计数对象。

窗口 `11:51:43`–`11:52:06`，`load` 30–54（期间工作站上有本地编译在跑）。**提交次数是整数、与负荷无关**，
这一行只作记录：同机重跑同一条命令，数一样。

## 2. 四行主表

| 程序 | 流水线 | **提交次数** | `committed_graphs` 逐次 | Σ 图 | `asked` Σ | `rc` |
|---|---|---|---|---|---|---|
| `training-residual-chain.cml`（论文清单写法，小链） | `std::macro` | **2** | 207+183 | 390 | 14 | 0 |
| 同上 | `std::macro std::opt` | **14** | 207+183+15+10+10+10+10+5+5+5+5+5+3+3 | 476 | 43 | 0 |
| `training-chain-n4.cml`（§5.3 程序） | `std::macro` | **7** | 206+178+2+1+1+1+1 | 390 | 6 | 0 |
| 同上 | `std::macro std::opt` | **14** | 206+178+12+8+5+5+5+4+4+4+1+1+1+1 | 435 | 19 | 0 |

两份程序的 sha256：小链 `12b96efd00e3c7daf5617965564cbaae7f650b0422e24bf329a173a5a86c9408`、
§5.3 程序 `18c337b9a35934b10197440ec876a04d57c2ac3a0e7f2cf52520941dab83074c`，都在 `benchmarks/cc/paper-data/`。
四行 `rc` 都是 0：没有一次提交被判失败。

**读法**：小链只在编译期提交（`std::macro` 两次、`std::opt` 之后十四个遍各提交一次），所以
`std::opt` 把小链的提交次数从 2 抬到 14；§5.3 程序多一个 ONNX 尾，运行期还要提交六次（`178` 那次与五个 `1`），所以是 7 与 14。
**小链的 2 与 §5.3 程序的 7 不能互换引用**：差的那六次是运行期提交，不是宏展开。

## 3. 旁证一：旧的 6 / 7 / 14 / 8 同口径可复现

旧的一页（`readings-1204/rq3-l3-commits/`）在 §5.3 程序上与四条遍序列上记的是 **6 / 7 / 14 / 8**。
这一页把同四条遍序列按同一口径重跑，逐条对上：

| # | 遍序列 | 旧页 | 本次重数 | `committed_graphs` 逐次（本次） |
|---|---|---|---|---|
| P1 | `std::fvm` | 6 | **6** | 206+2+1+1+1+1 |
| P2 | `std::macro std::fvm` | 7 | **7** | 206+178+2+1+1+1+1 |
| P3 | `std::macro std::opt std::fvm` | 14 | **14** | 206+178+12+8+5+5+5+4+4+4+1+1+1+1 |
| P4 | `std::macro jit::compile tiles::compile std::fvm` | 8 | **8** | 206+180+14+2+1+1+1+1 |

逐次序列也一致（P4 的 180 对 178 是多两张图，旧页记过同一现象）。所以那组旧数**不是**分步形态带来的
偏差，换装重跑就能复现——旧页的那四行可以继续引用，不必改。

## 4. 旁证二：图计数与提交次数方向相反

另一页（`readings-1204/rq3-l3-counts/`）在同一份小链上记的 `GRAPH_STATS` 是
`std::macro` **15 图 / 359 节点**、`std::macro std::opt` **3 图 / 139 节点**；本页的提交次数是 **2 → 14**。

两列方向相反，因为它们量的不是同一件事：`std::opt` 把被调函数体内联、合并，**图变小**，而它自己
是十几个遍串起来的，**每一遍都提交一次**。所以：

- “`std::opt` 处理了 `with_grad` 运行时看不到的那张图”这一句，数量形态用 `GRAPH_STATS` 那一列说；
- 代价一侧用本页的提交次数说；
- **两列不能互相换算**，也不能拿一列替另一列。

## 5. 限制

- 每行一次读数。计数是整数、与负荷无关，一次足够；但**批次的行数与行序是该装该命令的实现细节**，
  换装要重读，不跨装引用。
- 这一页没有时间读数，也不该有：profile 装会打自己的耗时表，本页一行都没读。
- `committed_graphs` / `before_graphs` 的差是该批提交里被合并或新建的图数；`asked` 是该批被询问的
  检查条数（默认分档 `tiered` 只问重新编码的图），两者都不进“提交次数”这一列。

## 6. 复现

```bash
export CAMEL_HOME=<the profile install>
P=benchmarks/cc/paper-data/training-residual-chain.cml
for pl in "std::macro" "std::macro std::opt"; do
  camel --devices cpu $P $pl std::profile commit_check_counts=true std::fvm | grep '\[commit-check-count\]'
done
# 旁证：把 $P 换成 training-chain-n4.cml；P1/P4 见第 3 节的遍序列
```