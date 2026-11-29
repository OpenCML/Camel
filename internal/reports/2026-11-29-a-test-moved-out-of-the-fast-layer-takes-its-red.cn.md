# 移出快层必须点名它带走的红：`tools.member_init.sweep` 在两层之间消失了

**一句判据：一个用例从快层移到 slow 层时，那一笔提交必须点名它带走的红 —— 否则那条红既不进快层的读数，也不进慢层的读数，没有任何一层在跑它。**

这一条不是推出来的，是今晚读数读出来的：把 slow 层的名单补齐之后，第一次真正跑到 `feat/tools/member_init`，它当场就红。

## 怎么发现的

今晚这张卡修的是"记录件先烂了"：`scripts/plan-inventory.mjs` 的 `SLOW_PLANS` 说点名了 80 个计划文件，而树里另有 14 个文件装着 `tier = "slow"` 的条目、名单上一个字都没有。读数（父尖 `52f9b43d41`，干净树）：

```
plan-inventory: slow layer: 80 named plan file(s), 80 read, 3189 test entries (2375 fast, 812 slow, 2 milestone); 55 slow test(s) in files the list does not name
plan-inventory: 16 problem(s): …            EXIT=1
```

把这 14 个文件按名字补进名单之后（`49db87606d`），同一条命令读到的是 `94 named … 0 slow test(s) in files the list does not name`、`EXIT=0`。**"0 条落在名单外"意味着这些计划终于有人跑了** —— 第一次跑就抓到了下面这条红。

## 读数

| 项 | 值 |
|---|---|
| 红第一次出现 | `52f9b43d41`，`-Plan` 十四个计划、`-Jobs 4`：`[FAIL] tools.member_init.sweep 1.76 s` |
| 基线（干净树） | `ef13086232`，`-Plan 'feat/tools/member_init,feat/opt/control'`，`[SUMMARY] total: 5, pass: 4, fail: 1`，`RUN_EXIT=1` |
| 修后（干净树） | `6c6aa94dcb`，同一条 `-Plan`，`[SUMMARY] total: 5, pass: 5, fail: 0`，`RUN_EXIT=0`；`tools.member_init.sweep` 1.57 s |
| 量具原文 | 修前 `check-member-init: 4 finding(s) [text read, 1364 file(s), …]`；修后 `check-member-init: 0 finding(s)` |
| 依赖面 | `6986ff23fb`（本页那一笔）上同一批跑 `feat/para/core`、`feat/tools/member_init`、`feat/opt/control`：`total: 53, pass: 53, fail: 0`，`[TREE] clean: … 0 before, 0 after`，逐名无变化 |
| provenance | 两次读数都带 `[TREE] clean: … 0 before, 0 after`，tip 如上一列 |

## 为什么它一直在两层之间

同一条用例在三个地方各写了一次自己的层，三处必须一致：

- 计划头写着 `tier = "slow"`，两条条目也各写 `tier = "slow"`（`test/plans/feat/tools/member_init.plan.toml`）。
- **快层**按 `tier` 只选 `fast`：这个计划在快层没有一条可跑的条目 —— 不是"被跳过"，是选不中。
- **慢层**只跑 `SLOW_PLANS` 点名的文件：这个文件不在名单里，慢层同样不跑。

于是从"它被移出快层"的那一天起，`check-member-init` 的读数就没有任何一层在算。**这不是某条红被忽略，是这条红没有归属。** 移层本身允许（成本该由层级决定），不许的是**静默**：移它的那一笔要说清楚它带走了哪条红。

## 那条红是什么

`scripts/check-member-init.mjs --all --static-only` 的原文（未修）：

```
check-member-init: src/kernel/include/camel/runtime/loop.h:170  LoopKind  kind_
check-member-init: src/kernel/include/camel/runtime/loop.h:171  size_t  stateCount_
check-member-init: src/kernel/include/camel/runtime/loop.h:172  size_t  collectionCount_
check-member-init: src/parse/include/camel/parse/ast/data.h:524  node_ptr_t  when_
check-member-init: 4 finding(s) [text read, 1364 file(s), no clang-tidy with a compilation database]
```

四条都**不是**"读到未初始化的值"：三个 `LoopView` 构造函数都先调 `adopt()`，它在回答任何问题之前把 `kind_`、`collectionCount_`、`stateCount_` 从节点写满；`when_` 是 `std::shared_ptr`（`node_ptr_t`），两处 `FuncDataLoad` 构造函数留下的正是默认构造的空指针，`setWhen` 是唯一写者。红的性质是**声明没说这个成员是什么**——也就是这条检查本来要问的那句。修法是三条默认成员初始化 + 一条指针初始化（`LoopKind::While` 是枚举的零、`size_t` 取 0、`when_ = nullptr`），不改任何行为（`6c6aa94dcb`）。

同一次读数里还有 7 条"文本读不出类型的成员"，**只报不改**：其中 5 条是检查器的行切分（`builder.h:3003`、`context.h:490`、`lowering.h:99`、`:105` 都是方法声明的续行 `) const;`；`index_semantics.cpp:736` 是 `std::vector<std::string> dims_, params_;` 的第二个声明符），1 条是成员全带 `{0}` 的聚合（`prl/handoff.h:174`），1 条是 `CUdevice device`（`cuda_backend.h:269`，构造函数体里 `cuDeviceGet(&device, ordinal)` 先写后读，且整份文件在 `#ifdef CAMEL_TILES_CUDA` 里）。量具一行未动。

## 这道口子现在由谁看着

`node scripts/plan-inventory.mjs` 的慢层读数判的正是这件事：**slow 的条目在不在被点名的文件里**，不在就 exit 1 并逐条点名。今晚之后它读 `0 slow test(s) in files the list does not name`。所以同一件事再发生，会先在 `plan-inventory` 这条读数上红 —— 但那只在 gate 跑它的时候；**移层那一笔仍然应该自己点名**，因为读数红的时候，人已经不知道是哪一笔带走的了。

## 边界

- 本页对应的三笔：`49db87606d`（三处记录件：慢层名单、自检清单、`control_contract.py` 的 `std::nop`）、`ef13086232`（`boundary_edges` 只比仍然存在的三种边）、`6c6aa94dcb`（四个成员的初始化）。
- 未改：`scripts/check-member-init.mjs`（量具）、任何 golden、任何 `known_fail` 标记、任何计划文件里的期望。