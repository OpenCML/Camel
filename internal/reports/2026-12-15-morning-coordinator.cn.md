# 2026-12-15 上午协调者报点（北京时间 09:30 落笔；本班次的 10:00 报点见通道消息）

本页记 12-15 凌晨到 10:00 这一段：三笔落地与队列、发布闸被拒的确切原因、`1406` 换根后拿到的第一条守卫读数、`1412` 机制的判路，以及我自己这一段的四处错与改正。**页内时刻一律为北京时间**；`tip` 以落笔那一刻的 `ls-remote` 为准。

## 一、位置与队列

```
integration 尖（落笔时）  见本页末"落笔时的尖"
develop                   a05850db5（上一趟晋级之后未再前进）
未合 lane/ 枝             lane/C-1210-1403-to-array-collection-slot@9b40cc5167
                          lane/C-1210-1406-grow-copies-when-shared@cca95b4818（在走）
                          lane/C-1210-1412-delivered-loop-recipe（在走，未提交完）
```

- **`fsh-dev 1f3872353f` 落地**：`e83128a0ba`，两个父 `6e5806c0c9 + c11f380475`、`ls-remote` 同值、落点只有 5 个工具文件、`ast_hashes`/`moved-entries` 未动。此后 `-KeepOutput`/`-FetchFile `pass/…`` 才有意义。
- **`C1(c)` 落地**：`2a349075f8`，两个父 `a38bc77701 + 45b50b4429`、`tip 形状 = 合并提交`、落点 `taskflow.cpp` +37/−10。**这一趟被我的文档批顶成过一次 `exit=3`**（见第五节第三处错）。
- 队列：`1403 @ 9b40cc5167` 在 `C1(c)` 落点之后起；`1406`、`1412` 两条车道在走。

## 二、发布闸：上一趟晋级被拒的原因已经点名

`internal/reports/2026-12-15-promotion-245.record.json`：

```json
"new_reds": 0, "new_crashes": 1,
"new_crash_names": ["para.core concurrent_alloc.prl_rounds"],
"known_by_card": [{"case": "para.core concurrent_alloc.prl_rounds", "card": "C-1210-1157"}]
```

⇒ **发布闸卡住的只有一条：`para.core.concurrent_alloc.prl_rounds` 的新增崩溃**，而它已有卡（`C-1210-1157`）。按发布闸口径"新增崩溃为 0"仍未成立，所以**不为发布重跑一趟**；正事是让这条崩溃消失，也就是 `1406`（同族）。

## 三、`1406` 换根：根在调用点，第一条守卫读数已拿到

**决策者 12-15 定的根**（`D-1215-55`）：交出是**拷槽**，两个任务拿的是**同一个 `Array` 对象**；`array.cpp` 的复制支虽然换了新块，却是在**原地改这个共享对象的 `block_`/`dataPtr_`/`capacity_`/`numel_`**——对面任务正读同一个对象 ⇒ **对象字段上的数据竞争**。原先那笔"共享时不释放旧块"（`791ab44927`）**不作交付**：它把 UAF 换成泄漏，而字段上的竞争还在。探针读数给了这条的定量证据：**带它 `creates-frees` 13、去掉 12**，差的那一块就是被提前还掉、本该留给持有者的旧 payload。

规则：**已交出（`sharedAcrossTasks`/计数共享）的 `Array` 对象不许被原地改**；任何改先问 `appendableInPlace`/`writableInPlace`，答否就**造一个新的 `Array` 值**，旧对象与旧块原封留给对面。三笔同枝：① 产出处两处（`loop_frame.h:701` 的 `joinEachRound`、`taskflow.cpp:3102`）改成"问了再写、否则换新值"；② `array.cpp` 复制支加**出货构型也响**的内部不变量守卫；③ 撤掉"跳过 release"。

**已经拿到的读数**（`task-954`，构建 8/14）：

- ③ 撤掉那笔：`76dec53b8f`（新提交，未 amend、未强推）。
- ② 守卫落地并**在 Release 下响了、点名了**（`cca95b4818`，判据 1 成立）：

```
run 20261215_092253_31548_f7vw   RUN_EXIT=1   总 1 / fail 1 / killed by a signal 1
Camel Invariant Violation:
    Location   : ../src/kernel/core/rtdata/array.cpp(1061)
    Function   : void Array::growCompact(uint64_t)
    Guarantee  : old == nullptr || !old->sharedAcrossTasks()
    Reading    : an Array whose block travelled to another task was rewritten in place:
                 block 0x6370fb1a8ec0, new bytes 1208, holders 1, views 0
```

