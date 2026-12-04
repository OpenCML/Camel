# `RQ3-L5`（N4：完整 Lang 库链 + 程序内 `onnx::run`）交回

读数在 `n4-chain.csv`，出处的自述在 `meta.json`，两者都是从宿主那一次运行的 stdout 里原样切出来的。

## 一次运行

```
internal/tools/camel-remote.ps1 -Path <tree> -Build profile \
  -Plan benchmarks/cc/paper-data/n4-chain.plan.toml -Tier all -Jobs 2 -NoGpuWatch \
  -FetchFile pass/n4-chain/n4_chain/stdout.txt -FromThisRun
```

- 树 `750989087b509fa93a3eb099575ab0993562e430`（clean），`out/latest` 戳 `750989087b (clean)`，binary sha256 `b724c1ba6773`
- `[provenance] tip 750989087b… | binary built 2026-12-04T02:17:57+08:00 | artefact camel sha256 b724c1ba6773 | tree /home/zjwei/camel-work/wt-witness | tier all | jobs 2`
- `[PASS] n4_chain 2.83 s`、`[SUMMARY] total: 1, pass: 1, fail: 0`、`[TREE] clean`
- 机器 `tangshan88`，Linux-6.8.0-138，x86_64，glibc2.35，cpu=32；这是**数/错类**读数，不吃计时（当次 load1 88.4）
- 取回 `test/results/fetched/20261204_021748_14636_cduf/pass/n4-chain/n4_chain/stdout.txt`

## 链的四步（一条程序，`benchmarks/cc/paper-data/training-chain-n4.cml`）

| 步 | 实现 | 结果 |
|---|---|---|
| Lang `opt::cse` | `src/stdlib/opt.cml` | ran，loss 图节点 6 → 6 |
| Lang `with_grad` | **vjp 库** `src/stdlib/vjp.cml`（不是 autodiff 引擎） | ran，16 节点，loss=1.150550022088423 |
| 原生 `onnx::model` | `src/stdlib/onnx/module.cpp`（不是 Python ORT） | ran（建出模型） |
| 程序内 `onnx::run` | 同上 | ran，256×4 个输出，与 `std::fvm` 前向 **max abs = 0.0**（答案本身 max abs = 5.2761245，说明对照看到的不是空数组） |

## 数值对照

- **梯度 vs 有限差分**（numpy，float64，中心差分 h=1e-2，五个具名元素）：max abs `1.10524e-04`
- **梯度 vs JAX**（`jax.grad`，host 上有 jax）：max abs `4.39583e-08`
- 四个 `sum` 里的 `w2`/`b2` 两项是**互相抵消后的近零和**（~1e-8），不比大小；具名元素那几行才是对照。

## 不能算是 reading 的地方（照实写）

- `onnx::run` 与直接调用**逐位相同**（0.0）：这是同一个 f32 运算、同序执行的预期结果，但该值读不出"两种实现各自独立算对"，只读得出"这一对答案一致"。
- 该程序只覆盖**前向导出 + 前向运行**，梯度来自 `with_grad`，不是导出反向图；规格里 `Not` 的四条都守住了（未用 autodiff 引擎、未用 Python ORT、未做 forward-only export 当唯一证据、未拿 C++ `std::opt` 特化当库证据）。
- 只跑了 1 次（对错类读数，不取中位数）。
## 残差图的 `18 -> 13`：这是**节点数**，不是耗时

`std::opt` 前后残差图的**节点数**（尺寸）。原文（`internal/reports/cc-prelim/n5-inproc.cml`，`std::fvm`）：

```
residual nonempty: true
opt changed it: true
sizes: 18 -> 13
99
```

- **`sizes: 18 -> 13`** 里的两个数是节点数：18 个节点 → 13 个节点，`opt changed it: true` 说这一步确实改了图，`99` 是链跑完的值（程序把原函数再调一次仍是 99）。
- 命令行半 `camel n5-cli.cml std::macro std::opt std::fvm` 的整段 stdout 是 `macro effect once` / `effect once` / `99`，`exit 0`；
- 五条验收：`node scripts/test.js internal/reports/cc-prelim/n5.plan.toml --jobs 1` → **`[SUMMARY] total: 5, pass: 5, fail: 0`**，并 `[TREE] clean: … 0 before, 0 after, 1243 directories watched`。
- 装着：`out/latest`，revision `f555af72e1`，`bin/camel.exe` sha256 前 16 `8df31f87b8d2325e`（Release，dirty=false）。
- 本页的这组数在尖上重读，**与旧批那一对数字逐字相同**（18 → 13），所以这一行不需要换数，只需要把口径写成"尺寸"。
