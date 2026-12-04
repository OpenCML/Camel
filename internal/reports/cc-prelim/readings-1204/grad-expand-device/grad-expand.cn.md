# `grad_expand.cml` 的设备跑：按你给的原文设备没吃下，把 `tiles::compile` 放回流水线后吃下了（`cuda:0`，14 kernel，`max_abs = 0.0`）

**2026-12-04 08:50–09:14，工作站，profile 装 `_gf555af72e1`（`RelWithDebInfo`、`dirty=false`）。** 程序用尖上那份 `test/cases/gpu/nofallback/grad_expand.cml`（sha256 `ef3b81be13e9…`；`git log -3 -- <path>` 最后一次改动是 `65c2054c1a` 的合并，之后没动过）。构建：`npm run profile`，起 `08:50:02`、止 `08:53:16`，**3.22 分钟**（增量，起时本机 cpu 0 %；宿主今晚忙过、构建时长不可比，本页只记不算）。

## ⚠ 别人最容易踩的坑：只写 `std::profile` ⇒ `device cpu`、`device kernels 0`

```
camel --devices 0 <prog> std::profile          # ← 这不是设备跑
```

`std::profile` **单独**不是设备流水线：`#gpu` 标签点名的读者 `tiles::compile` 不在流水线里，标签**没有读者**，于是**只打一条 warning、exit 0**、`device cpu`、`device kernels 0`——看起来"跑成功了"，其实是 host 结果。程序自己会说（本页实测，两遍）：

```
warning[SemanticDiag::TagHasNoReader]: The tag 'gpu' is written, but none of the passes
it names (tiles::compile) is in the pipeline.
```

**设备的跑法必须把 tag 点名的遍放回去**（`std::profile` 仍在最前）：

```
camel --devices 0 <prog> std::profile std::macro jit::compile tiles::compile std::fvm
```

⇒ `device cuda:0`、`device kernels 14`。**读到 `device cpu` / `kernels 0` 就别把它当设备读数**，也别据此说"设备不支持"——先看流水线里有没有 `tiles::compile`。

## 三个数（原样）

| 项 | 值 |
|---|---|
| **① `device kernels`** | **14**（三次重复都是 14） |
| **② 设备名** | **`cuda:0`** |
| **③ 对参考 `[5, 7, 9]` 的 `max_abs`** | **0.0** |

设备侧打印：`in_scope [5.0, 7.0, 9.0]`；host 侧：`outside [5.0, 7.0, 9.0]`；程序的自我判定 `moved 0.0`、`wrong 0.0`。

`max_abs` 是**对参考算的**：把程序打印的 `in_scope` 向量与 `[5.0, 7.0, 9.0]` 逐元素相减取最大绝对值，得 0.0——不是拿程序的 `wrong` 当答案（那是 `sum(abs(outside - expected))`，是求和不是最大差；两者都是 0.0，互相印证）。

## 你给的原文：设备**没吃下**

```
camel --devices 0 test/cases/gpu/nofallback/grad_expand.cml std::profile
```

→ exit 0，`device cpu`、`device kernels 0`、`run 1.44 / 1.46 / 1.95 ms`。原因程序自己说了两遍：

```
warning[SemanticDiag::TagHasNoReader]: The tag 'gpu' is written, but none of the passes
it names (tiles::compile) is in the pipeline.
```

⇒ **`std::profile` 单独不是设备流水线**：没有 `tiles::compile`，`#gpu` 标签没有读者，设备一个 region 也拿不到，所以 `device cpu`、0 kernel。**这不是设备的数**，本页不拿它当设备结果。

## 把 `tiles::compile` 放回流水线后：设备吃下了

```
camel --devices 0 test/cases/gpu/nofallback/grad_expand.cml \
      std::profile std::macro jit::compile tiles::compile std::fvm
```

`std::profile` 照仓里现用法的位置放在**最前**（`benchmarks/cc/paper-data/n4-abort-check.py` L24 的 `['std::profile ...', 'std::opt', 'std::fvm']`），其余三遍就是 RQ2-1 页 C2 行用的设备流水线（`std::macro jit::compile tiles::compile std::fvm`，`rq2-1-c2-eval.csv`）。

| 项 | 三次重复 |
|---|---|
| `device kernels` | 14 / 14 / 14 |
| `device compiles` | 2（57.94 / 57.90 / 58.33 ms） |
| `run` | 151.27 / 143.58 / 147.19 ms |
| 进程墙钟 | 241 / 226 / 230 ms |
| `transfers` / `synchronisations` | 14（host→device 88 B，device→host 40 B）／11 |

