# a1_fib：`std::opt` 前后的图形状差（只读，静态对比，不读时间）

- 树/安装：`D:\Projects\Camel-wt\read-install\out\release-install`（Release，`revision da7c07491f8a`，`dirty=false`，built 2026-12-03 10:04）
- 用例：`benchmarks/rq1/matrix/a1_fib.cml`（`fib(n) = if n<=1 then n else fib(n-1)+fib(n-2)`；`main(n) sync { println(fib(n)) }`）
- 命令（本地，未起宿主 run、未改代码）：
  - `camel a1_fib.cml std::gir std::nop` → `D:\Temp\cc-eval\prl\a1-plain.gir`
  - `camel a1_fib.cml std::opt std::gir std::nop` → `D:\Temp\cc-eval\prl\a1-opt.gir`
  - `camel a1_fib.cml std::stats std::nop` / `… std::opt std::stats std::nop` → 两侧 `GRAPH_STATS`
  - 四次均 `exit=0`，stderr 全空

## 一、两侧 `GRAPH_STATS` 原文

plain（`std::stats`，未优化）：
```
GRAPH_STATS {"graphs":3,"nodes":18,"edges":20,"opers":5,"direct_calls":3,"indirect_calls":1,"closures":0,"branches":1,"loops":0,"eaches":0,"bytes":704,"specializations":0,"cycle_dropped_sessions":0,"graph_names":["__root__","main","fib"],"macro":[false,false,false]}
```
opt（`std::opt std::stats`）：
```
GRAPH_STATS {"graphs":3,"nodes":18,"edges":19,"opers":6,"direct_calls":4,"indirect_calls":0,"closures":0,"branches":1,"loops":0,"eaches":0,"bytes":716,"specializations":0,"cycle_dropped_sessions":0,"graph_names":["__root__","main","fib"],"macro":[false,false,false]}
```

| 计数 | plain | opt | 差 |
|---|---|---|---|
| graphs | 3 | 3 | 0 |
| nodes | 18 | 18 | **0** |
| edges | 20 | 19 | −1 |
| opers | 5 | 6 | +1 |
| direct_calls | 3 | 4 | +1 |
| indirect_calls | 1 | 0 | **−1** |
| closures | 0 | 0 | **0** |
| branches | 1 | 1 | **0** |
| loops | 0 | 0 | **0** |
| bytes | 704 | 716 | +12 |

## 二、节点类型直方图（从两份 GIR 逐行数，含 ARGS/EXIT 行）

| 类型 | plain | opt | 差 |
|---|---|---|---|
| ARGS | 2 | 2 | 0 |
| EXIT | 3 | 3 | 0 |
| PORT | 3 | 3 | 0 |
| BRCH | 1 | 1 | **0** |
| DATA | 4 | 2 | **−2** |
| OPER | 5 | 6 | +1 |
| FUNC | 3 | 4 | **+1** |
| GATE | 1 | 2 | **+1** |
| CALL | 1 | 0 | **−1** |

（GIR 行合计两侧都是 23；`GRAPH_STATS` 的 `nodes=18` 不含 ARGS/EXIT 这 5 行。）

边类型直方图（GIR）：`NORM 17→19`、`SYNC 2→4`、`CTRL 2→0`、`WITH 1→0`、`EXIT 3→3`、`NORM_PORT 3→3`。

## 三、逐图看（GIR 三个 cluster）

| 图 | plain 行数 | opt 行数 | 变化 |
|---|---|---|---|
| `fib` | 13 | 12 | 少一个 `DATA`：常量 `1` 被 CSE 共用（`le 1` 与 `n-1` 的 `1` 合并成一个节点） |
| `main` | 6 | 6 | 节点没变；**去掉两条 `CTRL` 边**（`fib→println`、`println→GATE` 只剩 `NORM`+`SYNC`） |
| `__root__` | 4 | 5 | **入口被内联**：`DATA(Function(graph=main))`+`CALL`+`WITH` 边 → 换成 `main` 的体（`FUNC fib`、`OPER :io/println`、`GATE`），并带上两条 `SYNC` 边 |

所以 `indirect_calls 1→0 / direct_calls 3→4` 的来源就是：**根图里那次"通过函数值间接调用 main"被内联成了 main 的体**；`main` 图本身仍在（3 张图没变），只是不再被调用。

## 四、结论（一句）

**`std::opt` 没有把图变大：节点 18→18、分支 1→1、循环 0→0、闭包 0→0，也没出现新的分支/循环节点；唯一的结构变化是"入口内联进根图"（间接调用 1→0、WITH 边消失、根图多 2 条 SYNC 边），外加常量 `1` 被 CSE 共用与两条 `CTRL` 边被去掉。** 因此 prl 的 4–70 倍慢**不能归因为"图膨胀/多分支多循环多闭包"**；若它确有形状原因，只可能是 prl 对**"根图本身就是程序体、且带 SYNC 链"**这条路径走慢（即 `701`② 说的 opt 后慢路），这需要在 prl 侧取数（节点/段/派发计数），本页不读时间、不下这一判断。

## 五、边界

- 只跑 `std::gir`/`std::stats`/`std::nop` 的静态流水线，**没有执行程序**（`std::nop` 丢图），所以本页没有任何时间数。
- 未用 profile 构建；`bytes` 是图编码大小，不是内存占用读数。
- `std::opt` 的遍序取树内默认（`std::opt` 不带参数）。