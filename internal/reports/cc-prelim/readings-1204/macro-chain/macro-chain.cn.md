# 宏链对照：静态图里 174 个算子里没有一个转置，运行期转置 0 次，每步 0.164 ms

**`prelim-not-quiet`**：工作站，Release 装 `fc-fetch/out/latest`（`bin/camel` sha256 前 16 `8df31f87b8d2325e…`，
rev `f555af72e1`，`dirty=false`）；提交次数那一节用 profile 装（`out/profile-f555a`，同一 rev，`dirty=false`），
**只取计数不取时间**。

**这一段用的是 fig8 的四段程序**：`benchmarks/rq2/four_stage.cml`，**8749 B**，
sha256 `8beb8dcc3af823504217e8d52cd9227d1e13b2c2dbcce2e0c62ecce0c720078a`
（表 1/表 2 那支 C0）——**不是** `§5.3` 清单写法（`let step = loss->opt::cse->with_grad`）那一支；
那一支要等它到枝后单独读，两处不混。

跑的是 `train` 段：`CAMEL_RQ2_STAGE=train`、`CAMEL_RQ2_STEPS=200`、`CAMEL_RQ2_CALLS=1`，
输入是 `scalar` 段已经写好的 `x_std.npy`（同一个输出目录）。

## 1. 静态图里有什么

### 1.1 规模（`std::stats` 的 `GRAPH_STATS` 原样）

| 档 | `graphs` | `nodes` | `edges` | `opers` | `direct_calls` | `closures` | `branches` | `eaches` | `bytes` |
|---|---|---|---|---|---|---|---|---|---|
| **C0**（`std::macro std::fvm`，`--devices cpu`） | 20 | 376 | 443 | **174** | 25 | 2 | 13 | 0 | 15436 |
| **宏链**（`std::macro jit::compile tiles::compile std::fvm`，`--devices 0`） | **21** | **386** | **451** | **179** | 25 | 2 | 13 | 0 | 15828 |

宏链只多 **1 张图 / 10 个节点 / 5 个算子**（+1.3 %）。`graph_names` 两侧同前缀：
`__root__`、`main`、`data_dir`、`out_dir`、`section_read`、`section_scalar`、`section_train`、`section_eval`、
`all`、`net_from`、`steps`、`cross_entropy`、`train_loop` …；宏链多出来的图名以 `section_train/tiles.r…` 开头。

### 1.2 节点分类（`std::jgir` 的逐节点普查）

| 档 | DATA | CALL | FUNC | OPER | BRCH | GATE | PORT | BIND | 合计 |
|---|---|---|---|---|---|---|---|---|---|
| C0 | 99 | 4 | 25 | 174 | 13 | 10 | 49 | 2 | 376 |
| 宏链 | 102 | 4 | 25 | 179 | 13 | 10 | 51 | 2 | 386 |

宏链新增的 `tiles` 类节点只有三个：**`tiles:retain_block` ×2、`tiles:exec_block` ×1、`tiles:download_block` ×1**。

### 1.3 **静态图里没有一个转置**

两张图的算子名单（按出现次数取前几）：`:op/add_s` ×19、`:op/access_key` ×14、`tensor:load_npy_f32` ×11、
`tensor:numel` ×10、`:io/println` ×10、`:str/format` ×9 ……**没有任何 `transpose`/转置族节点**。
转置不在这张静态图里；它在运行期才出现——见第 2 节。

## 2. 运行期转置次数：**0 行，两流都是 0**

`--trace transforms` 在两个流上分开数（`stdout` 与 `stderr` 各自计），读的是 `TRANSPOSE` 行：

| 档 | `stdout` 行数 | `stdout` 里 `TRANSPOSE` | `stderr` 行数 | `stderr` 里 `TRANSPOSE` | 去重 `graph=` | 去重 `function=` |
|---|---|---|---|---|---|---|
| **C0** | 2 | **0** | 0 | **0** | 0 | 0 |
| **宏链** | 2 | **0** | 0 | **0** | 0 | 0 |

**这不是“没跑到”，是这条程序根本不转置**——同一条 `--trace transforms` 在同一枚装、同一个 `train` 段上，
换成 `vjp` 写法的那份（`D:\Temp\fig8-c2\four_stage_vjp_c0.cml`，8745 B，`f2207369…`）立刻印出：

| 对照（`vjp` 形，**不是本节的程序**） | 值 |
|---|---|
| `stdout` 行数 / 其中 `TRANSPOSE` | 2 / **0** |
| `stderr` 行数 / 其中 `TRANSPOSE` | 6002 / **800** |
| 去重 `graph=` | **400** |
| 去重 `function=` | **2**（`split_of_jvp_of_cross_entropy__first_with_as_param_backward`、`split_of_jvp_of_logits_backward`） |
| 每步 | **2 个图、4 行**（200 步 → 400 个不同的图，每个图被打印 2 次） |

