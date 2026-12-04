# RQ3-L6：20 个求导库对引擎的探针，在 12-04 尖上重跑（只读数值）

**四条限制（先说）**

1. **题目来源**：这 20 行是 `internal/reports/2026-11-30-library-autodiff-coverage.cn.md` §2 的表；**程序原件**来自 **`fsh-dev 5f099da2b8` 的 `benchmarks/rq3/autodiff/probes/`**（决策者从其机器上的容器取出的原件，已并入 `integration` 的 `372e87fdb7`），本页读数用的就是那 41 个文件（40 个 `.cml` + `run.sh`），**原样进树、逐字未改**。
2. **逐题源文件**在 `benchmarks/rq3/autodiff/probes/`（枝 `readings/rq3-l6-orig`），**任何人可核**；改过的只有 32 行 import（见 §5 与 `libwg-imports.patch`）。
3. **只报同/拒/错**，**不作“重建题与原题等价”的结论**——本页没有重建行：20 行全部对上原件文件（见 §2 的“文件”列）。
4. 本页与 `READINGS-SPEC` 的 RQ3-L6 条目（`lib-compare/deriv.csv`、`redo/lib-compare-big-grad-rev.csv`，**对 JAX 与中心差分的误差**）**不是同一条读数**：那条量的是“与参考的误差”，本页量的是“库侧与引擎侧在同一个程序上答不答同一个数”。

**读数（20 行，nvm 与 fvm 每一行同答，故两列并列）**