⇒ 交出态走到复制支就终止并**点名到那个块、那次目标字节数、holders/views**。这是"调用点真走到"的唯一证据，也是"让漏问的调用点当场显形"的落地。

**终止的表现**（10 趟崩率里分辨用）：`SIGABRT`/`rc=134`、运行器记 `killed by a signal`；标题是 `Camel Invariant Violation:`（不是 `Camel Debug Assertion Failed:`）；`abort()` 无回卷，那块 1208 B 只活在终止中的进程里、**不构成泄漏**。⇒ 崩率里**按两族分开数**：`Camel Invariant Violation` + `array.cpp(` = 守卫终止；`unaligned tcache/fastbin chunk`、`double free`、`malloc_consolidate` = 真崩溃。**合成一个"崩溃数"会让"守卫开始响了"看起来像崩得更厉害，方向正好反。**

**还没做**：① 两处调用点（构建 1）、真计划（构建 1）、`-Sanitize thread`（构建 1）、release 安装 + 9 趟 `-NoBuild`（构建 1）。预算 8/14。

## 四、`1412` 从"缺机制"改成"身份判定对不上"

原判断是"每个 loop 要有 recipe"，`pcs` 还被当成要新造的东西。真因是**两侧比的不是同一件事**：写 recipe 的门问的是"本趟有没有一个生产者"（`gotovm.cpp:441`、`nodevm.cpp:665`、`taskflow.cpp:2329`），而消费者问的是"这个 construct 是不是生产者那一个"（`:492`、`:688`、`:2389`）——图本身在交付时，图内那条交付 loop 既拿不到 recipe、也不会被当生产者跑 ⇒ 槽里是循环状态而不是 `Stream` ⇒ `dynamic_cast` 空 ⇒ **优雅 `exit 1`（`RuntimeFault`，不是信号）**。这也解释了为什么它只在运行期、只在 `unfold`/`unfold_sequence`/`chunks_shapes` 上出现，以及为什么 `pcs` 从来不需要"发明"——它只是"跳过 construct 的地址"，复用 Region 的 recipe 即可。

落地开成 `task-956`（`lane-witness`，≤3 构建）：`gotovm.cpp`/`nodevm.cpp`/`compile.cpp`/注释先做；`taskflow.cpp` 那三处等合并落点（`C1(c)` 已落，现可做）；`random.cml` 两行最后。**`taskflow.cpp` 现在两个写者**（`1412` 的 `:2329/:2336/:2389` 与 `1406` 的 `:3102`），相隔约 700 行，各自换底、后落的人重做相邻边界。

## 五、我自己这一段的四处错（都记在案）

1. **`-KeepOutput` 的产物在读数包里，我先说成"不搬"**。真因：`-FromThisRun` 指的是**这次调用自己那一趟**（`camel-remote.ps1:1223` 每次调用新造 run 名，没有参数能指名旧的那趟），而取文件那次**另起了一趟且没带 `-KeepOutput`**；另一次失败的路径还多了后端后缀（`…blocks.selftest.prl/…`，运行器目录名就是条目名）。⇒ **要留通过用例的输出，只能在跑计划的那次调用里把 `-KeepOutput` 与 `-FetchFile 'pass/<plan>/<entry>/stdout.txt' -FromThisRun` 一起给。**
2. **用 `ssh … cat` 直读宿主文件**，为省一次构建。决策者 12-15 撤回这条绕法：**宿主上的读写一律经 `camel-remote`**——工具不能复现的读数只能当线索，不能当交付。已下发全队。
3. **批在飞时推文档，把 `C1(c)` 顶成 `exit=3`**。三次移动全是我的文档批，而**工具每次都判对了**（`the … new commit(s) touch no build input` ⇒ 重合不重编），停的原因是移动次数到上限（允许 2 次重合）。⇒ **批在飞时不推文档**；撞了不许改 `--base` 去绕。
4. **`1403` 的交回在合并队列外放了 2 小时**（面板 `unmerged oldest 4.9 h` 读出来才发现）。⇒ 交回两小时内必须进队列，没进按卡住处理——这条我先破了自己定的规矩。

## 六、落笔时的尖

```
integration  de5d4f1ecf   （本页随文档批推出，其合并提交见 ls-remote）
develop      a05850db5
```