两条结论：**（i）** `--trace transforms` 在本装上是生效的，转到 `stderr`、行首是 `TRANSPOSE`；
**（ii）** 转置只出现在 `vjp` 写法里，而在那儿它是**每步 2 个不同的图**——这正是“当前读数、每步重做”
的形态证据，**待 B 合入后重读**；本条不当成“注释如此所以只该付一次”。

**重复打印的说明**：`TRANSPOSE` 行 800 条对去重 `graph=` 400 个，**同一张图被打印两次**（一次在转置、
一次在提交时的同一 id 上），所以“行数”不是“图数”，本页两列都给，不换算。

## 3. 每步时间（`train` 段 `pass[std::fvm]` 跨度 ÷ 200，5 轮交替，同一窗口）

| 档 | `train` 段跨度 5 次（ms） | 中位 | **每步** |
|---|---|---|---|
| **C0** | 30.86 / 33.07 / 32.77 / 30.31 / 34.73 | **32.77** | **0.1639 ms** |
| **宏链** | 154.84 / 151.96 / 138.17 / 139.19 / 129.05 | **139.19** | **0.6959 ms** |

**宏链的每步是 C0 的 4.25 倍**。这一档的每跑都要在段内重付一次设备的一次性工作（`tiles::compile` 的
首调、首次上传），所以它**不是**“稳态每步”；把一次性摊掉的稳态每步要按分段程序那一页的口径读，
本页不给稳态结论。这一节只回答“这一段一跑多久、每步多少”。

**这句要连着说**：**所以 4.25× 这个比值里含两枚装各自的一次性工作，若两枚的一次性不同，比值不是纯稳态之比**——
本页不拿它当“宏链的稳态开销”。

## 4. 提交次数（profile 装，`[commit-check-count]` 行数，与 L3 页同口径）

| 档 | 行数 | 原样 |
|---|---|---|
| **C0** | **1** | `[commit-check-count] tier=tiered committed_graphs=20 before_graphs=17 encoded=9 asked=9` |
| **宏链** | **2** | 第一行同上；第二行 `[commit-check-count] tier=tiered committed_graphs=21 before_graphs=20 encoded=5 asked=5` |

口径与 L3 那一页一致：**提交次数是 `[commit-check-count]` 的**行数**，不是 `committed_graphs` 之和**。
宏链多一次，是因为它多一张图（21 对 20），且那次提交带 `before_graphs=20`。

`std::profile` 插在遍序列里、`std::fvm` 仍在最后：程序**实际跑完**才会计到运行期的提交；
换成 `std::nop` 会把运行期的那几次去掉（L3 页上有 n4 从 7 掉到 1 的反例）。**所以这一节必须跑到 `std::fvm`。**

## 5. 判词

1. **静态图里没有转置**：174（C0）/ 179（宏链）个算子里一个转置族节点都没有；宏链只加了
   `tiles:retain_block` ×2、`tiles:exec_block` ×1、`tiles:download_block` ×1。
2. **运行期转置 0 次，两个流都是 0**；同一条 trace 在 `vjp` 写法上能数到 800 行 / 400 个不同图、
   每步 2 个图——所以“0”是这条程序的属性，不是 trace 没开。
3. **每步 0.164 ms（C0）／0.696 ms（宏链）**，宏链这一段更慢 4.25 倍，因为它在段内重付一次性设备工作；
   稳态每步不在本页。
4. **提交次数 1 对 2**（计数行数口径），宏链多一次，与它多一张图对得上。

## 6. 限制

- 非静窗；`train` 段每跑一个进程，**每步值含该跑的一次性部分**，不是稳态。
- 转置计数只对**这条程序**与**这份 `vjp` 对照**成立；`--trace transforms` 只印 `stderr`，本页两流都数过。
- 提交次数来自 profile 装，**它的时间不引用**；次数与装无关，与遍序列有关。
- 本节不含 `§5.3` 清单写法那一支；那一支到枝后单独读，两处不混。

## 7. 复跑

```
CAMEL_RQ2_DATA=<rq2 artifacts> CAMEL_RQ2_OUT=<同一输出目录> CAMEL_RQ2_STEPS=200 \
CAMEL_RQ2_CALLS=1 CAMEL_RQ2_STAGE=train \
  camel --devices cpu --trace transforms --time-phases=<f> benchmarks/rq2/four_stage.cml std::macro std::fvm
#  宏链：--devices 0 … std::macro jit::compile tiles::compile std::fvm
#  转置计数：stdout 与 stderr 分别数 TRANSPOSE 行，再去重 graph= 与 function=
#  提交次数：profile 装，std::macro std::profile commit_check_counts=true std::fvm
```