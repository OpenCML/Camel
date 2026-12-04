# 图 10 的标量段：分配、两张不一样的图、以及 `jit::compile` 什么都没编译

**这一段是"报实情"的一段，不是"C1 变快了"的证明。** 它回答三件被问到的事：慢在分配上、两种同样语义的写法给出**两张不同的图**、
`jit::compile` 一次也没让图进 JIT。

被读的对象是 MNIST 标量段那支程序（`benchmarks/rq2/mnist/train.cml`，阶段由 `CAMEL_RQ2_STAGE=scalar` 选），
**改写后的真标量循环**：`loop` 状态 `(acc, k)` 每轮产出一个新元组，体内只有三个 f32 标量运算 + 一次 `flat[...]` 读；
对照版把累加器改成三个 `var`（`acc_sum` / `acc_max` / `acc_sumsq`），一遍 `loop` 扫完，**其余字节不动**。
两版 `features_sum` 逐位相同 `(19994.822, 210326.3, 89885.805)`。

## 1. 分配：同语义两种写法差 2.88×，慢的是"每轮一次分配"

装：**Release，rev `11a8f079c5`**，同窗口，各 5 轮。命令：

```
camel <programme> std::macro std::profile gc_stats=1 block_trace=true hints=false report=false std::fvm
```

| | 元组积算式 | 三个 `var` 累加式 |
|---|---|---|
| `features_ms` 中位（5 轮，开统计） | **8238.1** | **2865.1** |
| `features_ms`（关统计，元组式） | 7532.3 | — |
| `alloc_young_mb` | **1202.1** | **4.9** |
| 折算到每轮 | 31.36 M 轮 ⇒ **≈38 B/轮** | **≈0.16 B/轮** |
| `gc: major` | 1 | 0 |

**三个 f32 只有 12 B，却花了 ≈38 B/轮**：多出来的 26 B 是"每轮造一个新元组"的壳。**2.88× 的差、1202 MB 对 4.9 MB、
`major=1` 对 `major=0`，都指向同一件事——不是算术慢，是每轮都新造一个值。**

## 2. 两张不一样的图：`GRAPH_STATS`

| | 元组积算式 | 三个 `var` 累加式 |
|---|---|---|
| `nodes` | **908** | **898** |
| `edges` | **1038** | **1024** |
| `opers` | **425** | **418** |
| 图数 / 循环数 | 41 / 2 | 41 / 2 |

**同一件事、两张图**：同样的 41 张图、同样 2 个循环，元组式多 **+10 个节点、+7 个算子、+14 条边**。
两条写法做的是同一件算术，编译器却给出两种结构 —— 这是**缺陷**，不是风格差；修复方向是**标量元组状态不装箱**（已派）。

## 3. `jit::compile` 没让任何图进 JIT

```
$ camel -vv --log-include JIT <programme> std::macro jit::compile std::fvm
[INFO] <JIT> Entry graph '__root__' not in JIT cache, falling back to interpreter
```

- **整跑只有这一行 JIT 日志，没有 `JIT executed code for graph`**；
- **`fvm_jit_entries=0`**（元组式 `1842` / `var` 式 `1831` 条字节码），即 VM 那台 JIT 一个条目都没建；
- **C1 `7791.7` 对 C0 `7532.3`，高 3.4%** —— 这 3.4% 是**多走一个改写遍的代价**，收益为零。

**判据写成这一条**：`jit::compile` 把 `#jit` 调用点改写成 `jit:exec` 算子（静态图里 1 个节点，`with` 指向
`Function(graph=sample_features)`），但 VM 看到的入口图是 `__root__`、函数以函数值挂在算子上，**这台 JIT 的缓存里永远没有它**。
所以"`#jit` 写了却没加速"与"`fvm_jit_entries=0`"是同一件事的两种写法，不是两件事。

## 4. 两处要一起说的事

- **`#jit` 的 `TagHasNoReader` 是两件事叠加**：默认管线里不含 `jit::compile`（`tags.h:308` 的 `read_by` 读不到读者），
  以及"遍与 VM JIT 项"之间没有通路。两件都在，告警才会在 plain `std::fvm` 下出现。
- **最自然的写法会掉进性能悬崖**：`xs[sample, j]` 这种两下标读在 open-rank 上退化成"每次先取整行"，
  40 000 个样本要 **>20 分钟**；换成先 `reshape<[-1]>` 的扁平视图 `flat[sample * features + j]` 是 **7.5 s**。
  同一段算术，写法不同差三个数量级 —— 这段读数本身可以用来说明"形状信息不足会把逐值访问变成逐行访问"。

## 5. 它不说的事

- **不说 C1 变快**：C1 比 C0 高 3.4%，这一段只是把"为什么"说清楚。
- **不说 `var` 式是推荐写法**：它只说明"元组的壳"值多少（2.88×、1202 MB 对 4.9 MB）；真正该修的是编译器不让元组状态装箱。
- **不说分配是全部原因**：`var` 式仍有 2865 ms，那部分与分配无关（是逐值循环本身），本页没拆。

## 6. 复跑

```
# 分配与图
camel <programme> std::macro std::profile gc_stats=1 block_trace=true hints=false report=false std::fvm
camel <programme> std::macro std::stats std::nop
# JIT 证据
camel -vv --log-include JIT <programme> std::macro jit::compile std::fvm
```

`<programme>` 是 `CAMEL_RQ2_STAGE=scalar` 那一阶段要跑的程序；两版的差别只在 `sample_features` 的函数体，
其余（数据路径、`add_features`、`section_scalar`）逐字节相同。