| 行 | 题名（旧页 §2） | 文件 | 旧读（11-30，`ea778b18ec`） | nvm | fvm | 结论 |
|---|---|---|---|---|---|---|
| 1 | 直线 `with<x> sq() = x*x`，x=3 | `t1.cml` | 一致 (9, 6) | ENG `(9.0, 6.0)` / LIB wg `(9.0, 6.0)` | 同左 | **同** |
| 2 | 直线 `weighted(y)=x*y+x`，x=3,y=2 | `t1.cml` | 一致 (9, 3) | ENG `(9.0, 3.0)` / LIB wg `(9.0, 3.0)` | 同左 | **同** |
| 3 | 调用 `helper(x)*helper(x+1)`，x=2 | `t1.cml` | 一致 (50, 70) | ENG `(50.0, 70.0)` / LIB wg `(50.0, 70.0)` | 同左 | **同** |
| 4 | 分支 `if x>0 then x else -x`，x=±2 | `t1.cml` | 一致 (8,12)(2,-1) | ENG `(8.0, 12.0)` `(2.0, -1.0)` / LIB wg 同 | 同左 | **同** |
| 5 | 定轮数循环 `loop s=0 for i in [1..4] do s+x*x*i`，x=3 | `t2.cml`（`fixed`） | 一致 (90, 60) | ENG `(90.0, 60.0)` / LIB wg `(90.0, 60.0)` | 同左 | **同** |
| 6 | 定轮数循环 `loop s=1 for i in [1..3] do s*x+i`，x=3 | `t2.cml`（`fixed_mul`） | 一致 (45, 35) | ENG `(45.0, 35.0)` / LIB wg `(45.0, 35.0)` | 同左 | **同** |
| 7 | 范围循环 `for i in 0 .. 3`，x=2 | `t2c.cml` / `t2d.cml` | **拒绝**（R3） | ENG `(23.0, 37.0)`；LIB wg `(23.0, 37.0)` | 同左 | **同（旧拒）** |
| 8 | 数据决定轮数 `while`，x=16 | `t2e.cml`（`t2c` 同族） | **拒绝（内部错）**（R4） | ENG `(0.81, 0.050625)` / LIB wg `(0.81, 0.050625)` | 同左 | **同（旧拒）** |
| 9 | 数据决定轮数（递归，标量），x=3 | `t2b.cml` | **拒绝**（R1） | ENG `(33.5, 30.5)` / LIB wg `(33.5, 30.5)` | 同左 | **同（旧拒）** |
| 10 | 论文主例 A/B（`ort_grad_loop` 形态） | `t3.cml` / `t3s.cml` | **拒绝**（R2） | ENG 值 `-0.25320571660995483`，`gradw` 3×3；LIB 四个数逐位相同 | 同左 | **同（旧拒）** |
| 11 | 同上无递归（struct 权重、stated 形状） | `t3b.cml` / `t3bs.cml`（值）＋`t4b/t4d/t4e`（梯度） | **静默错值**（§3.3） | 值 `0.8526957035064697` 两边同；`w` 梯度 `[[1.5323644, 1.6715907, 1.2031816], …]` 两边逐位同；非均匀余切例 `[[1.7, 3.4, 5.1000004], …]` 两边同 | 同左 | **同（旧错）** |
| 12 | 线性回归 `examples/case-study/train.cml` | `cs_eng.cml` / `cs_lib.cml` | 一致 | `loss before: 3.7500` / `loss after:  0.0000`，`[[1.9999925], [-0.99998784]]` 两边同 | 同左 | **同** |
| 13 | MLP 两层 + relu + 偏置，`Mlp` struct，`f32[...]` | `t6.cml`，`t6_bias/t6_call/t6_relu/t6_sq` | **拒绝**（R5，`jvp has no forward transform`） | `ra/rb/rc` 三支两边同（`0.15062500536441803` / `0.13062500953674316` / `0.13785313069820404`，梯度逐位同；`t6_relu`/`t6_sq`/`t6_bias` 全同）；**`rd`（经 `fwd<m>` 调用）拒**：`error[RuntimeDiag::ExitTypeMismatch]: The value the graph 'split_of_jvp_of_fwd_backward' hands on has type 'f32[...]', and the graph declares 'f32[?, ?]'; the value is node 18.` | 同左 | **部分同 + 一处拒（旧拒）** |
| 14 | 同上 stated 形状 f32 | `t7_f32.cml` | **拒绝**（R6，relu 规则） | ENG 与 `LIBinline` 同（`0.03184159845113754`）；**LIB 拒**：`… has type 'f32[...]' … declares 'f32[2, 2]'; the value is node 62.` | 同左 | **拒（诊断已换）** |
| 15 | 同上 stated 形状 f64 | `t7_f64.cml` | **拒绝**（R7，转置法则） | ENG 与 `LIBinline` 同（`0.03184159375000001`）；**LIB 拒**：`… 'float[...]' … 'float[2, 2]' … node 62.` | 同左 | **拒（诊断已换）** |
| 16 | 同上换 tanh、两层 | `t8_f32.cml` / `t8_f64.cml` | **拒绝**（同 R7） | ENG 与 `LIBinline` 同（`0.17621256411075592` / `0.1762125621363063`）；**LIB 拒**：`… 'f32[...]' … 'f32[2, 2]' … node 61.` / `… 'float[...]' … 'float[2, 2]'` | 同左 | **拒（诊断已换）** |
| 17 | `mean` 配开放形状 `f32[?,?]` | `t5_open.cml`（同族 `t5_rank`/`t5_stated` 拒） | **拒绝**（R8，`TransposeNeedsParameterShape`） | `t5_open`：ENG 与 LIB 同（`0.03184159845113754`，四个梯度逐位同）；`t5_rank`/`t5_stated` 拒 `ExitTypeMismatch … 'f32[...]' … 'f32[?, ?]'` | 同左 | **同（旧拒，另两支仍拒）** |
| 18 | `loss->opt::cse` 之后求导，w=2,x=3 | `t10.cml` | 一致 (21, 6) | ENG `(21.0, 6.0)` / LIB wg `(21.0, 6.0)`；`std::opt` 前后同 | 同左 | **同** |
| 19 | 二阶 `grad(grad(square))<2.0>()` | `t11.cml`（`t11b` 引擎侧对照） | **拒绝（内部错）**（R9） | ENG `d1 4.0`、LIB `d1 4.0`；**LIB `d2` 拒**：`READING_REFUSAL {"transform":"split","function":"jvp_of___g_609____first_with_as_param","cause":"forward","construct":"a read of a call whose answer holds a lifted function beside its pair"}` + `error[RuntimeDiag::RuntimeError]: … transforms: split does not build this function …`；`t11b` 引擎 `d2 2.0` | 同左 | **拒（诊断已换）** |
| 20 | `has_aux`，`loss(w)=(w*w, w+10)`，w=3 | `t12.cml` | 一致 ((9,13), 6) | **编译期拒**：`error[SemanticDiag::ArgumentsRejected]: Invalid call to 'first_with_as_param' with argument types <> ((w: float) => (float, float) pure): first_with_as_param moves the first 'with' parameter onto the ordinary list, and this function has no 'with' parameter` | 同左 | **拒（旧同）** |

