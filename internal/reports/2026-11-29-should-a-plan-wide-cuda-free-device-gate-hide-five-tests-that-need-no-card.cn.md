# 计划级的 `cuda_free_device` 该不该把 5 条不需要卡的用例一起挡住

**更正（2026-11-29）**：本文标题与文件名里的 `five` 实为 `four`：`resident_graph_transfers` 需要一张卡（fallback 执行的需要，不是判据的需要）；文件名保留以免断链。

**性质**：问题页（不裁决，带默认）。读数全部来自 `2026-11-29-the-thirteen-known-reds-nobody-read.cn.md`；本页不重复表，只陈述分歧点与选项。未改计划、未改 `internal/tools/gpu-plans.exceptions.txt`、未改 `src/`。

## 卡在哪

```
⇒ ① `test/plans/gpu/tiles_regions.plan.toml:10-11` 对整份计划声明了 `cuda_free_device = true`
⇒ ② 于是 13 条 red 全部向 runner 要"一张空闲卡"，而宿主 8 张卡都被别的进程占着
   ⇒ runner: `no idle CUDA device: all 8 cards on this host are held by another process … it is skipped rather than run on a card it would have to share`
⇒ ③ 但其中 5 条的判据不需要卡：
     `preferred_resident_execution.{nvm,fvm,jit,prl}` —— `--devices cpu` 下数字全对，只有首行 `5≠10`
     `resident_graph_transfers` —— `--devices cpu` 下打 `TILES-OUTLINED 5` + 完整 GIR，断言红在同一个理由上
⇒ ④ 于是这 5 条被判成了"读不到"，而它们其实只是"门比需要宽"
```

**一句话**：**门比需要宽，就等于把可判的东西判成不可判。**

## 两个选项

**(i) 改到条目级（默认）**
把这 5 条从计划级默认里摘出来：条目上写 `cuda_free_device = false`（或干脆在 `args` 里加 `--devices cpu`），另外 8 条保持"要空闲卡"。
- 好处：门与需要对齐；这 5 条在同一台无卡（或有卡但被占）的宿主上**今天就能读**，`:: reason` 里的理由会如实打印。
- 代价：计划里多两处例外；以后新增用例要自己判"要不要卡"，不能靠默认一刀切。

**(ii) 保持计划级，给这 5 条加显式标记**
条目上加 `needs_cuda = false` 之类，让 runner 在读计划时就知道"这条不要卡"。
- 好处：默认仍然一刀切，例外只有一行。
- 代价：**要新增一个计划字段**（`test/tools/run-tests.mjs` 的字段表 `:102` 一带、`docs/test-plans.md:1046` 一带），等于为 5 条用例扩一个测试计划方言；今晚没有第二个计划有这个需要。

## 默认 (i) 的理由

1. **这条不是"要不要放宽门"**，是"门的高度写错了单位"：`cuda_free_device` 是**用例的属性**，被写成了**计划的属性**，于是 8 条真需要卡的连累了 5 条不需要的。
2. **改动面最小**：条目级 `cuda_free_device = false` 是现成字段（`test/tools/run-tests.mjs:102` 认识的字段之一），不动方言、不动 runner。
3. **它立刻产生读数**：这 5 条会从 `skip` 变成 `fail`/`pass`，`exceptions.txt` 里那 5 行的理由是否还成立，从此由**每次 gate 的读数**回答，而不是由"没人看得见"回答。

## 不在这页解决的事

- **期望值 `10` 要不要改**：`tiles_regions.plan.toml:124-133` 写着"10 不是任何一种配置的数（设备 12、resident 5）"。改它是作者的决定，本页不提。
- **那 8 条真需要卡的**：宿主没有空闲卡时仍然 skip，这是合法的资源条件，不需要改。
- **改测试计划属元层**：本页写给作者/决策者，不由实现车道动手。

## 来源

- `test/plans/gpu/tiles_regions.plan.toml:10-11`（计划级默认）、`:57-107`（用例）。
- `test/tools/run-tests.mjs:102`（`cuda_free_device` 字段）、`:2326-2338`（一次性的卡片选择）。
- `docs/test-plans.md:1046`、`:1849`（"a plan that needs a card declares `cuda_free_device = true`"）。
- 读数：`internal/reports/2026-11-29-the-thirteen-known-reds-nobody-read.cn.md` 第三、四节。