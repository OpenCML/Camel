# 板上已完成卡归档（2026-11-30 04:2x）

决策者 `D-1130-070` ④：任务板已到 256 上限，**归档或删掉 done 的卡腾位、不扩容**；卡的正文在 `internal/backlog.md`，板上只放在做的。本页是删除前的**存目**（id + 标题），正文要点已在 backlog 各行里。

| id | 标题 |
|---|---|
| task-6 | Slimming: SSA residue to zero |
| task-33 | 两处“用字符串认算子”改成按算子 id 认（ONNX append_arr、walkmachinery enter）+ 提交 header-weight 量具 |
| task-34 | 重载选择：when 不成立的候选要在判“有歧义”之前筛掉（stream 的 zip 与 prelude 的 zip） |
| task-38 | fvm：不该把前端判为不适用的候选实例（pick&lt;int&gt;）当图去编译 |
| task-56 | onnx 按前缀拼算子名：是缺陷还是只写不读 |
| task-57 | edit/view A 的缺口：把块头 d 绑到句柄与草稿上 |
| task-60 | 把“从名字反解身份”这一族扫一遍：判据、清单、只改该改的 |
| task-67 | 慢层真红第三族：`feat.modules.autodiff` 五条逐条判类 |
| task-68 | cse 第二处：`same_operation` 的六连问对句柄取属性，跨草稿就炸 |
| task-85 | main 是普通函数：返回值由驱动程序写出、退出码只用 process::exit、机械迁移 3853 个 main |
| task-94 | 把 lane/kinds-oper 里两笔独有内容（header-weight 探针 + 转置按 id 造算子）cherry-pick 到新支 |
| task-100 | 把 `time` / `process` 的 `@effect` 散文与生成表改成“写 clock”，并修被行号牵连的三处引用 |
| task-164 | `--timeit` 第 2 轮编译期失败：`TypeTable` 带着第 1 轮的绑定签名（按 `D-1127-2` ① 落地） |
| task-178 | task-178：给剩余四条分支取验收读数（cap-probe/console-rescue/cmd-word/mm-capacity 已完成） |
| task-180 | task-180：Entry::resolver 归 Context —— 进程表只剩 uri 与 C++ 实现，5 个读者经当前 Context 取 |
| task-225 | `task-215` 返工：`ShadowFrame` 不存 `impl`，帧栈只收视图；实现只在流水线钩子处当场配对（`src/tools` 第一类 ≤5） |
| task-228 | C1 段一：读通 `#op` 三问 + 删 `builder.cpp:953-956` 的提前返回 + 反例用例（读数 `smoke/core` 与 `feat/compile`） |
| task-237 | 测试分层收尾：三类条目（cpu_budget/墙钟判词/超 30 秒与压力类）逐条改 slow + `camel-remote` 导出 `CAMEL_TEST_TIMEOUT_SCALE=3`；验收：全快层 killed=0、单条 ≤60 s、新增红 0 |
| task-241 | 四样 kind 收口：加三个 convenience reader 并搬走 5 处生产读者（删旧登记已撤回——前提被实测推翻） |
| task-242 | B1 下一步：新店全程序导出（复用 inspect --facts 的逐图遍历）+ 四样 encode/decode + 往返用例，facts_export 改读新店 |
| task-249 | C1 step 1: every pass alias becomes an ordinary exported declaration |
| task-256 | Compile-view: name the frozen graph and the draft, and keep the key's type |
| task-258 | graph_draft_ledger.never_rises: the red that holds promotion back |
| task-259 | gct Tree: eight of the ten Node-keyed side tables are dropped when a node is copied |
| task-262 | 两处测试条件写错：Windows 专用 `.ps1` 自检的 skip_unless、macos 无 jit 的 `.jit` 用例跳过条件 |
| task-263 | 7 条 `@open` 卡的前提在今天 integration 上还成不成立（只读判据，不判废） |
| task-282 | promo53's 21 stale expectations: re-pin the moved line number and regenerate the stdlib reference |
| task-296 | Both readers must read the framework store before the reorder registration can go |
| task-297 | Five engine-only keys whose reverse follows from a jvp law: pow, broadcast_like, cast_like, expand_axis, permute_inverse |
| task-303 | Gauge: an engine-internal category, pow's type, and why i32@1/int@1 miss the general rule |
| task-323 | C1: a pass is a function -- the alias becomes a declaration and a pass is registered once |
| task-329 | The lambda print spelling changed and one assertion still pins the old one |
| task-331 | Two case-study examples have failed at run time since before the last promotion |
| task-335 | The mnist case was written against the old range semantics, not broken by a regression |
| task-336 | A package that fails to compile reports only PASS_NOT_APPLICABLE, not the line in the library |
| task-340 | Add std::run as the step that runs the program and the default last step, and retire std::default |
| task-345 | edit/view grid: blocks-as-scopes steps 0-3, with a reading for each of the page's seven acceptance lines |
| task-348 | The forward-rule index cannot make a key for a module operator: find why (unsqueeze/concat), then bind the two laws |
| task-352 | edit/view lowering: the draft from open(f) must reach commit through a hidden name, and an inner block head must bind as a Graph handle |
| task-361 | opt::inline in Camel: a graph kernel that expands a call, the pass, and the cpp/camel pair |
| task-384 | `task-229` 的 9 条甲：facts 按版本线身份键控后 `graph_values.*` 的 fvm/jit 观测面变了 |
| task-386 | `capacity.growth_tf_gc_stress` 真红：`std::tf` 路径 n=500 自身失败，疑条目跨版本存活时连值一起留（graph 空间内存） |
| task-396 | C4 第三种轮数来源：无残差数组时重放正向非线性部分 + 计数得 n，取消该形态的诚实拒绝 |
| task-398 | 事实存储按版本线身份做键（收敛线）：先 ASAN 拿越界行，0/42 + capacity 连续 3 次 18/18 + 与旧店逐项对照 |
| task-405 | 块形式 `edit d = p { … }` 带不动一次编辑：块体内 `graphs(d)` 报"草稿已提交"、`erase` 直接 SIGSEGV |
| task-416 | fvm 间接调用元数不匹配以 `SIGABRT` 收场（`fastvm.cpp:266` 的 `Guarantee`）：改成与 nvm 同形的故障诊断、非零退出，不许 `exit 134` |
| task-430 | bf2ce99171 上的收尾读数：容量连续三次 + 42 次复跑（与旧基并排） |
| task-434 | 三条落后车道分支的判定：逐笔等价性 + 三类归档（只打标签不删） |
| task-436 | bf2ce99171 容量三次（-Jobs 1，带负载原文，不重跑到绿） |
| task-466 | 内核编辑原语：三份分支构造合一 |
| task-467 | 效应事实一份：第二刀 |
| task-504 | Lower find/race comprehensions into EACH nodes with Join=First/Fastest |
| task-507 | `registry.docs_complete` 的 28 条模块例子语义错：逐条归属（例子过时 / 机制有洞） |
| task-508 | 慢层与记录面的系统清查：哪些“快层绿、慢层红”还藏着（逐项只读检查 + 原文 + 归属） |
| task-509 | 独立复现 `growth_budget` 的隔离实验（85/88/242/4204 节点、0.23/0.17/0.18/51 s） |
| task-510 | `lane/opt-effect-order @ ea5518d350` 的四处注释引用带去日期的报告路径 ⇒ 第三道长红，订正成不随日期过期的句子 |
| task-511 | `feat/` 两个最大盲区计划（`linear/fvm_nvm_diff` 109 格、`tutorial_examples` 69 格）的第一次当晚读数 |
| task-513 | `type_identity.corpus`：四条“编译器说同一类型、图说不”的断言——先判真伪，再决定改编码还是记卡 |
| task-515 | `feat/examples` 的 8 条慢层真红：在当前尖上逐条复现并归因（只读） |
| task-518 | `ast_record`：加一条只查“本次改动过的 `.cml`”的快层用例（几十毫秒），整树留慢层，desc 改准 |
| task-519 | 悬挂提交 `31f7fed0bd`（`with-args-match`，枝已不存在）：先判是否已进 integration，未进则重开枝取验收读数 |
| task-521 | 格 1（规范化遍历不终止）04:00 读数：5 个 `rc=139` 程序逐个退出码 + `--canonical` 输出是否逐字节不变 |
| task-525 | 验证 `--changed` 在合并位 gate 路径上读的是正确基（`CAMEL_TEST_BASE` 两读） |
| task-530 | 格 7 取证：11 页答复（`D-1129-004`）与每日审查第 1–7 条，逐项判“已落地/半落地/未落地” |

