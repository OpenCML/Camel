# `TILES-1` 在尖上重读：未标 `#gpu` 的 `run_steps` 整支留在 host，冷步与原装同档

**一句话**：Tiles 第二批（`bf5c66c14b`）合入后，同一支 `c2_timed.cml`（`batch=100`、1 步、无 warmup）在尖上的**冷步中位 667.0 ms**，旧装（`4352709cc4`，12-03 那轮用的同一枚）在同一窗口**671.6 ms**——**两装交替五对，差 0.7 %，在噪声内**；放置上看得见第二批的行为：**`run_steps` 这一支未标 `#gpu` 的代码整支留在 host**，设备侧只剩 `logits`/`logits.fwd`/`logits.pb`/`grad(loss)`/`update_model`/`initial_state`。

## 同尺对照（这是本页的主表）

同一支程序、同一把尺（冷起、1 个计时步、0 warmup、`batch=100`、`lr=0.001`、数据集仍是 `tmp/test/c2-a7-preliminary-20261203`）、**两装交替**、同一窗口（`load` 66–72 %）：

| 对 | 旧装 (ms) | 新装 (ms) | 新/旧 |
|---|---|---|---|
| 1 | 710.6726 | 868.8944 | 1.223 |
| 2 | 653.3935 | 652.8303 | 0.999 |
| 3 | 671.5995 | 649.9423 | 0.968 |
| 4 | 654.6881 | 667.0140 | 1.019 |
| 5 | 803.2997 | 782.6155 | 0.974 |
| **中位** | **671.5995** | **667.0140** | **0.993** |

- 旧装：`Camel v0.2.50 (Build a8227a1a65cb_promotion/129_1246_g4352709cc4)`（`G:\Camel-validation\tiles-freeze-integration-5fd00c49\out\latest`）。
- 新装：`Camel v0.2.50 (Build 87d563b6d909_promotion/130_1212_g3088b5adeb)`，`bin/camel.exe` sha256 前 16 **`23a312c20ce10d34`**、`libs/libcamel.dll` 前 16 `7c2a92d79fd58393`，树 `3088b5adeb (clean)`。
- **不写"回退 48 %"**：先前那次 593.7 ms 的冷步是在 `load` 34–58 % 的另一个窗口上取的，旧 csv 里 395.6–432.5 那一档（12-03、装 `5fd00c49`、更静的窗）**又是第三档**；三档不可拼。**同尺对照的答案是"差在噪声内"。**

## 放置原文（新装）

```
TILES_PLACEMENT {"body":"host","body_fact":"","gpu":0,"gpu_required":0,"graph":"run_steps","host":63,"nodes":63,"regions":[]}
TILES_RESIDENCY {"blocks":{"device":0,"host":63},"body":"host","calls":[{"callee":"initial_state","callee_at":"device","caller":"host","transfers":1},{"callee":"run_steps","callee_at":"host","transfers":0}],"crossings":[],"downloads":0,"graph":"run_steps","per_round":0,"uploads":0}
TILES_PLACEMENT {"body":"gpu-required","body_fact":"gpu","gpu":0,"gpu_required":15,"graph":"logits","host":0,"nodes":15,"regions":[{"fact":"gpu","gpu_required":15,"host":0,"id":0,"kind":"body","nodes":15,"parent":0}]}
TILES_PLACEMENT {"body":"gpu-required","body_fact":"gpu","gpu":0,"gpu_required":29,"graph":"grad(loss)","host":0,"nodes":29,"regions":[]}
TILES_PLACEMENT_FALLBACK {"graph":"run_steps","operand":3,"operator":":op/slice_sub","placement":"host","reason":"runtime_shape_dependency"}
```

- **`run_steps` 整支 host（63 个节点、0 个设备块）**：这就是第二批"未标 `#gpu` 的代码不再发设备"在读数里的样子；设备侧只剩标了 `#gpu` 的那几支。
- **一条回退照实留着**：`run_steps` 的 `:op/slice_sub` 因为 `runtime_shape_dependency` 判到 host——**不是缺陷，是这一条要按运行期形状定**，页里不把它写成"又一个放置错"。
- **没有取到的**：`audited_h2d_bytes` / `audited_d2h_bytes` / `audited_waits` 三个计数要那支已经不在的审计脚本（见 `../../../tiles-c2-standard-b100-20261203-225936.meta.json` 的 `raw` 一条），本轮**没取**；`TILES_*` 与墙钟是这一轮的全部。

## 复跑

```
camel --devices 0 -t 1 --timeit std::fvm/1 \
  --arg data=<data dir> --arg steps=1 --arg warmup=0 --arg batch=100 --arg lr=0.001 \
  --arg checkpoint=<fresh dir> \
  benchmarks/cc/readings/tiles-c2-standard-b100-20261203-225936/c2_timed.cml \
  std::macro tiles::compile std::fvm
```

- 每跑一次换一个新的 `checkpoint` 目录（旧装与新装各自换），两个装**逐对交替**，不要一个装跑完再跑另一个。
- 数据：`tiles-b100-cold-pairs.csv`（5 对原值 + 中位）；`TILES_*` 原文取自同一命令的 stderr（`TILES_PLACEMENT` / `TILES_RESIDENCY` 在默认日志级就打印）。
- 窗口：工作站、`load` 66–72 %，**非静窗**；只说"同尺同窗两装并排"，不说跨窗比较。