# prl 的安全点等待：`sys` 时间是"锁内等静止"，不是编译/解释器的重复工作

**性质**：元层记录（只读材料 + 归因），**不主张修法、不开车道**；不改任何代码、不改任何计划。

## 0 数据来自哪份二进制

| 项 | 值 |
|---|---|
| 新尖 | `914d83b0c2`（clean；含 `C-1202-29` 那次"一轮的 join / 块起步的 store 圈进 region"） |
| 新尖二进制 | `fingerprint 47752cbd1622`，1414 源文件 |
| 老尖 | `3461bdeebc`（clean，`fingerprint d82788a268bd`） |
| 程序 | `benchmarks/parallel/cases/merge_sort_pure.cml`，`std::prl`，`block=16`（另有阶梯） |
| 机器 | 构建宿主 `88zjwei`，32 核；读数时 `1m load` 17–29（**开销字段不可当基线**，见 §1） |

两尖的数**不放在同一张"改善"表里**：`C-1202-29` 落了尖、又折掉了诊断计数，跨尖只报**原值**。

## 1 表：安全点数与 futex 次数（新尖，400k，`-t 28`）

| block | polls（安全点） | collections | capped | futex | futex/poll | futex/coll | yield | yield/coll |
|---|---|---|---|---|---|---|---|---|
| 16 | 25,921 | 743 | 8,441 | 837,464 | 32.3 | 1,127 | 139,552 | 188 |
| 100 | 1,062,578 | 3,139 | 990,126 | 4,153,199 | 3.9 | 1,323 | 660,724 | 210 |
| 1000 | 3,314,446 | 137,433 | 1,100,674 | 30,032,533 | 9.1 | 219 | 5,138,608 | 37 |

**口径与取法**

- `polls` = `TaskflowGcGate` 的 `pending_polls`（`gc_stats=2` 的 `[taskflow] gc:` 行），即安全点慢路径被走到的次数；`collections`/`capped` 同行的 `collections`/`capped` 字段（`capped` = 该次安全点等到了上限直接放行）。
- `futex` / `yield` = `strace -f -c` 的**调用次数**（`futex` 列同时给 `err=`，即返回 `EAGAIN` 次数）。
- **`strace` 会把 sys 时间显著抬高，所以绝对秒数与"占 % time"都不可当基线**；本表只用**次数**。不带 `strace` 的时间读数见 §4。
- 频次阶梯只在同一份二进制、同一 `-t` 下比较；`block` 是程序参数（叶子排序宽度），不是调度参数。

## 2 两句判读

1. **futex 次数随安全点数走，不随任务数走**：`block` 从 16 到 1000，任务数下降而 `polls` 从 2.6 万涨到 331 万，`futex` 从 84 万涨到 3003 万；`futex/poll` 在 3.9–32、`yield/coll` 稳在 37–210 ⇒ 每轮"等静止"自旋就是几十到上百次 `sched_yield`，而每次自旋期都有别的线程被挡在锁上。
2. **`capped` 在 `block=100/1000` 上占 `polls` 的 93%/33%**，且 **`futex` 的 `err` 恒为 futex 的约 1/3**：等待不是"一次唤醒就回来"，而是**超时重试**（`EAGAIN` 反复），这是"锁内等待"的典型形态，不是"通知风暴"。

## 3 谁在 yield、谁在 futex 上等（`file:line`）

- **在 yield 的**：`src/stdlib/std/prl/taskflow.cpp:457-473`。收集器在 `registryMutex_` **持有期间**等静止：`spins < 128` 时 `std::this_thread::yield()`（`:469`），之后 `std::this_thread::sleep_for(50us)`（`:471`），直到 `quiet` 或 `deadline`；等待本身记在 `:476-480`（`waitNs`/`maxWaitNs`）。
- **在 futex 上等的**：同一段的两把锁 —— `collectorMutex_`（`:445`）与 `registryMutex_`（`:455`）。别的线程 **enter/leave 区域**、走**安全点慢路径**（`:446` 读 `autoSpaceSafepointSlowPath`）都要拿它们，于是被挡在 `std::mutex` 的 futex 上；`capped` 越多，被挡的窗口越多。
- 次要来源（自旋 `yield`）：`src/kernel/include/camel/core/mm/alloc/bump_ptr.h:324`、`:340`。

**为什么这构成"锁内等待"**：等静止的循环**握着** `registryMutex_`（并被 `collectorMutex_` 串行化），把"谁还活跃"的检查与"等到它不活跃"放在同一把锁里；于是被等的线程若要 enter/leave 或走慢路径，必须先拿同一把锁 —— 等待者与被等待者互相排队。`wait_ms`（`gc:` 行的 `wait_ms=5259.9`、`collect_ms=8122.0`，8e6）记的是**等的时长**，不是**等出来多少系统调用**，所以"`sys` 3076 s 而 `wait_ms` 只有 5.3 s"并不矛盾。

## 4 对照（只报原值）

**400k，`-t 28`，`strace -f -c` 次数**

| 尖 | futex | futex 的 `err` | `syscall_s`（受 strace 抬高） | `sched_yield` |
|---|---|---|---|---|
| `3461bdeebc` | 834,528 | 301,523 | 214.126 | 116,132 |
| `914d83b0c2` | 658,332 | 232,787 | 159.553 | 102,687 |

次数降约两成，**量级未变**（仍是数十万次、仍是同一机制）。

**8e6，`-t 28`，不带 strace**

| 尖 | wall | user | sys | `bytecodes` | `interpreters` |
|---|---|---|---|---|---|
| `3461bdeebc` | 359.087 | 641.297 | 3076.620 | 234 | 29 |
| `914d83b0c2` | 369.376 | 667.352 | 3441.137 | 234 | 29 |

`gc:` 行（8e6，新尖）：`pending_polls=666917 collections=18798 capped=200413 gave_up=0 backoff=0 wait_ms=5259.9 max_wait_ms=9.7 collect_ms=8122.0 heap_major=12 rss_mb=1038`。

**`bytecodes=234` 在两尖、`-t 1`/`-t 28` 四格上都是常数**；`interpreters 1→29` 是"每线程一份解释器"的设计，不是字节码副本。"每线程各编一份字节码"的怀疑已由负责人撤回。

## 5 边界

- 本页**不主张修法**：不写"把等静止移出 `registryMutex_`"的具体改法，也不开 `lane/prl-safepoint-quiescence-lock`；那是冻结前的结构改动，风险与 `C-1202-29` 同档。
- 与 `C-1202-29` 的关系：**同一段文件（`src/stdlib/std/prl/taskflow.cpp`）、不同机制**。那条车动的是 `runEachInBlocks` 的 enter/leave 与块起步 store 的 region 归属；本页量的是**闸门等静止时持锁**造成的 futex。两者会互相影响（enter/leave 变便宜，锁上的排队变短），所以**任何读数必须注明是哪一尖、哪次落尖之后**。
- 任何修复都必须重测本页 §1 的两列（`futex/poll`、`yield/coll`），而不是只看 `wait_ms`。

## 6 未做的（如实）

- 未改任何代码、未建枝、未提交；`arbase2` 停在 `914d83b0c2` detached，`status` 0 行。
- 未定位到"某个具体线程在 futex 上等了多久"的单线程分解（需要 `perf sched`/`offcputime`，宿主上没有装）；本页的因果是"次数与锁的位置"级别的，不是单线程归因。
- 未量 `-t 2/4/8` 在新尖上的阶梯（老尖的宽度阶梯由另一条车道量过：400k 上 3.84/2.85/2.33/2.39 s，16 就饱和）。