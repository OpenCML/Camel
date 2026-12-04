# `SUP-1` 补读：`std::opt` 那两步在本尖上被自己的边界检查拒了

**一句话**：补读问的两件（`std::profile` 的三个计时、`std::gir` 在 `std::macro std::opt` 之后的残余图）**都没取到**，而且不是"没跑"——是 `std::opt` 本尖上**拒绝接受宏展开后的程序**：

```
error[RuntimeDiag::PassBoundaryResources]: Pass 'std::opt' changed the ambient resources the program touches: before console (write), fs (read), after console (write).
```

这条拒绝对 SUP-1 的主张是**要命**的：宏把配置文件读成常量之后，`std::opt` 把 `fs (read)` 抹掉——**这正是宏要的效果**——而遍边界检查要求"改写前后环境资源相同"，于是把这一步拒了。旧读数（工作站、树 `9e62d629ed`、`RelWithDebInfo`）里 `std::macro std::opt std::run` 是 `exit=0`、输出三行；**本尖是 `exit=1`**。

## 0. 身份

| 项 | 值 |
|---|---|
| 树/分支 | `D:\Projects\Camel-wt\cond-262`，`lane/d1204-208-numeric-readings` |
| 尖 | `e3055fce9df5`，基 = `f5e634f4f60c`（A4 撤回那一笔） |
| 构建机/装 | `tangshan88`，`out/latest`；sha256 前 16 **`9d18fda7d3e2`**；**`config: Release`**；`builtAt 2026-12-04T15:59:35+08:00`；`camel --version` → `Camel v0.2.50 (Build ebe66916b529_archive/bare_integration_20261128_8303_ge3055fce9d)` |
| 程序 | `benchmarks/cc/paper-data/macro-reads-config.cml`（原样，未改） |
| 旧读数 | `readings-1204/sup1/macro-reads-config.txt`（工作站 `KOGLER-WORKSTAT`、树 `9e62d629ed`、装 `ccbf60ecc564`、`RelWithDebInfo`、2026-12-04 00:34） |

## 1. 本尖上重跑的七条（原文见 `macro-reads-config-at-tip.txt`）

| 命令 | 本尖 | 旧读数 |
|---|---|---|
| `std::run` | `exit=0`；`reading …` / `5.7` / `reading …` / `10.8`（文件读两次） | 同 |
| `std::macro std::nop` | `exit=0`；只有 `reading …` 一行 | 同 |
| `std::macro std::run` | `exit=0`；`reading …` / `5.7` / `10.8`（文件读一次） | 同 |
| **`std::macro std::opt std::run`** | **`exit=1`**（`PassBoundaryResources`） | **`exit=0`，三行** |
| `std::stats std::nop` | `graphs 15 / nodes 164 / edges 168 / opers 59 / direct_calls 12` | `15 / 164 / 181 / 59 / 12` |
| `std::macro std::stats std::nop` | `graphs 3 / nodes 32 / edges 29 / opers 11 / direct_calls 2`，`graph_names: __root__, main, score` | 旧：`15 / 164 / 180 / 59 / 11`（旧表里宏后仍是 15 张图）—— **差在树，不在口径**，逐条排除见 `g2s-count-difference.cn.md` |
| `std::macro std::opt std::stats std::nop` | **`exit=1`**（同上） | 旧：`exit=0`，`15 / 307 / 413 / 146 / 0` |

两处要分开读：
- **`std::macro` 那一步本身在这里做得更多**：旧读数里宏之后还是 15 张图（`weights`/`fs::read_text`/`str::*` 都还在），本尖只剩 3 张（`__root__`/`main`/`score`）——宏把不再被引用的图丢掉了。这是**好事**，但它同时意味着宏之后再没有 `fs (read)` 的调用点，于是 `std::opt` 那一步的"环境资源前后不一致"出现了。
- **`std::macro std::opt` 在本尖上整条红**，所以在 `std::opt` 之后取 `std::gir` 这件事，**根本无法发生**。

## 2. 拒在哪一行（根因：宏没收回声明；不是"遍坏了"，也不是检查太严）

按 `-vv` 的管线行：`plan (4): std::macro -> std::defunctionalize report=false -> std::opt -> std::nop`，红在 `std::opt`。

逐个子遍单独跑都不红：

```
camel <prog> std::opt std::nop        -> exit=0     （没有宏展开，fs (read) 还在，前后一致）
camel <prog> std::macro std::gir std::nop -> exit=0 （84 行 DOT，宏之后、opt 之前）
camel <prog> std::macro std::opt std::nop -> exit=1 （PassBoundaryResources）
camel <prog> opt::fold|cse|inline std::nop -> 均 exit=0
```

代码位置：C++ 侧优化器的通用改写驱动在每次子遍提交后调用这个检查——
`src/stdlib/std/cxx/opt/generic/rewrite.cpp:797`：`checkPassBoundary(context, std::string(passName), *program, *committed)`；
`checkPassBoundary` 在 `src/kernel/execute/pass.cpp:2529` 落到 `passBoundaryViolation(..., preserveEffects=true)`，而资源比较报错在 `pass.cpp:2224`：

