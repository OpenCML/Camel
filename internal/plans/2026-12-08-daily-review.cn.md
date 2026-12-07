# 每日代码审查（12-08）

范围：`integration` 尖 `4840606351` 之前 24 小时的非合并提交，共 136 笔，按三个领域分审：内核与编译器（46 笔）、`std` 执行器（25 笔）、各库与工具（65 笔）。三个只读子代理只拿到审查标准，没有拿到结论。下面每一条都读到了尖上的代码行。"已核"是决策者读码确认的；"车道先核"是读码看到了形状，但改不改、怎么改要车道先量一次。

## 一、要改的（已核）

1. **"哪些节点拥有控制区"有七份抄本。** 内核的结点种类表已有这个事实（`src/kernel/graph/node_kind_table.h:127` 的 `ownsRegions`），另外还手列了六处：`src/kernel/include/camel/runtime/graph.h:557` 的 `ownsControlRegions`、`src/kernel/runtime/draft_inline.cpp:1934` 的 `nodeOwnsRegions`、`src/compile/src/gir/builder_helpers.h:739` 与 `src/kernel/runtime/graph_edges.cpp:1229` 两份 `nodeStandsForItsRegion`、`src/stdlib/std/cxx/opt/generic/generic.cpp:1515`（另加 `Gate`）、`src/stdlib/tiles/src/recursive_residency.cpp:43` 与 `resident_capture.cpp:63`。`EACH` 进来时每一处都要补一次，`530ab2e3e5` 与 `e0fb92d729` 就是这样逐处补的。改法：`ownsControlRegions` 从种类表读 `ownsRegions`，其余各处调它；`nodeStandsForItsRegion` 只留内核一份，编译器调内核的。
2. **原子区的放置规则写了但不问，而且有两种"在 each 体内"的走法。** `src/kernel/include/camel/runtime/resources.h:700-714` 自己写明：内联遍复制一个轮体时把区树压平了，`Atomic` 区落到 each 体外，所以提交不问 `atomicPlacementViolation`，"内联遍的缺陷，在这里点名"。另有 `src/kernel/runtime/atomic_region.cpp:98` 与 `resources.cpp` 的 `nodeInEachFamilyBody` 两种走法，对条件区的回答不同。改法：内联遍复制时保住区树（`Atomic` 区仍是复制出来的 each 体的子区），然后提交问这条规则；两种走法并成一种。**车道先核**：`std::prl` 上 `atomic.block_runs_the_same` 的崩溃（已由 `7b99b8d7f1` 收口，崩溃的差别"只剩原子区这一个变量"），先查它与这处压平有没有关系。
3. **读不到当成通过。** `test/tools/unit-cache-readback.test.mjs:33-35` 找不到二进制就打印"nothing measured"并以 0 退出；`test/tools/e9diff/e9diff.py:657-664` 没有基线可比时同样返回 0，只在一个字段里说"not read"。改法：读不到就非零退出，或者报明确的"未读"状态，调用方不靠读字段才知道没判。
4. **一条永远不会失败的自检。** `internal/tools/clean-readings.mjs:324` 的断言是 `plan.keep ? … : true`，而计划对象里没有 `keep`，这一条恒为真。改成读 `plan.kept`。同一工具判"正在写"只看目录自身的修改时间，嵌在 `late/`、`plan/` 里的写入不会动它；按"先判活再删"的规矩补上。
5. **层的次序两份。** `scripts/check-layer-symbols.mjs:30` 自己写了一份 `LAYERS`，`scripts/check-layer-includes.mjs:65` 已经导出了同一份。改成导入。
6. **存储种类的名字表还在 `std` 一侧。** `scripts/home-ownership.json` 把 `src/stdlib/graph/nodekind.cpp` 列为"已知在外、迁移待定"，理由写的就是"名字表是枚举旁边的第二份真相"。内核的种类表已经有名字，删掉 `std` 这份、改读内核的。另：守卫在构建机上取到真数、按新量法重取基线以后，`check-node-kind-switch.mjs:323` 那个只为对上旧基线而留的"可比组"去掉，只报全体。
7. **"重复的区"手列四种。** `src/stdlib/std/exec/graph_runtime_support.cpp:394` 手列 `LoopBody/LoopCond/EachBody/EachCond`。在 `graph.h` 的 `isControlRegionKind` 旁边加一个 `isRepetitionRegionKind`，这里调它。
8. **过程痕迹。**
   - `src/compile/src/gir/builder_control.cpp:2755-2760` 写着"负责人的裁定……未定清单第 27 条"和"今天""到那时"；
   - `src/stdlib/std/exec/include/camel/execute/stream_runtime.h:20-23` 与 `src/stdlib/std/nvm/nodevm.cpp:344-350`、`:879` 写"today""yet"、引用 `streams-core-spec 180` 与 `D6`；
   - `internal/tools/camel-oversight/rules.js:710` 的提醒正文带派工号；
   - `src/stdlib/rewrite/fact.h:42` 写"outside this change's pen"；
   - `src/stdlib/autodiff/pullback.cpp:279`、`:4251` 写"used to be"；
   - `test/tools/e9diff/e9diff.py` 带日期；
   - `scripts/lib/child-process.mjs:5` 带角色词，是决策者自己写的，这一笔已改。

   改法：注释只写代码是什么，删去裁定出处、计划与历史。**车道先核**：这些行为什么没有被过程痕迹检查拦下（`owners'`、单独的 `D6`、"today"），补进检查的词表。
