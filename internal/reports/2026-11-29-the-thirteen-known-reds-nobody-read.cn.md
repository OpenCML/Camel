# 13 条"已知的红"从 11 月某天起就没人再看见过

**性质**：只读审计（构建主机 `88zjwei`，`-Jobs 1`，`--tier all` 的计数不做整层跑）。未改 `exceptions.txt`、未改计划、未改 `src/`；工作树 `status 0`、`[TREE] clean`。
**一句话**：`internal/tools/gpu-plans.exceptions.txt` 里的 **13 条 = 9 条今天本来就读不到（真需要卡）+ 4 条今天就能读却没读 + 0 条已过期**；**13/13 都没有 `known_fail_ends_when`**，所以它们说不出"等到什么才算好"。（本页 2026-11-29 更正：原写"8 + 5"，手工跑 5 条后改为"9 + 4"，见 §三、§四。）

## 一、逐条

**先答格式**：`test/plans/gpu/` 里 **`known_fail_msg` 与 `known_fail_ends_when` 一个都没有**（`grep -n 'known_fail' test/plans/gpu` = 0 命中）。这 13 条的"known"记录只在 `internal/tools/gpu-plans.exceptions.txt` 的 `:: reason` 列（列头规则在 `:56-64`）——理由 ≠ 判据。

| # | 用例 | exceptions 行 | 记录的理由（事实上的 `known_fail_msg`） | 用例定义 / 断言 | 依赖哪一层 | 类 |
|---|---|---|---|---|---|---|
| 1–4 | `outlined_execution.{nvm,fvm,jit,prl}` | `:134-137` | `exact-output-diff:TILES-OUTLINED-10->TILES-OUTLINED-12` | `test/plans/gpu/tiles_regions.plan.toml:57-65`，断言 `:64` | **真设备**：`tiles::test_outline_gpu` 在 `--devices cpu` 下打 `TILES_OUTLINED 12`，随后 `DeviceNotSelected`（`region_execution.cml:6:14`） | (a) |
| 5–8 | `outlined_resident_execution.{nvm,fvm,jit,prl}` | `:138-141` | `exact-output-diff:TILES-OUTLINED-10->TILES-OUTLINED-5` | `:67-75`，断言 `:74` | **真设备**：`tiles::test_outline_resident` 打 `5` 后同样 `DeviceNotSelected`（`:4:12`） | (a) |
| 9–12 | `preferred_resident_execution.{nvm,fvm,jit,prl}` | `:142-145` | `exact-output-diff:TILES-OUTLINED-10->TILES-OUTLINED-5` | `:99-107`，断言 `:106` | **今天就能读**：`tiles::test_outline_preferred` 在 `--devices cpu` 下打 `5` + 全部期望数字，只有首行 `5≠10` | (b) |
| 13 | `resident_graph_transfers` | `:146` | `TILES-OUTLINED-5` | `:77-86`，断言 `:85`；用例内 `test/cases/modules/tiles/resident_graph.py:20-22` | **需要卡（只因 fallback）**：`std::jgir` 是 translation pass，图被交给 `std::run` 执行 ⇒ `--devices cpu` 下 **exit 1 `DeviceNotSelected`（但 2922 行 GIR 照打）**；末尾加 `std::nop` 则 **exit 0** | (a) |

## 二、13/13 说不出"等到什么"

这一条比"红了十三条"更值钱：**一个写不出删除判据的 mark，就是掩埋**。这 13 条各有一份理由（`:: reason` 列，2026-11-18 与 2026-11-20 两次重读过，见 `exceptions:66-73`、`:81-95`），但**没有一条写着"什么出现时它可以被删"**。可以对照的是别处的写法：`test/plans/feat/compile/stated_extents.plan.toml:55` 用 `known_fail_ends_when = { prints = … }`，`test/plans/feat/compile/transforms.plan.toml:2207` 用 `known_fail_ends_when = { passes = … }`——两种形都在，只是 `gpu/` 下一条也没用。

## 三、那 4 条被挡住的原因不是它们自己的依赖

`test/plans/gpu/tiles_regions.plan.toml:10-11` 是**整份计划的默认**：

```toml
[defaults]
cuda_free_device = true
```

runner 的原话（单跑一条，(b) 类）：

```
[SKIP] preferred_resident_execution.nvm
    [INFO] no idle CUDA device: all 8 cards on this host are held by another process (memory.used >= 1024 MiB each):
    card 0 24116/24576 MiB, card 1 23740/24576 MiB, card 2 23812/24576 MiB, card 3 23380/24576 MiB,
    card 4 23380/24576 MiB, card 5 24117/24576 MiB, card 6 18417/24576 MiB, card 7 2867/24576 MiB.
    The test needs a card of its own, so it is skipped rather than run on a card it would have to share
[SUMMARY] total: 1, pass: 0, fail: 0, skip: 1
```