```cpp
const std::vector<std::string> resources = effectResourcesViolation(effectsBefore, effectsAfter);
if (preserveEffects && !resources.empty()) {
    ctx->rtmDiags()->of(RuntimeDiag::PassBoundaryResources).commit(spec, resources[0], resources[1]);
```

`std::opt` 在命令行上作为**普通遍**被调用时，`pass.cpp:2503` 那处用的是 `preserveEffects=false`；所以红的是**优化器内部**那条，不是命令行的通用检查。

**根因（按裁定写，只报现象、不改遍）**：`std::macro` 把读文件折成常量之后，**没有把已经没有读者的 `fs (read)` 声明收回**——声明与实际不一致（发布时漏收回）。`std::opt` 替它把这个空声明清掉，而遍边界检查把"清了"当成"改了"，于是拒。**这是设计缺口，属"发布时该收回而没收回"，不是检查太严；本版不修，必须写清。**（另注：检查要求前后**相等**，而这里实际发生的是资源**减少**——这句是修法方向的说明，不是根因，见 §4。）

**不许**为了让命令变绿去改 `preserveEffects`，也不许在宏之后手改声明凑绿；本页只记根因、证据与"定版后修"。

## 3. 补读问的两件，各自的状态

### (i) 三个计时（`std::macro` 读文件并建权、`std::opt` 用这些常量特化 `score`、以及运行）

**未取**，两条理由都成立：

```
$ camel <prog> std::profile std::macro std::opt std::fvm
reading benchmarks/cc/paper-data/macro-reads-config.txt
profile not recorded: the session's counts and timings (operator rows, loop rounds, storage reuse) are kept only by a profile build (`npm run profile`), and this build is not one; the run itself is unaffected.
error[RuntimeDiag::PassBoundaryResources]: Pass 'std::opt' changed the ambient resources the program touches: before console (write), fs (read), after console (write).
exit=1
```

1. 这枚装是 **Release**，profiler 记录不存在；要取计时得另建一枚 **profile 装**。
2. 即便建了 profile 装，这条读数是**计时**，而本车道只在共享构建机上跑（非安静宿主）——按口径**构建机上的计时不可引**。旧读数本身也是在**工作站**上得的（`KOGAN-WORKSTAT`，28 核）。

所以三个计时**本页不给数**，只给原因。

### (ii) `std::gir` 在 `std::macro std::opt` 之后（权重作为常量出现在 `score` 的图里）

**未取**（`std::opt` 一步就红，见 §2）。能取到的相邻一件已取：`std::macro std::gir std::nop`，84 行 DOT，存为 `gir-after-macro.dot`——那是**优化器之前**的图，`score` 里仍是一次调用 `weights` 的结果，`fs (read)` 还在。**这正好是"优化器要折"的那个状态**，可以当补充图的"前"半边；"后"半边缺。

## 4. 对补充材料意味着什么（按裁定：两级写法）

**本版能写的一级（成立在宏那一步）**：`std::macro` 之后图从 15 张掉到 3 张（`weights`/`fs::read_text`/`str::*` 全部消失，`graph_names: __root__, main, score`），`gir-after-macro.dot`（84 行）可画 ⇒ **"文件只读一次、权重是常量"在宏那一步就成立**。这一级在本尖上可复核、可取图。

**本版取不到的一级（优化器把常量折进 `score`）**：那条命令在本尖上 `exit=1`（§2），**那张图这一版取不到**，页里就这么写，不画替代图冒充。

**另**：主张里"输出与不用宏时相同"这一半，本尖上**无法在 `std::macro std::opt` 这条链上复核**（`exit=1`）；在 `std::macro std::run`（不含 opt）上仍是 `exit=0` 且输出 5.7 / 10.8，与不用宏相同。

## 5. 文件

| 文件 | 内容 |
|---|---|
| `macro-reads-config-at-tip.txt` | §1–§2 的全部命令与原文（含 provenance 头） |
| `gir-after-macro.dot` | `std::macro std::gir std::nop` 的 84 行 DOT（优化器之前） |
| `sup1-opt-blocked.meta.json` | 身份、命令、读数、未取项与原因 |
| `evidence-raw.txt` | **原文页**（决策者 D-221 要的出处）：命令逐条含参数与工作目录、尖/装/窗口 load/reps、`GRAPH_STATS` 三次整行、DOT 的 84 行与 md5、三段耗时的取法与墙钟 |
| `g2s-count-difference.cn.md` | 原页 G2s 的 15 图/164 节点 与本读 3 图/32 节点 **差在哪**：树、装、口径三选一，逐条给证据 |

## 6. 限制

1. 只跑一次；构建机非安静，**不计时**。
2. 根因按裁定写为"`std::macro` 折掉读文件后没有收回 `fs (read)` 声明"，**没有**改任何遍或检查去验证（改遍被明确禁止）；"资源减少被当作不一致"（§2 末）是修法方向的说明，与根因分开。
3. 旧读数（工作站、`9e62d629ed`）与本尖（`e3055fce9df5`）之间隔了多笔提交，本页只说"旧的是 0、本尖是 1"，**不定位是哪一笔引入的**。