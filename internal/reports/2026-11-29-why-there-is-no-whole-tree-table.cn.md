# 今天没有全量表：四次全量起跑都在 1169 例处冻结

2026-11-29 22:30，all 层（`test/plans`，16341 例，481 个计划文件）今天**没有一张可用的全量表**。这一页记的是"没有"这件事本身：起了几次、每次停在哪儿、停的时候机器在做什么、以及下一次该在什么条件下起。**页里没有一个数是由一次完整运行产出的**，所以本页不做红名单比较、不写 `total/pass/fail`，只写冻结的证据。

## ① 四次起跑，四次冻结在同一处

| # | 起跑 | 尖 | 请求宽度 | 实际宽度 | 结果 | 冻结位置 |
|---|---|---|---|---|---|---|
| 1 | 18:40 | `65e5af6fc4` | 3 | 1 | pass 1166 / fail 3 | 1166 例 |
| 2 | 20:56 | `ea778b18ec` | 8 | **1**（池 `free=0`） | pass 1167 / fail 2（`meta=1169`） | 46 个计划、1167 例 |
| 3 | 21:19 | `ea778b18ec` | 8 | **1**（`take-up-to 8` 只拿到 1） | pass 1167 / fail 2（`meta=1169`） | 同 2 |
| 4 | 21:38 | `ea778b18ec` | 8 | **6**（`free=5`） | 1169 `meta`，此后 40 s 不动 | 同 2 |
| 5 | 21:52 | `ea778b18ec` | 8 | **8** | pass 1167 / fail 2，`plans=46`；21:57→22:20 **23 分钟未动** | 同 2 |

四次停下来的位置**逐字相同**：计划序列走到 `feat.opt.fold_warning`，其前三个用例
`constant_fault_untaken.default` / `.fold` / `.fold_simplify_fvm` 全 PASS，第四个用例
`constant_fault_untaken.simplify_jit` 之后没有任何一条结果落盘。
这一条用例的前置是 `skip_unless = ["node", "test/tools/have-native-jit.mjs"]`，而那个探针
**自己会起一个 `camel`**（`test/tools/have-native-jit.mjs:58`：
`spawnSync(<CAMEL_HOME>/bin/camel, ['-vv', program, 'std::jit'])`）。**这是位置的事实，不是原因**。

## ② 冻结时机器在做什么（进程树原文）

第 4 次冻结期间连续三次采样，runner 的子树里持续出现：

```
node test/tools/child-cpu.mjs -- out/latest/bin/camel.real --gc-check poison test/cases/consistency/attempt/many.cml std::nvm
node test/tools/child-cpu.mjs -- out/latest/bin/camel.real --gc-check poison test/cases/consistency/attempt/nested.cml std::cxx::inline std::opt std::fvm
```

PID 持续递增（`997046 → 1009768 → 1021381`），每个子进程 `etime 00:00`、`0.0% CPU`；
而同一时间内运行目录里的 `meta.json` 数**固定为 1169**、`transcript.txt` 大小不变。

**这里必须写明两条反面证据**：

1. 19:25→20:05 那一轮（`65e5af6fc484`）8 宽跑完了 16336 例，中途也**停在 1169 例附近很久**。
2. 22:40 那次晋级读数（`d807855d1117`，8 宽，快层 10030 例）在 `pass=1141` 处**停了约四分钟**
   （`22:42:20` 到 `22:46` 日志与结果目录都没动），随后**自己恢复**，`[SUMMARY] total: 10030,
   pass: 9956, fail: 9, skip: 30`、`wall 426 s` 跑完。同一处 `opt.fold_warning` 的前三个用例
   已经 PASS、第四个 `constant_fault_untaken.simplify_jit` 没有记录——**和本页①里 all 层停下的位置完全相同**。

所以"冻结在 1141/1169 例"**不足以判定死锁**——它也可能是结果延后落盘、或某个计划在等一件
比四分钟更长的事。本页因此把这件事记作**冻结（成因未定）**，而不是"死锁"或"卡死"。
**根因不在这里判**：本页只交付证据（位置、进程树、结果计数、两次自愈），
**根因由决策者的子代理去查**，本页的判断到此为止。

## ③ 宿主当时的状态（读数，不是判断）

- 令牌池 `size=24`：多次采样为 `inUse=24 free=0`，持有者轮换在
  `merge-seat-1`、`prl-step3`、`backend-speed`、`waits-handed` 四条车道之间；
  只有 21:38 与 21:52 两次起跑时 `free` 曾到 5 与 15。
- `[load]`：`50.1`（20:56 起跑）、`64.77`（21:38 起跑）、`34.9`（21:50 单项测量）。
- 第 1、2、3 次的实际宽度都是 1：`host-tokens: running at 1 of 8 worker(s)` /
  `[INFO] tier: all, tests: 16341, jobs: 1`。

## ④ 一个附带的测量：一层包装要多少毫秒

同一台机器、同一个最小用例（`test/cases/smoke/core/fib10_pipeline.cml`）、每种 20 次、
单位毫秒（中位 / 最小 / 最大）：

| 启动形状 | 中位 | 最小 | 最大 |
|---|---|---|---|
| `camel hello std::nvm` | 48 | 41 | 100 |
| `node test/tools/child-cpu.mjs -- camel …` | 90 | 73 | 156 |
| `bash internal/tools/host-case.sh camel …`（池未配置） | 48 | 42 | 87 |
| 两层都套（同上，池未配置） | 94 | 85 | 150 |
| `host-case.sh camel …`（`CAMEL_TOKEN_DIR` 池开着） | 129 | 106 | **90006**（20 次里 1 次触到 90 s 封顶） |
| 两层都套 + 池开着 | 174 | 143 | 263 |

**node 包装约 +42 ms；取令牌那一层在池满时约 +81 ms，且池空时不是固定开销而是无限等待**
（那一次 90 s 封顶就是"等一个不来的令牌"）。这一节与①的关系只是量级上的：一例多 80–170 ms，
16341 例就是 22–46 分钟，**这不是冻结的解释**，只是同一台机器上的另一项开销。

## ⑤ 下一次什么时候起

- **`free ≥ 8` 才起整层**（守候每 45 s 探 `host-tokens show` 的 `free`）；`free<8` 时不起、
  报一行"等池子"去做别的活。
- **整层读数不是晋级门**（`D-1129-012`）：晋级走 `--from-batch`，复用合并位那批快层读数，
  不占整层。
- 冻结再次出现时，先看运行目录 `meta.json` 的增长率与 `summary.json` 是否出现，
  **不要按 transcript 冻结就判死**——19:25 那一轮就是冻着跑完的。

## ⑥ 这一页没有覆盖面

全量读数的用途是**名字**（哪些计划红）与**红按层**；今天的名字全部来自 19:25→20:05 那一轮
（`65e5af6fc484`：`total 16336 / pass 16072 / fail 63 / skip 164 / known 37`）与
17:26 那一轮（`9ac769731d`，68 条红）。今天的 all 层**没有任何新名字**，
所以**今天不存在"新增红"这一项**——不是"没有新增"，是**没有读数**。

一句话：**一张 31 小时前的全量表比一张空表更能骗人；今天这张是空的，原因写在上面，不写成"绿"。**