**这句读数的意义**：8 张卡确实被别的进程占着（不是"没有卡"的假象），所以 **119 条 skip 是合法的"宿主忙"**，不是事故。**（b）类那 4 条却是另一种情况**：它们各自的判据不需要卡，是计划级的默认把它们一起挡住了。**而第 5 条（`resident_graph_transfers`）挡对了**：它确实要卡，只是要得不深——要卡的是 fallback 的执行，不是判据（见 §四）。

**skip 的用例没有 `meta.json`**（`test/results/log/*/skip/gpu.tiles_regions/` 下没有它的目录）——skip 不是失败，这也是"跳过不是绿"的另一面：它连一条 `failures[]` 都不产生。

## 四、`--devices cpu` 的单跑原文（(b) 类）

`preferred_resident_execution.nvm` 的用例命令，把设备隐藏：

```
$ camel --devices cpu test/cases/modules/tiles/region_execution.cml tiles::test_outline_preferred std::nvm
TILES_OUTLINED 5
364.0
84.0
42.0 364.0
21.0
84.0
```

与 `tiles_regions.plan.toml:106` 的 `expect_stdout_exact` **逐行相同，只有首行 `5` 对 `10`**——正是 `exceptions:142-145` 记的理由。⇒ 这条**今天就能读到它的红**，挡住它的不是设备，是那道门。

`resident_graph_transfers` 不是这样（2026-11-29 手工跑更正）：按计划原样跑，它内部那条命令撞的是 `CUDA_ERROR_OUT_OF_MEMORY`（卡被别人占）；**加 `--devices cpu` 后 exit 1**——`DeviceNotSelected`，但 **2922 行 / 70247 B 的 GIR 文档照打**（sha256 前 16 位 `0ab65af0c5fa39f6`）。原因：`std::jgir` 是 translation pass，图被交给后面的 fallback `std::run` 执行。**无卡 + 末尾加 `std::nop` ⇒ exit 0、2922 行、stderr 0 行**。⇒ **它需要卡是 fallback 执行的需要，不是判据的需要**——所以它落在 (a)，而不是 (b)。

## 五、过期的是期望的 10，不是这张清单

今天量的三个计数与文件记的完全一致：`test_outline_gpu` → **12**（文件 `:134-137` 记 `->12`）、`test_outline_resident` → **5**、`test_outline_preferred` → **5**（`:138-145` 记 `->5`）。所以"理由仍成立"是读数，不是推断。

而 `exceptions:124-133` 自己写着：**10 不是任何一种配置的数（设备 12、resident 5）**。⇒ **过期的是用例里那个期望的 `10`，不是这 13 条清单**。改期望值是作者的决定，本页只陈述，不裁决。

## 六、判词

> **这 13 条里 9 条今天本来就读不到（真需要卡；其中 8 条是判据要卡、1 条只因 fallback 要卡）、4 条今天就能读却没读、0 条已过期。**

两句附加事实：①**13/13 没有 `known_fail_ends_when`**；②那 4 条被挡的原因是 `tiles_regions.plan.toml:10-11` 的计划级 `cuda_free_device = true`，**不是它们各自的依赖**——各自只要一个 `--devices cpu` 就能在无卡宿主上判。**门宽不只是多挡，也可能挡对了**：第 5 条确实要卡，只是要得不深。

两个问题页：`2026-11-29-should-a-plan-wide-cuda-free-device-gate-hide-five-tests-that-need-no-card.cn.md`、`2026-11-29-should-every-known-red-carry-what-ends-it-thirteen-do-not.cn.md`。

## 来源

- 清单：`internal/tools/gpu-plans.exceptions.txt:134-146`（13 条），理由列规则 `:56-64`。
- 计划：`test/plans/gpu/tiles_regions.plan.toml`（`:10-11` 默认、`:57-107` 用例）。
- 单跑：`node scripts/test.js --jobs=1 --entry=preferred_resident_execution.nvm test/plans/gpu/tiles_regions.plan.toml`（只有 `=` 形式可用；空格形式会把值当 target）；手跑 `--devices cpu` 五条（2026-11-29，四条 `preferred_resident_execution.*` + `resident_graph_transfers` 及其 `std::nop` 对照）。
- 树：`lane/order-bearing-terms @ adb697da1726d1b298ee51ee82fc72c39fd96409`，二进制 `built 2026-11-29T16:44:39+08:00`，取数时 load 67–74（所以本页不做任何耗时结论）。