（另有一次 `kernels 14`、`compiles 2 (57.63 ms)`、`run 123.12 ms`；去掉 `jit::compile` 的变体同样 `kernels 14`、`compiles 2 (57.79 ms)`、`run 145.61 ms`——保留 `jit::compile` 只是为了与 RQ2-1 页那条命令同形。）

## `TILES_RESIDENCY` / `TILES_PLACEMENT` 的原文（`body=device`）

```
TILES_RESIDENCY {"blocks":{"device":7,"host":0},"body":"device",...,"graph":"loss",...}
TILES_RESIDENCY {"blocks":{"device":10,"host":0},"body":"device","calls":[{"callee":"grad(loss)","callee_at":"device","caller":"device","transfers":0}],...,"graph":"step",...}
TILES_RESIDENCY {"blocks":{"device":20,"host":0},"body":"device",...,"graph":"grad(loss)",...}
TILES_RESIDENCY {"blocks":{"device":0,"host":10},"body":"host","calls":[{"callee":"grad(loss)","callee_at":"device","caller":"host","transfers":1}],...,"graph":"step_host",...}
```

```
TILES_PLACEMENT {"body":"gpu-required","body_fact":"gpu","gpu":0,"gpu_required":21,"graph":"grad(loss)","host":0,"nodes":21,"regions":[{"fact":"gpu","gpu":0,"gpu_required":21,"host":0,"id":0,"kind":"body","nodes":21,"parent":0}]}
```

⇒ **派生图 `grad(loss)` 是 `#gpu` body（21 节点、`body_fact: gpu`），`step` 在设备上调用它、0 次传输**——正是程序注释要求"派生图继承主图的放置"那一条；`step_host`（作用域外那条路）留在 host、1 次传输，也是它该有的样子。

## `--devices cpu` 对照（证明设备数不是 host 数换名）

| 跑法 | `device` | `device kernels` | `run` |
|---|---|---|---|
| `--devices cpu` + 原文 | cpu | 0 | 1.43 ms |
| `--devices cpu` + 设备流水线 | cpu | 0 | 9.96 ms |
| **`--devices 0` + 设备流水线** | **cuda:0** | **14** | ~147 ms |

同一段代码、同一份流水线：cpu 上 0 个 kernel、9.96 ms；设备上 14 个 kernel、约 147 ms（其中 2 次编译 57.9 ms）。**数字不同、路径不同、结果相同**（两边都是 `[5.0, 7.0, 9.0]`）。

## 装与机

- 装：`D:\Projects\Camel-wt\fc-fetch\out\latest`，`Camel v0.2.50 (Build ddfbb9900d5e_promotion/130_776_gf555af72e1)`，`_g` 后 `f555af72e1`、无 `_dirty`，`RelWithDebInfo`，`dirty=false`、`dirtyCount=0`，`builtAt=2026-12-04T00:53:15Z`，`bin/camel` sha256 `004913a23676…`；树 `f555af72e1`（F_0800）干净检出，没新建树。
- 机：KOGLER-WORKSTATION，28 逻辑核，63.7 GB，Windows；`--gpu-info` = `{"device_count":1,"driver_version":13040,"nvrtc_version":"12.6","status":"available"}`。
- 负载：每跑前后各采一次 cpu，原文那组 0/0/0/4/3/0 %、设备流水线那组 0/6/2/1/0/6 %；机器基本空着，这是状态记录不是净窗声明。

## 这一页不写什么

- **不把 `--devices 0` + `std::profile` 的 0 kernel 当"设备不支持"**：那是流水线缺读者，程序自己报了 `TagHasNoReader`。
- **不改程序去凑设备**：程序、参考值、tag 都没动；变的只有流水线里把 tag 点名的那个遍放回去。
- **不拿 host 的 9.96 ms 与设备的 147 ms 说"设备更慢"**：设备那侧含 2 次编译 57.9 ms，且这是一次启动成本，不是稳态比值。

## 复现

```
set CAMEL_HOME=D:\Projects\Camel-wt\fc-fetch\out\latest
%CAMEL_HOME%\bin\camel.exe --devices 0 test\cases\gpu\nofallback\grad_expand.cml ^
    std::profile std::macro jit::compile tiles::compile std::fvm
%CAMEL_HOME%\bin\camel.exe --devices cpu test\cases\gpu\nofallback\grad_expand.cml ^
    std::profile std::macro jit::compile tiles::compile std::fvm
```

数据：`grad-expand.csv`（八行：原文×3、设备流水线×3、cpu 两条），`grad-expand.meta.json`（装/树/构建、命令取哪一页、设备名与 kernel 数、`max_abs` 怎么算、`TILES_` 原文、负载、未做之事）。