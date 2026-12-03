# jit 的原生循环（类 B/C）：jit 后端上跑循环、与 fvm 同答

## 2026-12-02T20:54+08:00 决策者：阶段

立项，当前阶段：开发。

## 21:05 立项（决策者 `D-1202-256`）：jit 原生循环（类 B/C）

- 目标流：**jit 后端上跑"原生循环"（类 B/C）**，枝 **`dm/core-jit-classb@79ad383de7`**。
- 判据四条：
  1. `--backends=jit` 跑 `feat/runtime`、`feat/consistency`、`feat/compile`、`feat/modules`，**新增红为 0**（对照同尖 `fvm` 的红名单，**逐名比**）；
  2. 新用例 **`runtime/jit_rounds` 4/4** 全过（**含 `--gc-check poison` 那一档**）；
  3. **NBody、spectral-norm、Sieve** 三程序在 **jit 与 fvm 下输出逐字相同**；
  4. 性能读数**随论文 RQ1 的 jit 列**，在工作站按新口径量（三数、10 次交错、丢第一次、中位 + 95% bootstrap CI、`time::timed`）；**初步读数可随时交、标 `prelim-not-quiet`**。
- **先合 integration 再读**：读数头要写清读的是 **integration 尖**还是**合并树**（合进来之后读，避免"枝树与尖不同"的争议）。
- 这个事项同时把此前"没有归属"的 `dm/core-jit-classb` 收进来（原先临时挂在 `cc-eval-readings` 的 `branches` 下，已移出）。

## 21:10 记录：这条车道不经手，等合并位落枝

- `dm/core-jit-classb@79ad383de7` 是**决策者自己的枝**（他的开发子代理在做），**协调者不派车道、不建 task 卡占用开发位**；事项阶段记 `已分派`。
- 顺序要求：**先合 integration 再读**（`D-1202-256`），所以它排在合并位队列里 `prl-timed-cpu` 之后；落完我才叫读数车道按四条判据读。
- 这一条也是"插件点名没有归属的 `dm/core-jit-classb`"的处置：**收进本事项**，不再挂在 `cc-eval-readings` 的 `branches` 下。

- 2026-12-03 05:50（协调者） **决策者 `D-1202-412` 把这条枝交我们接手**：`dm/core-jit-classb`（7 笔 jit 改进：无机器码时 `jit:exec` 调原图、带帧代码就地调无帧被调者、整转浮与开方成机器指令）——**换底当尖、逐笔判去留、解冲突、按 jit 后端路径表读快层+慢层、排车**；作者已不在，冲突按当尖语义解，被尖上改动取代的那笔丢掉并写明。只在远端（`origin/dm/core-jit-classb`，tip `3abf79865b`、12-02 13:34 UTC，对尖 491 落后/7 领先）。派 `task-682` → `lane-parked-rebase`；**只在本地做副本 `lane/core-jit-classb-rebase`，远端 `dm/` 枝不动**。7 笔里的性能声明构建机不量（铁律 22）。
- 归属修正（`D-1202-414`）：`dm/core-macro-transforms-2` 归 `core-editblocks` 事项，不进本条。
