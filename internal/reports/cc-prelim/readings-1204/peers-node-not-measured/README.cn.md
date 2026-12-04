# 对端 Node 三格：现在量不到，记"未测"而不是 0

**一句话**：要补的三格 Node 对端（`a2` binary-trees、`a4` permute、`b2` nbody）**今天都量不到**，
原因不是"没找到文件"，而是**仓里的两个读数工具载入不了发布件的 JS 对端**：
`peer-timing.mjs` 与 `crosslang-timing.mjs` 的 node 驱动都用 `vm.runInThisContext(读文件)`，
而 AWFY / CLBG 的 JS 对端第 24 行是 `const { Benchmark } = require('./benchmark')` ⇒
**`ReferenceError: require is not defined`**。**未测就是未测：本页不给 0、不给哨兵、不给别处的数。**

## 三格的现状

| 格 | 要的发布件 | 盘上有吗 | 状态 | 理由 |
|---|---|---|---|---|
| **a2 / node**（binary-trees，`max_depth=11`） | EL 钉点 `JavaScript/binary-trees/binarytrees.node` | 有（自包含脚本） | **未测** | 无 `run()` 入口：整段工作在**文件被加载时**就跑了；`vm` 驱动能载入，但"计时窗"会变成"加载窗"——把导入算进主体，口径当场破掉 |
| **a4 / node**（permute，`n=7`） | AWFY 钉点 `benchmarks/JavaScript/permute.js` | 有 | **未测** | `permute.js:24` 的 `require('./benchmark')` 在 `vm.runInThisContext` 里没有 `require` ⇒ `ReferenceError`；AWFY 的文件还把类定义留在**模块作用域**（`exports.newInstance`），入口不是 `new Permute().run()` |
| **b2 / node**（nbody，`steps=1800`） | EL 钉点 `JavaScript/n-body/nbody.node` | 有（自包含脚本） | **未测** | 同 `a2`：顶层语句即工作，加载与计时分不开 |

**另一个既有事实（与上面三格无关，但同一次查找里核到）**：CLBG 检出 `D:\Temp\refs\clbg-4029666`
**只有一个空 `.git` 目录**（`git -C … rev-parse --short HEAD` 报 `fatal: not a git repository`），
里面的文件一个都没有；`peers-pins` 已核过 **b2 的 CLBG 与 EL 两文件仅行尾差（diff 0）**，
所以 b2 的 cpython/clang 两格**换源到 EL 钉点是可记的**——**但 Node 那格即使换源也还是上面这个入口问题**。

## 证据（都是实跑）

```
# 1) 用仓里的矩阵对端驱动，带钉点、5 轮、预热 3
node benchmarks/cc/paper-data/peer-timing.mjs --refs D:\Temp\refs\awfy-23a67e76 --reps 5 --warmup 3
#    实跑结果：110 步只量到 15 步（全是 a1 的三格，a1 是仓内对端）→ 写 perf-peers.csv，其余格为空

# 2) 用跨语言驱动，只跑 node
node benchmarks/cc/paper-data/crosslang-timing.mjs node --refs D:\Temp\peers-scaled --reps 5 --warmup 3 --out <目录>
#    实跑结果：0/20 步；每步 status=not measured，reason 形如
#    "exit 1: D:\Temp\peers-scaled\benchmarks\JavaScript\queens.js:24"

# 3) 手工复现第 2 步的实际报错
node <临时目录>\driver.js D:\Temp\refs\awfy-23a67e76\benchmarks\JavaScript\permute.js "new Permute().run()" 5 3
#    ReferenceError: require is not defined
#        at …\permute.js:24:23
```

**根因一句话**：`vm.runInThisContext` 不提供 CommonJS 的 `require`/模块包装；发布件是**模块**，
驱动当它是**脚本**载入。

## 这一行为什么不能用"自写复刻"顶

表 3 的 Node 格比的是**发布的那个对端**。把 EL 的 `binarytrees.node` / `nbody.node` 改写成带
`run()` 入口的自包含文件，比的东西就变成**我们自己的复刻**——"对端"的含义被换掉了，比缺一格更伤。
真要补一个"我们能控制的对端"，**页里必须写 `in-tree reimplementation, not the published file`**，
并且不能与发布件那几格并列相加。

## 要修在哪（不属于本页，写清楚供指派）

正当做法是**改驱动、不改发布件**：node 驱动用 `createRequire` 载入发布件原样，
AWFY 那种用 `exports.newInstance()` 当入口；CLBG/EL 那种"顶层语句即工作"的，
**在驱动侧**用一个薄 wrapper 把顶层包成函数（先加载、后调用），这样"算法体在窗内、导入在窗外"才成立。
这属于改读数工具，**已上报，等定**。

## 补法（口径定了之后照这个填）

- 同一 `size`（`a2` `max_depth=11`、`a4` `n=7`、`b2` `steps=1800`）、round-robin、丢弃一跑、
  超时记"未测"——与 `RQ1-M1/M2/M3` 的表同一个口径。
- `a4` 的 Node 格还要**预热**：旧读 `0.1702 / 0.3255 / 0.3313` 是 V8 分层编译落进计时窗的样子；
  **选"加大预热"这条路**（`--warmup 3`），页里写清选的是预热、不是加大工作量。
- 装、档、`load`、窗标签照 `startup-row/` 那页的装置表写。