**[SUMMARY] 20 行：同 14（第 1–12、17、18 行），部分同+一处拒 1（第 13 行），拒 5（第 14、15、16、19、20 行），错 0。** 旧读：9 同 / 10 拒 / 1 错。

**与旧读的差**

- **由拒/错转同（7 行）**：第 7 行（范围循环，旧 R3 具名拒绝）、第 8 行（`while`，旧 R4 内部错）、第 9 行（标量递归，旧 R1）、第 10 行（论文主例 A/B，旧 R2）、第 11 行（旧 §3.3 的静默错值——`x @ w` 非均匀余切现在两边逐位相同）、第 13 行（旧 R5，五支里四支转同）、第 17 行（旧 R8，`mean` 配开放形状转同）。
- **由同转拒（1 行）**：第 20 行。原件 `t12.cml` 写的是 `has_aux(lossw)(3.0)`，`lossw` 的权重是普通参数；今天的 `src/stdlib/vjp.cml:241` 的 `has_aux` 要 `with` 参数，于是**编译期**就拒（原文在上表）。**程序一个字没改**（它本来就不 import `libwg`），所以这是库这一侧的形态变了，不是读数变了。
- **仍拒但换了诊断（4 行）**：第 14/15/16 行从 R6/R7 的具名规则拒绝，变成**同一种形状错**：`split_of_jvp_of_*_backward` 把 `f32[...]`/`float[...]` 交给声明为 `f32[2, 2]`/`f32[?, ?]` 的图（`ExitTypeMismatch`）；第 19 行从 R9 的图边内部错，变成 `split` 的具名拒绝（`cause: forward`）。
- **不变**：第 1–6、12、18 行（直线、调用、分支、定轮数循环、线性回归、`cse` 之后）两边仍逐位相同。

## 1. 怎么跑的

- 宿主 **`tangshan88`**；`[load]` 起跑前读数 **108.10 138.25 120.64**（1m/5m/15m）。
- 安装：`/home/zjwei/camel-work/moved-gap/out/latest/bin/camel`，`sha256` 前 16 = **`2d11c35f77e0`**（`Release`，`BUILD_EXIT=0`）；该安装的 tip = **`ffc3aab38abf72f6b5360bb2d649c338817fc0a1`**，其唯一改动相对 `372e87fdb7` 是 §5 的 32 行 import（`src/` 无改动，程序本身在该提交里）。
- 驱动：**原件 `run.sh` 一字未改**：

```bash
#!/bin/bash
# Runs one probe program on std::nvm and on std::fvm, printing at most N lines of each run (default 40).
# usage: run.sh <probe>.cml [N]     with the camel to test first on PATH
here=$(cd "$(dirname "$0")" && pwd)
f=$here/$1
for v in nvm fvm; do
    echo "== $v"
    timeout 240 camel "$f" "std::$v" 2>&1 | head -"${2:-40}"
    echo "exit=${PIPESTATUS[0]}"
done
```

- **一个程序一个程序跑、nvm 与 fvm 顺序**（没有并行摊开）；39 个程序（40 个 `.cml` 去掉 `libwg.cml`）全部跑完，**nvm 与 fvm 的 39 段输出逐字节相同**（比较脚本核过：`same=39 diff=0`）。
- 原始日志：`internal/reports/cc-prelim/readings-1204/rq3-l6-probes/probes-run.log`（584 行，逐程序逐后端原文）。
- **不作计时**：本页没有一个时间数字；构建机只判对错。

## 2. 20 行对文件

20 行全部对到原件文件，**没有重建行**。第 1–4 行同在 `t1.cml`；第 5–6 行 `t2.cml`；第 7 行 `t2c.cml`（引擎侧）与 `t2d.cml`（库侧）；第 8 行 `t2e.cml`（`t2c.cml` 同族）；第 9 行 `t2b.cml`；第 10 行 `t3.cml`/`t3s.cml`；第 11 行 `t3b/t3bs`（值）与 `t4b/t4d/t4e`（梯度）；第 12 行 `cs_eng/cs_lib`；第 13 行 `t6.cml` + `t6_bias/t6_call/t6_relu/t6_sq`；第 14–16 行 `t7_f32/t7_f64/t8_f32/t8_f64`；第 17 行 `t5_open`（`t5_rank`/`t5_stated` 同族）；第 18 行 `t10.cml`；第 19 行 `t11.cml`（`t11b` 引擎对照）；第 20 行 `t12.cml`。