9. **开发槽数写了两份，页面还是旧数。** `internal/tools/camel-oversight/client.js:180` 是 `lanes.devSlots || 15`，规则里的上限是另一份，`README.md:25` 还写着 8。改成只读上限那一份，页面一并改。归决策者（插件）。
10. **令牌池删了，字段还在。** `scripts/lib/run-limited.mjs:82-85` 把 `tokenWaitSeconds` 等留成常量"给还在读的调用方"。字段与读它的地方一起删。

## 二、车道先核

- `src/kernel/runtime/draft_inline.cpp:1415`：区表走了 64 步或找不到主人，都答"无出口"，内联于是静默放弃。区表坏了是不变量被破坏，先查它该不该是故障而不是"不能内联"。
- `src/stdlib/std/builtin/operators/struct.cpp:289` 与 `src/stdlib/std/cpp/include/camel/standalone/record.h:33` 各有一份 `requireMovingStep`；`std::cpp` 的 `operator_rules.cpp:329` 与 `standalone/format.h` 另写了一份 `debug::print` 的格式。拆库设计里生成的程序用内核的值；先查独立运行时能不能直接调那一份实现，能就删抄本。
- `src/stdlib/tiles/src/placement.cpp:72` 按事实的写法与字符串 `"gpu"` 比来判"在不在设备上"。先查别的设备词是否会落到主机一侧。
- `7f2a4a0fe8` 撤回了派生形式的 `each` 下降，原因（草稿让循环的结点不连续）没修。先查有没有卡在跟，没有就开。
- `yield` 目前只有 `std::nvm` 认。前端开始建生产者时，其余执行器要明确拒绝，不能各按各的跑（流的 S2）。

## 三、决策者自己的（插件与钩子）

- `internal/tools/camel-oversight/measure.js:114`、`:137`：读卡表时手列了要复制的两个模块，"哪些是后端"又用正则重读了一遍 `test/vars.toml`，与 `run-tests.mjs` 的 `isBackEndName` 是两份。改成共用一个函数。
- "规矩测试只改导入不算改规矩"在推送钩子（shell）与插件（JS）里各判一次。改成一个脚本判，两边都调它。

## 四、看过、不算缺陷

- `33bc5fdc5a` 删掉了"each 体里写共享资源就拒"：原则 3.3"竞争只出现在程序声明的地方……只有 `each`、`find`、`race` 放弃了不同轮之间的先后"，这是照原则办。
- GPU 观测行用例外表管、晋级比较跳过 `gpu` 类（`a7dab6f905`、`cc3a8695e6`）：照 `standing-rulings.cn.md` 第 24 条。
- 批带来的新守卫按它自带的基线行量（`1ff9a67291`）：同一次推送就把基线降到读数，不留余量。
- 合并工具的 `--records-branch` 与按到达类别重合（`aeb3eec173`、`ef86aab301`）：按设计。
- `std::prl` 遇到原子区不走块并行（`7b99b8d7f1`）：已知的过渡收口，正式修法是单一路径那张卡。
- `camel_pass_applier.cpp:156` 的断言：守的是不变量，不是用户能触发的错误。

## 五、两样每日读数

- **存储种类 switch 的棘轮：今天读不出。** 工作站缺第三方头文件，读不全；构建机上改用编译器自己的语法树导出，还在做；"读不全就报读不到"和"进守卫名单"两笔也还没进尖。基线表里旧量法留下的那一行（333）没有守卫在读，已由换底的一条车道删掉；新读法落地后，守卫进名单的同一笔带上构建机上取的第一份真数作基线行，此后才有逐日可比。
- **认领红是否合成一处：已合成一处。** 晋级工具里已没有 `--reds` 登记通道（`--accept-missing` 是"有意删掉的用例"，是另一件事）；记录里旧的"接受红"字段已无代码写入；晋级与插件都只读卡表。

## 六、交负责人的

无。这一轮没有语义、阶段、语言限制或原则上的改动需要负责人定。
