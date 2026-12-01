# 2026-12-02 夜班记录：合进尖的八辆车、三个窗口、四处翻案

本页只记这一班**发生了什么、以什么读数收尾、哪些还不能引用**。逐项的证据页在
`internal/reports/2026-12-02-*.cn.md`；本页是索引与判词。

**上一版（00:00 版）整篇存档**：`internal/reports/2026-12-02-overnight-0000.cn.md`
（冻结前十项缺陷、SSA、整层读数、21:00–23:50 的批次记录都在那里；本页只写本班与它不同的部分）。

## 0. 一句话

**尖从 `96ab2e3d40` 走到 `61b20a1880`，八辆车道成批落地（车 9、10 在验）；三个工作站窗口拿到
48 + 12 + 30 个无污染格；四处此前的判断被读数推翻（`race.fastest`、fold 草稿视图、
`cpp` 启动 4 ms、`-tier fast` 本地跑）；两处工具被两条车道同时写坏/掩盖（`pairs.ps1`、
`phases.mjs`）；`fold` 的 2.5× 与 prl 的窗口数**仍未拿到**。**

## 1. 合进 integration 的车（按合入顺序）

| # | 枝 | 内容 | 合并提交 |
|---|---|---|---|
| 1 | `prl-parallel-nested-subflow` | 嵌套 subflow 的 `prl` 路径 | 早于本班 |
| 2 | `jit-array-inline` | `len` 成为一条指令 | `88949010c6` |
| 3 | `pass-as-function-deep-recursion-v2` | 长链按栈用量拒绝、不按计数 | `3e905f699d` |
| 4 | `cc-eval-perf-e-size-mlp`（`-v2`） | 一个 MLP 训练程序、六个宽度、`cpp` 列按设计留空 | `1ba775edbc` |
| 5 | `perf-fold-quadratic` | `is_written_slot` 改成 O(1) 表 | `865178d7ea` |
| 6 | `cc-eval-perf-bounds`（`-v2`） | `bound = T₁ ÷ T_serial`，一律取程序自报的 span | `25fca1f619` |
| 7 | `perf-region-port-orphans` | 内联拼接清掉无人读的孤立端口 | `c7e50cc9c3` |
| 8 | `cc-eval-runtime-cost-kit` | 五件量具，三种合规口径 | `9394d2717f` |
| 9 | `concurrency-race-fastest` | 行为锁定用例（验中） | — |
| 10 | `cc-eval-startup-threepart` | 启动段量具 + `cpp` 三段量具 | 待合 |

车 4/6/8 都是同一形状：**往 `benchmarks/cc/paper-data/` 加 `.cml` ⇒ AST 记录必然缺行**
（`frontend.ast_record_changed` 判 `missing`）。合并位先预检、再用
`check.py snapshot --update --only <glob>` 补，行的集合差可逐行核对（车 6 的 `+5/−1+1`、
车 8 的 `+2`）。

## 2. E3 逐遍数（可复算，方法 = `e3_loc.py`）

在尖 `a7dfddbdc9` 上按归档自己的方法复算，逐遍：

| 阶段 | Camel 侧 | 原生侧 |
|---|---|---|
| cse | 57 → 131 | 102 → 120 |
| dce | 26 → 28 | 81 → 79 |
| fold | 47 → 52 | 423 → 323 |

**两条使用限制（写进论文页）**：

1. fold 的 323 与归档的 423 **不可直接相减**：归档区间绑在旧路径
   `src/passes/opt/generic/generic.cpp`，当尖已移到 `src/stdlib/std/cxx/opt/generic/generic.cpp`
   并重排。要比重必须先按 `e3_loc.py:18-19/:32-39` 的锚点逐 part 重新锚定，且
   `algebraic`、`inlining` 两个新段**单列**。
2. cse 的 57 → 131 不是"长出来的"：当尖的 cse 段本身就是 57–307 = 251 行的区段。

规模：`opt.cml` 729 行；`generic.cpp` 2304 行；stages 合计 1310 行 / 全文 1706 行代码，
另有 396 行未归入任何阶段的 helper。

## 3. 四个窗口（工作站，绑核 + 高性能 + 逐格负载）

| 段 | 内容 | 格 / run | 结论 |
|---|---|---|---|
| 1 | 区间制 `opt=0/1` × 四后端 | 48 / 144 | 全部 `same`；逐格负载最大 24%（6.7 线程） |
| 2 | W4 的 C0–C3 端到端 | 12 / 120 | `exit 0 × 120`；负载最大 34%（9.5 线程） |
| 3 | `perf-cores` 六腿（`fvm -t 1`、`prl -t 1/2/4/8/16`） | 30 / 150 | 0 失败；每格给中位/min/max |
| 5 | `nvm` 列 | **未成** | 单格 `a1 std::nvm` 302 s 单核 100% 后被停，见 §5 |

**段 2 的比率**（端到端，只引中位）：`C1 monte_carlo` 的 `T_S/T_1` = **1.67×**；
C0/C2/C3 分别为 0.97× / 0.97× / 0.93×（短跑，启动占大头）。
**端到端口径与区间制不可互换**；这 12 格是 W4 的 C0–C3，**不是** `local-rewrite.csv` 那张
RQ2 消融表。

## 4. 四处翻案（本班最贵的读数）