## 3. 原件怎么来的（含一次“查不到”的更正）

- 最初按“原件不可取”起步：构建机上没有 `camel-lanes` 容器、`/work` 不存在、`/work/dm/scratch-libad` 不在、`find /home /srv /opt /data` 无同名目录、`docker volume ls` 无对应卷、全 `/home/zjwei/camel-work` 的 `.cml` 里只有 stdlib 命中 `ValueAndGradient`。当时的原文（`ssh 88zjwei "hostname; ls -la /work/dm/scratch-libad"` → `tangshan88` / `No such file or directory`；`docker ps -a --format '{{.Names}}' | grep -i camel` → 仅 5 周前的 `camel-ml:*`）**归档在此，作为“原件为什么一开始被判为不可取”的记录**。
- **更正**：原件实际在**决策者自己机器上的容器**里，他取出后推在 **`fsh-dev 5f099da2b8`**，随后并入 `integration`（`372e87fdb7`），本读数据此从仓里取，**没有重建任何一行**。

## 4. 口径

- **同一枚安装**（上面那枚 `sha256` 前 16 `2d11c35f77e0`）、**同一组参数**（`run.sh` 的 `std::nvm` / `std::fvm`）。
- 只比数值：值/梯度逐位比较；本页只写读到的与原文，**不写因果**。
- 构建机不是钟：**本页没有任何耗时读数**。

## 5. 改过的 32 行（唯一改动）

- 原件 40 个程序里有 **32 个**写 `import { with_grad as lwg } from libwg`（`libwg.cml` 是当时的库层 `with_grad` 草稿）；今天的标准库 `vjp` 里有同一段组合，所以这 32 行改成 `from vjp`，**别名 `lwg` 与程序其余一字未动**，`libwg.cml` 仍留在原处。
- 逐行补丁：`internal/reports/cc-prelim/readings-1204/rq3-l6-probes/libwg-imports.patch`（**32 文件、32 增 32 删**，每处只有那一行）；`git diff --stat` 同数。
- 没有 `libwg` 的 8 个程序（`t11`、`t11b`、`t12`、`t4d`、`t4e`、`t3s` 等）**未动**。

## 附录 A：最初“原件不可取”的原文（保留，作为当时判断的依据）

在决策者取到原件之前，我在构建机上按下面这些命令找过，结论是“不在构建机”：

```text
$ ssh 88zjwei "hostname; ls -la /work/dm/scratch-libad"
tangshan88
ls: cannot access '/work/dm/scratch-libad': No such file or directory

$ ssh 88zjwei "ls -d /work"
ls: cannot access '/work': No such file or directory

$ ssh 88zjwei "docker ps -a --format '{{.Names}}' | grep -i camel | head"
（只有 5 周前退出的 camel-ml:*，没有 camel-lanes）

$ ssh 88zjwei "find /home /srv /opt /data -maxdepth 6 -name 'scratch-libad' 2>/dev/null"
（无输出）

$ ssh 88zjwei "find /home/zjwei -name 'libwg.cml' -o -name 't1.cml' 2>/dev/null"
/home/zjwei/fgp/t1.cml
/home/zjwei/gcc-probe/t1.cml
（两个无关文件；没有 libwg.cml）

$ git -C <tree> log --all --diff-filter=A -- '*libwg*'
（无输出）

$ git -C <tree> grep -l 'scratch-libad' origin/integration
internal/reports/2026-11-30-library-autodiff-coverage.cn.md
internal/reports/cc-prelim/libraries.meta.json
```

**更正（同一页只留一套结论）**：原件实际在决策者自己机器上的容器里；他取出后推在 `fsh-dev 5f099da2b8`（`benchmarks/rq3/autodiff/probes/`，41 个文件），已并入 `integration` 的 `372e87fdb7`。本页读数全部用那份原件，**没有重建任何一行**；上面这些原文只解释“为什么一度按重建起步”。
