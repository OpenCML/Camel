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
