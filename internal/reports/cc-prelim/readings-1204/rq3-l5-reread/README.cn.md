# `RQ3-L5` · 残余图链上 `std::opt` 的节点数（论文写 18 → 13）：在撤 A4 的尖上重读

**一句话**：`n5-inproc.cml` 在尖 `f5e634f4f60c`（本支尖 `e3055fce9df5`）上跑出 **`sizes: 18 -> 13`**，与论文的 18 → 13 **逐字相同**；`std::macro` 之后残余图非空、`std::opt` 确实把它改小。同一读数**在 A4 落地的尖上也量过，也是 18 → 13**，所以 A4 的进退没有动这条链。

## 0. 身份

| 项 | 值 |
|---|---|
| 树/分支 | `D:\Projects\Camel-wt\cond-262`，`lane/d1204-208-numeric-readings` |
| 尖 | `e3055fce9df5`，**基 = `f5e634f4f60c`（A4 撤回那一笔）**；本支在它之上只有读数页，无源码差异 |
| 构建机/装 | `tangshan88`，`out/latest`；sha256 前 16 **`9d18fda7d3e2`**；`build-info.json`：**`config: Release`**、`builtAt 2026-12-04T07:59:35.608Z`（= `15:59:35+08:00`）、`revision e3055fce9df5…`；`camel --version` → `Camel v0.2.50 (Build ebe66916b529_archive/bare_integration_20261128_8303_ge3055fce9d)` |
| 构建 | `-Plan test/plans/smoke/core.plan.toml -Tier fast -Build release -Jobs 2` → `total: 3, pass: 3, fail: 0` |
| 量具 | 旧页自己的 `n5-inproc.cml`（程序内：`len(nodes(afterMacro))` 与 `len(nodes(afterOpt))`）+ `n5-cli.cml` 的 `std::stats`。**没有改了具**，原样重跑 |

## 1. 读数（`l5-capture.txt` 原文）

```
$ camel internal/reports/cc-prelim/n5-inproc.cml std::fvm
macro effect once
residual nonempty: true
opt changed it: true
sizes: 18 -> 13
macro effect once
effect once
value: 99
99
EXIT=0
```

- **`sizes: 18 -> 13`**：`std::macro` 之后残余图 **18** 个节点，`std::opt` 之后 **13** 个。**与论文那一对数字完全相同。**
- `residual nonempty: true`（残余图非空）、`opt changed it: true`（确实变小）。
- `value: 99`、`macro effect once` / `effect once`：宏那步的效应一次、其余效应一次，程序值仍是 99（旧页六条验收里 ①②③④⑤ 的同一组读数在这里都仍是这条形状）。

## 2. 命令行侧：整程序计数（`std::stats`）

```
$ camel internal/reports/cc-prelim/n5-cli.cml std::stats std::nop
GRAPH_STATS {"graphs":4,"nodes":30,"edges":25,"opers":11,"direct_calls":2,"indirect_calls":1,…,"bytes":1140,"graph_names":["__root__","main","bump","work"],"macro":[false,false,true,false]}
$ camel internal/reports/cc-prelim/n5-cli.cml std::macro std::stats std::nop
GRAPH_STATS {"graphs":3,"nodes":24,"edges":20,"opers":9,"direct_calls":1,"indirect_calls":1,…,"bytes":912,"graph_names":["__root__","main","work"],"macro":[false,false,false]}
$ camel internal/reports/cc-prelim/n5-cli.cml std::macro std::opt std::stats std::nop
GRAPH_STATS {"graphs":1,"nodes":6,"edges":4,"opers":2,"direct_calls":0,"indirect_calls":0,…,"bytes":216,"graph_names":["__root__"],"macro":[false]}
```

- 每一步都做了实事：`bump` 那张图在宏那一步消失（`graph_names` 里 `bump` 没了、`direct_calls 2 → 1`），`std::opt` 之后只剩 `__root__`（`graphs 4 → 3 → 1`、`bytes 1140 → 912 → 216`）。
- **与旧页的整程序计数不同**：旧页写基准 `nodes30 edges30 direct_calls2`、宏之后 `edges28 direct_calls1`、宏+opt 之后 `direct_calls0 opers12`；本尖是 `edges 25 / 20`、`opers 2`。**残余图那一对（18 → 13）没变，变的是整程序层的建图计数**——旧页的数是更早的批/树上量的。本页只把新数写下，**不解释这个差别**（要解释得逐图 diff，本页不做）。

## 3. A4 的进退没有动这条链

| 尖 | 装 sha 前 16 | `sizes:` |
|---|---|---|
| `9c2d5f35a7`（A4 在） | `3055838cbbb6` | `18 -> 13` |
| `f5e634f4f60c`（A4 撤） | `9d18fda7d3e2` | `18 -> 13` |

同一条命令、同一支程序，两枚装上**同一个数**。所以：**撤 A4 不需要为 L5 重取**，而这条链可以作为"撤 A4 没动残余图"的一个旁证（与 `RQ3-O3` 里 33 格全部恢复是同一件事的两面）。

## 4. 这条读数能支撑什么、不能支撑什么

- **能**：论文那句"残余图上 `std::opt` 把 18 个节点变成 13 个"，在本尖上**逐字复现**；而且不只是"变小"，`18` 与 `13` 两个数都对得上。
- **不能**：不主张 `std::opt` 的收益、不主张这条链比整图快或慢（没有计时、宿主非安静）；也不主张命令行侧的整程序计数可跨版本比较（§2 已说明它与旧页不同）。
- 旧页当时写"具体图尺寸只在候选二进制上量过（`18 -> 13`），计划只断言形状"——**本页把这两个数落字了**，这次是直接读程序内的 `sizes:` 行，不是探针。

## 5. 文件与复现

| 文件 | 内容 |
|---|---|
| `l5-capture.txt` | §1–§2 的全部命令与输出（含 provenance 头） |
| `rq3-l5-reread.meta.json` | 身份、命令、读数、限制 |

```
# 构建机，树根为 cwd，装 out/latest
camel internal/reports/cc-prelim/n5-inproc.cml std::fvm
camel internal/reports/cc-prelim/n5-cli.cml std::macro std::opt std::stats std::nop
```

## 6. 限制

1. 只跑一次、不重复取证；宿主非安静，**不计时**。
2. `18 -> 13` 是**程序内**读数（`len(nodes(…))`），不是 `std::stats` 的 `nodes` 字段（后者数整程序，见 §2）。
3. 命令行侧整程序计数与旧页不同（§2），本页不解释、也不拿它做跨版本比较。
4. 残余图的"节点"包含哪些角色（哪些是 `:op/*`、哪些是 `DATA`）本页没分——要分得看 `std::gir`，那在 SUP-1 那一页。