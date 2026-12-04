# `TILES-1` 重测版：同窗 20 对，两装中位 555.70 / 552.39 ms（比 0.994）

**一句话**：这是 `REMEASURE.md` #1 的重测版。旧版是**交替 5 对、`load` 66–72 %**；本版是**同一窗口 20 对交替**、装为尖 `3a7260a1d9`（Tiles 两笔之一：region plan 复用已编译形状）当刻的自建 Release。**中位 旧 555.70 / 新 552.39 ms，新/旧 = 0.994**——与旧版的 0.993 同向同量，**结论不变：差在噪声内**。

## 主表（20 对，逐对交替，同窗）

| 装 | 版本身份 | `bin/camel.exe` sha256 前 16 | 中位 |
|---|---|---|---|
| 旧 | `Camel v0.2.50 (Build a8227a1a65cb_promotion/129_1246_g4352709cc4)` | `9041e952a0c3ed86` | **555.70 ms** |
| 新 | `Camel v0.2.50 (Build f63136ad0a41_promotion/130_1303_g3a8643736f)` | `b062376e521ccff7` | **552.39 ms** |

- 尖 `3a8643736f`（含 `3a7260a1d9`）、`build configuration: Release`、`dirty=false`；窗口 `load` **17.9 % → 39.9 %**（同一窗口内先低后高，成对交替，故偏移对两装同时生效）。
- **20 对全部 `EXIT=0`**；均值 旧 568.25 / 新 548.61 ms；逐对比值范围 **0.690–1.119**，其中旧装两处离群（第 7 对 774.44、第 12 对 684.23），新装对应 534.34 / 565.48 —— **离群在旧装一侧，不是新装变慢**。
- 数据：`tiles-b100-20pairs.csv`（20 对原值 + 中位/均值）。

## 判读

- **新/旧 = 0.994（中位）、0.966（均值）**：新装不比旧装快，也不比旧装慢；**"回退"这个词不写**。
- 旧版那三个数（593.7 / 671.6 / `395.6–432.5`）本来就是**三个不同窗口**的档，本版把同窗这一档做到 20 对，仍只支持一句：**差在噪声内**。
- 放置原文与旧版一致：`run_steps` 整支 host（63 节点、0 设备块）、`logits`/`grad(loss)`/`initial_state`/`update_model` 是 `gpu-required`；一条 `TILES_PLACEMENT_FALLBACK`（`run_steps` 的 `:op/sub_slice`，`runtime_shape_dependency`→host）照实留着。

## 复跑

```
# 两装各一套，逐对交替，每跑一次换一个新的 checkpoint 目录
camel --devices 0 -t 1 --timeit std::fvm/1 \
  --arg data=<data dir> --arg steps=1 --arg warmup=0 --arg batch=100 --arg lr=0.001 \
  --arg checkpoint=<fresh dir> \
  benchmarks/cc/readings/tiles-c2-standard-b100-20261203-225936/c2_timed.cml \
  std::macro tiles::compile std::fvm
```

- 取数：`[timeit] 1/1 pass=std::fvm elapsed=<ms> ms`。
- 旧版（5 对、`load` 66–72 %）与本文并列，**标 `superseded`**：旧版中位 671.5995 / 667.0140，比 0.993。
- 变体口径：**本页这一版是重测版**（装 sha `b062376e521ccff7`、尖 `3a8643736f`、`load` 17.9→39.9 %、20 对、2026-12-04）。