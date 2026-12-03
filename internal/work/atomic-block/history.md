# 互斥资源修饰词与 atomic 块：竞争只出现在程序声明的地方

## 2026-12-03T05:47+08:00 决策者：阶段

立项，当前阶段：设计。

- 2026-12-03 06:20（协调者） **立项**（决策者 `D-1202-430`）：互斥资源修饰词与 atomic 块。原则已定——`design-principles` 的"竞争只会出现在程序声明的地方"，实现设计在 `docs/design/concurrency` 第 4 层。实现已在 `dm/access-atomic`（8 笔，基于 2600 笔之前，**当尖上一笔都没有**）。
  **处置**：**冻结前不做**（`12-04 12:00`）；**枝保留、不删**。**冻结后第一批**从当尖起新枝、逐笔搬这 8 笔并判去留；其中 **console 整行写那一笔**要与当尖 `io.cpp` 里的 stdout 互斥**合成一处定义**（不保留两份互为镜像的实现）。

- 2026-12-03 07:05（协调者） **插件两次点名"atomic-block 没人经手、当轮派车道"——判"冻结前不派"**。理由：决策者 12-02 已定"冻结前不做、枝 `dm/access-atomic` 保留"，事项 `owner = decision-maker`、`stage = 设计`。**派车的条件**（等他一句）：① 只读的现状核对（尖上 `io.cpp` 的 stdout 互斥在哪、`dm/access-atomic` 那 8 笔搬过来会碰哪几处），或 ② 整项解冻。默认不派；下次插件再点名，本条即判词。

- 2026-12-03 08:29（协调者） **现在不派车道**：本事项 `stage = 设计`、`owner = decision-maker`，判据第一条写的是"**冻结后第一批**：从当尖起新枝、逐笔搬 `dm/access-atomic` 的 8 笔"——冻结是 12-04 12:00，所以它不在冻结前的开发位里占格。插件提示"没有经手人的设计/开发事项 1 件：atomic-block"，按判据当轮不派，记这一行备查；冻结后第一批开枝时再派。

- 2026-12-03 09:40（协调者） **派了只读的冻前设计对齐**（`task-711`，车道 `lane-misc`）：冻前建枝换底白做（冻后尖一变就要重来），但"**逐笔去留 + 理由 + 冻后搬运顺序**"不依赖尖。判据：每笔四栏（sha + subject / 改了什么 / 去或留 / 理由），理由须落到设计原则"竞争只会出现在程序声明的地方"、`docs/design/concurrency` 第 4 层、以及判据第二条（console 一处定义）；结论节给顺序、冲突面、可合并笔。**只读：不建枝、不换底、不提交、不碰主检出、宿主不跑测试。**

- 2026-12-03 09:42（协调者） **冻后第一批施工图**（`task-711` 交回；读数：merge-base `07a43495f701`、8 笔、枝尖 `879873f857`、当尖 `49d42a1f97d3`）：

  **逐笔去留（8 笔，无"待定"）**：

  | 笔 | 主题 | 去留 |
  |---|---|---|
  | `e061ea5c59` | `exclusive` 修饰符 + `atomic` 块 + 锁管理器 + gir/jgir + 13 用例（79 文件 +1859/−76） | 留（本体） |
  | `6750b26262` | 内联时把区域 ports 的锁换成实参（1 文件 +16/−1） | 留（可并 ① ） |
  | `10f344fcc7` | `std::prl` 按区域拿/放锁（`taskflow.cpp` +60） | 留 |
  | `fc4ad2458e` | `std::cml` 打印 `atomic (locks) { … }` + round-trip（5 文件 +159） | 留 |
  | `0599dcabde` | console 锁移进 `camel/utils/console.h`（一处定义）+ fs 读写锁（7 文件 +174/−44） | **留，必须"删旧、调新"，不许并存** |
  | `b5dff999af` | python 模块"一次调用原子"的边界（2 文件 +18） | 留 `.cml` 注释；生成的 `docs/stdlib-reference.md` 不带 |
  | `d5b183fad4` | 只改 `ast_hashes.txt`（+2/−1） | **去（整笔）**：逐树记录，冻后由宿主 `-UpdateAstHashes` 重录 |
  | `879873f857` | 整行写证明用例（400 路并发，3 文件 +28/−7） | 留用例与 plan 条目；`ast_hashes` 行不带 |

  **顺序（四个独立口）**：① ①② 合一笔 → ② ③ → ③ ④ → ④ **⑤⑧ 合一笔（不依赖 ①②③④，可独立落）** → ⑤ ⑥ → ⑥ 冻后新尖上 `-UpdateAstHashes` 重录、`keywords.scopes` 用 `--update-golden`；生成物（`registry.tsv`、`camel-for-ai*.md`、`stdlib-reference.md`、`diagnostics.md`、`keywords.scopes`）一律不带、按机制重生成。

  **冲突面（实测 base `07a43495f7` → 当尖 `49d42a1f97d3`）**：`taskflow.cpp` **1297+/205−**（那 60 行按新调度器结构**重写**，不 cherry-pick）、`cml.cpp` **104+/236−**（重贴 `atomicBlockOf`/`wrapAtomic`）、`draft_inline.cpp` **129+/98−**（手工 16 行）、`para/core.plan.toml` 164+/67−（只插条目）；**0 漂移、可干净落地**：`builtin/operators/io.cpp`、`fs/operators.cpp`、`io/operators.cpp`、`python.cml`、`atomic.plan.toml`、**`exec_plan.cpp`**（卡面担心的这处没有冲突）。`internal/tools/**`（含 `host-tokens.sh`）8 笔一个都没碰 ⇒ **运行时资源锁与宿主令牌池无关，不要混改**。

  **一份定义（判据②，只有 ⑤ 涉及）**：⑤ `0599dcabde` 是唯一会造成两份定义的一笔，只碰 console/io 面；落地后机器判据 `grep -c 'stdoutMutex' src/stdlib/std/builtin/operators/io.cpp` **必须为 0**（当尖实测为 **3**）。

## 2026-12-04 07:16 协调者：定版前不推进，记入定版后

- 状态：设计超一天（停 1d1h），**定版（12-04 12:00）前不推进**，避免在冻结窗口动设计文档。
- 处置：不改方案、不派人；定版后第一轮再判“继续设计 / 改判搁置”。
- 依据：插件 `item-overrun` 提醒（事项超过停留上限 5 件之一）。