1. **`race.fastest` 不是"慢臂总是赢"的缺陷**：非递归慢臂下 `-t 8` 连续 5 次取到快臂（987 ms）、
   `-t 1` 连续 5 次取到第一轮（1.12e12 ns）。此前 12 次以上"慢臂总赢"全部来自**静默降级**：
   程序写的 `race` 在轮足迹为 `unnamed`（递归调用）或 `writes` 时被改写成有序 `LOOP`，
   且**设计上不报警告**（`builder_control.cpp:3184-3192`："Nothing is reported: the shape
   changes, the meaning does not"）。决策者裁：`writes` 这一支**记成设计**；`unnamed` 这一支是
   **资源推断在递归上过保守**，冻结前在 `builder_resources.cpp` 的 `reach` 里对同一强连通分量
   取不动点，修好后 `fib` 应当落 `EACH[fastest]`。
2. **"草稿视图读到旧值"是误读**：探针显示 `constant_inputs 0→1`，剩下的 `opers: 1` 是
   **锚定节点**（`anchor=true`，`opt.cml:384-386` 明写 `replace` 拒绝锚定节点），
   `foldable = !is_anchor && !is_written_slot` ⇒ 新建草稿读到的字段逐字相同。**没有草稿视图缺陷。**
3. **`cpp` 的启动不是 4–6 ms**：那只是第三段（`main` 体之外）。三段合计 **2.97 s（plain）/
   3.42 s（opt）**，其中 g++ 编译 **2.9–3.9 s**、翻译 34–390 ms。凡写"`cpp` 启动 4–6 ms"或拿它
   跟 `fvm`/`jit` 比启动的句子都要改。
4. **本地跑测试会把计时窗打掉**：`lane/each-body-void-diag` 的树在**工作站**上跑了
   `run-tests.mjs --tier fast`，`perf-e-size` 的守卫报 `another camel.exe appeared` 并中止。
   铁律 22 的界是"窗口内不跑别的"，**不是**"低于 20 线程算干净"。

## 5. 还没拿到的数（必须继续追）

- **`fold` 的 2.5×**：`is_written_slot` 的 O(1) 表已合（3.88× → **3.14×**），worklist 两版实测
  **更慢**（换基后仍慢 2.4×–31.8×）：代价不在轮数，而在 `users()` 在草稿上是线性的。
  已授权把 `users` 做成 O(度数)（`fold_pass` 的前提），仍不过 2.5× 就如实报"压不过"。
  途中挖到一处真缺陷：**草稿上没有判活查询**，`kind`/`inputs`/`users` 对已折掉的节点一律抛
  `the node is not in its graph`；已加 `alive(n)`（只加不改、`kind` 语义未动）。
- **`prl` 的窗口数**：本窗口按同一次构建、记 sha、两个分母（`fvm -t 1` 与 `nvm -t 1`）量；
  `1.9×` 无出处，**不引**；`len` 那条指令（`2b789d691c`）改了分母，跨它前后的比值不可比。
- **`perf-e-size` 的六档**：D1（`n=1024`）与 D3（`n=64`）是论文点，本班被外来负载中止一次
  （04:34–04:35 那两行 `1024/nvm` 作废：40.09 s 与 45.91 s 自差 14.5%，就是污染的样子）。
  重排后只保这两档（18 次），其余四档标 `not_measured`；**本页写作时该重跑尚未落数**，
  D1/D3 的中位与 spread 见后续页。另记一条口径：**pytorch 行不适用 Camel 的 `wall≈seg` 规则**
  （python 的 wall 含解释器启动 + `import torch`，约 1.5–2 s），pytorch 行只查 `rc`、BENCH 行与负载。
- **段 5 的 `nvm` 列**：`a1 --arg n=42 std::nvm` 单格 302 s 单核 100%，先做单格分桶诊断
  （`startup / frontend / std::opt / std::nvm / 其余 d0` + `total_ns`），再决定是否把 `n` 降到 32。

## 6. 事故与判词（写给下一个班）

1. **两条车道共写一个脚本**：`pairs.ps1` 从 149 行被扩到 192 行时写了 4 处
   `$cells += (if …)` —— PowerShell 里括号包 `if` 不是合法表达式，段 3 一起跑就抛错、白跑 75 s。
   现在 `pairs.ps1` 归窗口车道，prl 用 `pairs-prl.ps1`/`analyze-prl.ps1` 副本。
2. **量具污染量具**：窗口车道的 28 核逐进程 `Get-Counter` 把 `WmiPrvSE` 顶到 56–61%，它把窗口读成
   66% 并当成"别的车道在压"。改成单次 `_Total` 后是 14.9–37.7%（7.6 线程）⇒ **段 1/2/3 的
   "0 格脏"成立**，那个 66% 是假的。
3. **共享目录的 helper 会消失**：`D:\Temp\w1-rq1-v2\phases.mjs` 被别的车道移走，
   `run_cell.ps1` 的取相位会**静默返回 `NA`**。现在驱动启动先验 helper、`NA` 就地判
   `incomparable`、自解 JSON 的驱动不再依赖它。
4. **流水线缓冲**：`seg5.log` 0 字节不是"没跑"，是 `pwsh -Command` 重定向没刷 + 卡在 gate 循环。
   现在每格每步 `Add-Content`，gate 失败也留行。

## 7. 纸面可引 / 不可引

**可引**：E3 逐遍数（带方法与两条限制）；`bound = T₁ ÷ T_serial` 的定义与五程序；
段 1 的 48 格、段 2 的 12 格、段 3 的 30 格（各自带 provenance 与负载行）；
`cpp` 三段之和；`fold` 的 3.88× → 3.14×（**只作"改了索引之后的变化"，不作"平方已消除"**）。

**不可引**：任何"`cpp` 启动 4–6 ms"；任何跨 `2b789d691c` 的 prl 比值；任何没带树 sha 的 prl 比值；
"1.9×"；"Lang 规则替代了 6,719 行 C++"；`saturate` 与 `vmap` 的可引性（只有 2 个库可引）。