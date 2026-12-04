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

- 2026-12-03 18:45（协调者） **`11d9d819a5` 换底后读数落定：`new=0`**，`[SUMMARY] total: 8083, pass: 4888, fail: 0, skip: 3195`，树 `9dab2468c1` `dirty=0`、`base=origin/integration`，`Lane-Reading: camel-read/11d9d819a5…`；`OpCode::FILL → CONSTRUCT` 改名那笔（`628fe63ffa`）已被这次 826 对象整树重建排除；`1e9c53417e` 作废。
- 合并位合并时被**守卫棘轮**挡：`check-operator-uri-literals` 384 → 389（+5，`NEW FINDING`），退回 `lane-editview-a` 修。5 处是这条枝自己的 jit 提交写的（`":op/ltod"`、`":op/idx_arr"`、`":op/set_index"`、`":op/set_index_in_place"`，在 `x64_backend.cpp:267/821/822/823` 与 `trampoline.cpp:727`），改法：放进 `camel/core/operator_table.h` 的 `camel::core::uri` 命名空间（旁有 6 个同款常量），查表调用与判据一字未动、未抬基线未签字绕过。换底后尖 `23b1bde89e66`，`check-operator-uri-literals` 回到 384。
- 待办：`camel-for-ai.mjs --check` 的 `stdlib-signatures` 要在**构建后重生成**（工作站没有该树的 install），不为这一条单独起构建。

## 2026-12-04 夜：`lane/core-jit-classb-rebase` 判删（协调者）

- 2026-12-04 21:15（协调者） **判删**（决策者 `D-288` ④）：标签 **`archive/core-jit-classb-rebase-d8852134`**（尖端 `d885213480`）。**理由不是“没人要”**：那一笔 `d885213480` 把 `jit:exec` 改成“没有机器码就回放原图、删掉拒绝”，**与已裁定的 `jit:exec` 契约正相反**（跑机器码，或拒绝；不在解释器上回放）。枝上另 6 笔已等价在尖上（`git cherry` 全减号）。**要续这个方向，从这个标签换底重开，别在这条枝上续。**
