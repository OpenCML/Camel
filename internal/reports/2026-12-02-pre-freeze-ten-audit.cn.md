# 冻结前十项对账（12-02 09:05–09:25）

本页是 `internal/plans/2026-12-01-18-to-06.cn.md` 第二节"冻结前缺陷"那十项在**当尖**上的对账。
未跟踪页：由协调者入库；本页之外没有建枝、没有提交。
**性质**：元层记录（只读审计），不改任何计划、不改任何断言、不主张修法。

## 一、口径（每行读数都按这一段复现）

- **尖**：`origin/integration = 0f80fdc1baa7be34711cc2da91f765ee131f3189`（`git fetch` 后确认）。
  已含 `7665286b31 Merge lane/cc-profile-gpu-expectations`（那辆 GPU 车落地**之后**的读数）。
- **树**：`D:\Projects\Camel-wt\ten-audit`（`git worktree add --detach 0f80fdc1ba`），
  `git status --porcelain` = **0 行**，全程只读。
- **二进制指纹**（每条读数自带，取自运行日志的 `[STEP]`/`[provenance]` 两行）：
  - Release：`out/latest/build-info.json` `0f80fdc1ba (clean), 1414 source files, fingerprint 47752cbd1622,
    options 3181e491475b (defaults)`；artefact `camel` **sha256 983508b8bc09**（十几次运行同一枚）。
  - Debug：`out/debug/build-info.json` 同一 fingerprint/options；artefact **sha256 e4218bd08ec2**，
    built `2026-12-02T09:19:18+08:00`。
- **命令**（本机 Windows，不本机构建）：
  `pwsh -NoProfile -File internal\tools\camel-remote.ps1 -Path D:\Projects\Camel-wt\ten-audit
   -Plan <计划路径> -Tier <fast|all|debug> -Jobs 8 -NoGpuWatch -QueueOnTreeLock`
  （Debug 那一行另加 `-Config Debug`；`-Tier debug` 让 runner 读 `out/debug`）。
- **运行数与负载**：Release 读数共 **12 次**运行，**全部 `exit 0`**，`build 15 s`/次，收尾 1m load
  **18.2–21.1**。另有两次 `test/plans/probe/refleak` 以 `fast`/`all` 试跑，因该计划条目只声明在
  `debug` 层而"未选到任何用例"`exit 1`（作废，不计入读数）。Debug 那一次 `exit 1` 是**预期的红**，
  见第 ⑥ 行。
- **profile 口径**：十项里**没有一项**以 profile 计数为判据；本页所有读数都在 **Release** 构建上取
  （构建配置 `Release`、`build 15 s`）。因此"Release 上计数被 `if constexpr` 折掉"这件事对本表
  **不产生任何一行两口径判断**——反过来说，若某一行实际依赖只在 profile 里存在的计数，它在 Release
  上必红，而它们全绿。

## 二、十行（8 列）

| ① 事项（原文） | ② 判据（原文） | ③ 当尖读数 | ④ 判词 | ⑤ 经手 | ⑥ 枝 + tip sha + 是否进 integration | ⑦ 进尖那笔 + 合并提交 | ⑧ 12-03 18:00 单项回退风险 |
|---|---|---|---|---|---|---|---|
| 程序里调 `std::run`/`std::nvm`/`std::fvm` 打死进程（递归过深，求值的是 `__root__`） | 驱动程序里 `m::main->std::run` 只跑一次、输出与命令行一致、exit 0，返回执行后剩下的函数值；nvm、fvm 同样；整串 macro→opt→run 与命令行一致。修不好就改成点名拒绝 | `-Plan test/plans/feat/runtime/pass_call_in_program.plan.toml -Tier fast` → `[SUMMARY] total: 5, pass: 5, fail: 0`，`[PASS] runtime.pass_call.run_in_program 46.48 ms`、`.nvm_in_program 31.42`、`.fvm_in_program 37.95`、`.non_executing_pass_in_program 28.95`、`.run_after_opt`；`exit 0` | **绿** | `lane/program-pass-call`（旧 `lane/pass-entry-from-tip @ 1bc790cb09` 已弃：fvm 曾 SIGSEGV） | 已进尖；枝对象已随合并清掉 | `a15116a2e4 Merge lane/program-pass-call` | **低**：三段判据都在计划里，全绿 |
| 导出三处：`std::gir` 与 `std::jgir` 点边不一致；程序内 `jgir<canonical: true>` 参数不生效；binary-trees 上 `jgir canonical` 挂死 | 两条导出出自同一份点边枚举；程序内外 canonical 输出逐字相同；binary-trees 25 s 内出规范形 | ②`-Plan test/plans/feat/compile/pass_call.plan.toml -Tier fast` → `total 5 / pass 3 / fail 0 / skip 2 (jit,nvm)`，`[PASS] jgir_canonical_from_a_call 38.25`、`[PASS] jgir_canonical_from_the_word 33.39`；③`-Plan test/plans/feat/compile/gir.plan.toml -Tier fast` → `total 5 / pass 5 / fail 0`，含 `[PASS] canonical.recursive_program_terminates`（binary-trees `max_depth=2`，计划内 25 s 超时） | **绿 ②③；① 无钉子、靠人工对拍**（不是绿）：①"点边枚举一致"是一次性对拍（gir DOT 去 ARGS/EXIT 后数点边 vs jgir JSON），**仓内没有计划入口**，只读口径下不另写探针 | `lane/misc-gate-and-export`（加程序内 canonical 用例与 golden）；`53ca3f0a90`（gir 端口定义） | 已进尖 | `2d2b130652 Merge lane/misc-gate-and-export`；`53ca3f0a90` | **中**：②③ 有钉子；① 无钉子，若有人重做对拍可能翻出不一致 |
| `std::cpp`：按名字找 `main`（`std::opt` 之后整列被拒，b1/b2 也是）；`enum` 撞 C++ 保留字；c2 链接失败 | 入口取流水线交来的入口函数值；9 个程序 `std::opt std::cpp` 输出与 `programs.tsv` 一致，b1/b2、a2 能出；c2 定位到未定义符号后报 | `-Plan test/plans/feat/trans/cpp.plan.toml -Tier fast` → `[SUMMARY] total: 45, pass: 45, fail: 0`，`exit 0`；`[PASS] main_after_devirtualize`、`computed_top_level_after_devirtualize`、`named_struct_types`、`agree_with_fvm`、`link_line_keeps_the_compilers_stdlib` | **绿（机制面 45 条）；"9 程序对拍"无钉子、靠人工对拍**（不是绿）：对拍由 `benchmarks/rq1/matrix/run_cell.sh` 驱动，无计划入口 | `lane/std-cpp-entry`；`lane/cpp-enum-identifier`（a2 的 `enum`） | 已进尖 | `7bf0db084c Merge lane/std-cpp-entry`；`0ff67cbb3c Merge lane/cpp-enum-identifier`（批次笔 `298255c317`） | **低-中**：机制面全绿；逐格一致仍是人工读数 |
| `std::opt` 在 a3 上提交冲突访问未排序的图（`PassEffectOrder`） | a3 走 `std::opt` 通过，feat/opt 无新红 | 后半：`-Plan test/plans/feat/opt -Tier fast` → `[SUMMARY] total: 1222, pass: 553, fail: 0, skip: 669`，`exit 0`；前半（a3 本体）：**无钉子、靠人工对拍**——仓内只有 `benchmarks/smoke` 的 `benchmarks.rq1.a3_queens`（走 `std::fvm`），没有 a3 + `std::opt` 的计划入口 | **半绿**：`feat/opt` 0 红已取到；a3 本体**无钉子**，未跑（上一版读数由别的车道在 `024bbd9cda8` 上取） | `lane/opt-spec-arg-pairing`（其 `PassInternalError` 修把 a3 的 `std::opt` 带绿）；早期"优化器缺陷"的判定被更正为不成立 | 已进尖 | `28ea85edad Merge lane/opt-spec-arg-pairing` | **中**：a3 本体今天没有钉子用例，回退判不了 |
| pass 里 `len(Map)` 读到垃圾值 | 定位表示不符之处，在产出处修；修不了就点名报错 | `-Plan test/plans/feat/compile/collections.plan.toml -Tier fast` → `[SUMMARY] total: 113, pass: 47, fail: 0, skip: 66`，`[PASS] len_of_map_is_its_items.fvm 22.53 ms`；`exit 0` | **绿（口径限定）**：**这不是"在产出处修"**——查实的是**遍里那条不可达**（`Map` 进不了 pass 的 `with` 参数），落地的是成对读 `len(m)`/`len(m->items())` 的钉子用例。判据原话写的是"在产出处修；修不了就点名报错"，两种都没做，第三种做法（查实不可达后钉住）被记作绿 | `lane/len-map`；`lane/len-map-comment` | 已进尖 | `b2f6a36d26 Merge lane/len-map`；`5a054f9e56 Merge lane/len-map-comment` | **低**，但**读数页必须带上面那句限定**，否则会被读成"改了产出处" |
| 求导捕获变量 SIGABRT（模块静态区持有做成计划里的显式所有权） | 四格全过、Release 不 abort、`.macro`/`.opt` 都绿、闭包族的盒在最后一次使用后归零 | 四格：`-Plan test/plans/feat/modules/autodiff.plan.toml -Tier all` → `[SUMMARY] total: 296, pass: 239, fail: 0, skip: 56, known failures: 1`（known 是 `second_order_refused_vjp`，与本项无关），`[PASS] grad_captured_var_written.default 58.22 / .macro 60.96 / .macro.opt 130.55 / .macro.fvm 36.60`。**盒归零（Debug 装置）**：`-Config Debug -Tier debug -Plan test/plans/probe/refleak.plan.toml` → Debug 构建 **exit 0**（`[SPLIT] build 30.0 s`，`out/debug/`，artefact sha256 `e4218bd08ec2`），计划 `[SUMMARY] total: 32, pass: 7, fail: 1, skip: 24, killed by a signal: 1`；**红**：`[FAIL] probe.box_of_a_round.released.fvm 212.14 ms` — `[INFO] expected exit 0, got signal SIGABRT (rc=134)` | **红（盒归零未达）**：四格绿，但**盒在最后一次使用后没有归零，直接 abort**（`rc=134`）。**已归因（当尖 `de566e1866` 复现）**：`Camel Invariant Violation … module.cpp(106) … Guarantee: !handle->disposed() … Reading: a Ref box that is still read has been released: the plan's release point is misplaced (exec_plan.cpp, the LOOP slot and applyRefEntriesForLoopExit)` ⇒ 分类是**"已释放的盒被再读"**（释放点太早），不是漏释放：`state::get(last)` 在循环之后读，而 give-back 行铺在 LOOP 节点位置、离开循环就跑。**不是回归**：在自称"已绿"的 `266c431650` 自己的树上 Debug 重跑，同一 abort 原样出现（`total 8 / pass 7 / fail 1`），守卫 `88f8cf74db`（11-28）比那句注还早两天 ⇒ **那句"已绿"从未被 Debug 证实过**。**不能局部修**：`exec_plan.cpp:1624-1634` 自述这个形状 "cannot answer"、保留值"trades the double release for a leak of every round's box"、要答它需要 "a per-round version of the value in the representation"，并写明该 probe "stays red until it is answered there"。**另**：该 plan 是 `tier="debug"` ⇒ Release 闸门永远看不到这条红（从 11-28 至今无闸门在守）。另有一条必须写进页的事实：该用例在 `b59dcd8fea`（"module 顶层 `var` 被拒，四条按旧形状钉的条目重录"）已从"模块静态区 `var`"改写成 `state::ref` 形状 ⇒ **四格绿钉的是重录后的程序，不是原形状**；原形状的读数点在 `probe/refleak` 里，今天读到的就是这条 SIGABRT | `lane/autodiff-return-sink`（随后 revert）、`lane/autodiff-member-reads`；收窄版 `lane/autodiff-return-sink-narrow @ d0514c78c1` **未进尖** | `7b9eca0a16` 与 revert `83146ae49a` 都在尖；`d55e770d23` 在尖；`d0514c78c1` 未在尖 | `7b9eca0a16 Merge lane/autodiff-return-sink` + `83146ae49a Revert` + `d55e770d23 Merge lane/autodiff-member-reads` | **高（红，但是"已知缺口"不是"回归"）**：判据第四段今天读数是 SIGABRT；按源码自述这是**表示层缺"上一轮的值"这一行**，在给出该行之前该 probe 保持红 ⇒ 记缺陷、不记回归，回退时要说明"四格绿是重录后的形状"；`refleak.plan.toml` 顶注"已绿/是 guard"与事实相反、同 plan 条目 `desc` 又写 "RED on purpose"（三处口径不一），改注已批：三处统一成"本条目在表示层给出每一轮的值之前保持红"（**只改注释、不动用例与断言**）；debug 层没有闸门守记"冻结后排每周一次读数、现在不加" |
| fold 超线性（单次 `graph.replace` 代价随图规模涨） | `replace` 单次代价与图规模无关；fold 20001 档不超过 10001 档的 2.5 倍，`GRAPH_STATS` 逐字段相同 | **未取（未跑）**：两段判据都是计时，口径是"计时一律在工作站净窗口"；且仓内无 20001/10001 档的计划入口（`git grep 20001 test/plans` 只有无关命中）。**已落的读数（`83043adeea` 之后，索引那一半已修）**：20001/10001 = **3.14×**（修前 3.88×）、替换单次 `14,270 → 15,119 ns = ×1.06`（子判据 (a) 达）。**四条已排除的原因**：① 扫描不是（线性、只有两轮；禁物化 `constant_budget=0` 时 20005 节点 755 ms、40005 节点 1600 ms）；② 轮数不是（worklist 两版都更慢 2.4–31.8×，比值 5.24× 差于 3.14×，判词是 `users()` 在草稿上线性）；③ 草稿视图不是（探针 `constant_inputs 0→1`，剩的 `opers: 1` 是锚定节点，`replace` 拒锚定）；④ 索引不是（`is_written_slot` 已改为草稿维持的 O(1) 表，比值 3.88×→3.14×）⇒ 剩下的 3.14× 是 **fold 骨架自身成本** | **读不到（未跑 + 理由）**；判据不改、不补读数 | `lane/fold-worklist`、`lane/perf-fold-quadratic` | 已进尖 | `273e31074c Merge lane/fold-worklist`；`865178d7ea Merge lane/perf-fold-quadratic`（`83043adeea`） | **高**：2.5× 保留、到点按"判据未达"记，页里写 **3.14×** 实状与四条已排除原因 |
| cse 重做（`graph` 模块补 `touches_variable`、`ungated`、属性合并、`reaches`） | 有车道空出来就做；判据同 W10：千级节点在预算内返回、与 C++ 逐字段相同 | 相等性：`-Plan test/plans/feat/opt/camel_passes.plan.toml -Tier all` → `total 57 / pass 43 / fail 0 / skip 14`，`[PASS] camel_passes.cse.after_inline.by_camel_jgir 292.33`、`.by_cpp_jgir 21.26`（整份 canonical 文档对拍）；`feat/opt` 整目录 `1222 / 553 / 0`。"千级节点在预算内返回"：**无钉子、计时、靠人工** | **绿（逐字段/逐字节相同）；预算段无钉子、靠人工** | `lane/opt-cse-map-v2`（`opt.cml` 按 C++ 的键合并、按节点不按位置）；`lane/cse-float-bits`（f64 位型相等） | 已进尖 | `0e32202727 Merge lane/opt-cse-map-v2`（批次笔 `f4022cd211`、`17145c9351`）；`7cc1a9d48d Merge lane/cse-float-bits` | **低-中**：相等性有对拍；预算那半是计时，未取 |
| E9 的 `rc10_seed186` 迁进 feat/opt/e9 | 今天还崩就列为冻结前缺陷 | `-Plan test/plans/feat/opt/e9.plan.toml -Tier all` → `[SUMMARY] total: 244, pass: 76, fail: 0, skip: 168`；`[PASS] rc10_seed186.without_the_pass.nvm 28.19`、`.opt_fold.nvm 147.62`、`.std_cxx_fold.nvm 31.27`、`.std_opt.nvm 111.25` | **绿** | `tmp-rc10-land` | 已进尖 | `aec6d7816c Merge tmp-rc10-land` | **低**：四条都在计划里，全绿 |
| 求导库效应次数复测（D-1201-106） | 三个程序库与引擎都是 1 次；有 0 次就是静默错，冻结前必须修或点名拒绝 | 钉子：`-Plan test/plans/feat/modules/autodiff_library_reverse.plan.toml -Tier fast` → `[SUMMARY] total: 128, pass: 69, fail: 0, skip: 59`，`[PASS] autodiff.effect_runs_once.fvm 181.78 ms`（该条逐字断言 `engine value=9.0 grad=6.0 writes=1` 与 `library value=9.0 grad=6.0 writes=1`）。三程序对拍：**无钉子、靠人工**（`benchmarks/rq3/autodiff/check.py` 驱动 `rnn_varlen`/`adaptive_ode`/`early_stop_train`，无计划入口） | **绿（钉子用例）；三程序逐格无钉子、靠人工** | 无人（纯读数项）；钉子用例在仓内 | 不涉及（读数项） | 不涉及 | **低-中**："1 次"有钉子；三程序那组格今天没复测 |

## 三、四条补充（协调者要求逐字写进页的两处口径 + 两处未取）

1. **⑤ `len(Map)` 的口径**：按绿记，但要写清——判据原话是"定位表示不符之处，在产出处修；
   修不了就点名报错"；实际落地是**查实遍里那条不可达**（`Map` 进不了 pass 的 `with` 参数）之后
   加的**钉子用例**（成对读 `len(m)`/`len(m->items())`）。**这不是修，也不是点名报错，是查实不可达
   后的钉子**，别被读成"改了产出处"。
2. **⑥ 求导捕获变量的两件事**：①Debug 装置读数：`probe.box_of_a_round.released.fvm` **SIGABRT
   rc=134** ⇒ "闭包族的盒在最后一次使用后归零"**未达**；其余七条 `probe.*.released.fvm` 绿。
   ②`b59dcd8fea` 把该用例从"模块静态区 `var`"改写成 `state::ref` 之后，**四格绿钉的是重录后的
   程序，不是原形状**——回退时不能拿"四格绿"当"原缺陷好着"。
3. **⑦ fold**：判据不动、不补读数（2.5× 保留）。到点按"判据未达"记；页里写**已落读数
   `20001/10001 = 3.14×`**（`83043adeea` 之后；3.53× 是已撤掉的 B 方案，不再引用）与**四条已排除原因**
   （扫描 / 轮数 / 草稿视图 / 索引），剩下的 3.14× 是 fold 骨架自身成本。
4. **"无钉子、靠人工对拍"的三处**：③ ① 点边枚举一致、④ a3 本体、⑧ 千级节点预算段（以及
   ⑩ 的三程序逐格）——**都缺计划入口，今天没有读数；不许写成绿**。

## 四、计数与判词分布

- **当天全绿且判据每段都有读数**：①②③⑤⑨⑩ 的**钉子段**（共 6 项的主干）。
- **红**：⑥（盒归零 SIGABRT）。
- **读不到**：⑦（计时，未跑，理由在行内）。
- **绿但有一段无钉子/未量**：② 的 ①、③ 的逐格对拍、④ 的 a3 本体、⑧ 的预算段、⑩ 的三程序。
- 结论：**到 12-03 18:00 会按"单项回退"走的至少两件**——⑦ fold（判据不可达）与 ⑥ 求导捕获变量
  （盒归零红）。

## 五、复现清单（每条命令都已在本页跑过）

```
1  -Plan test/plans/feat/runtime/pass_call_in_program.plan.toml      -Tier fast   total 5    pass 5    fail 0
2   -Plan test/plans/feat/compile/pass_call.plan.toml                -Tier fast   total 5    pass 3    fail 0  skip 2
2   -Plan test/plans/feat/compile/gir.plan.toml                      -Tier fast   total 5    pass 5    fail 0
3   -Plan test/plans/feat/trans/cpp.plan.toml                        -Tier fast   total 45   pass 45   fail 0
4   -Plan test/plans/feat/opt                                       -Tier fast   total 1222 pass 553  fail 0  skip 669
5   -Plan test/plans/feat/compile/collections.plan.toml              -Tier fast   total 113  pass 47   fail 0  skip 66
6   -Plan test/plans/feat/modules/autodiff.plan.toml                 -Tier all    total 296  pass 239  fail 0  skip 56  known 1
6   -Plan test/plans/probe/refleak.plan.toml  -Config Debug          -Tier debug  total 32   pass 7    fail 1  skip 24  (SIGABRT rc=134)
7   未跑：计时 + 无计划入口
8   -Plan test/plans/feat/opt/camel_passes.plan.toml                 -Tier all    total 57   pass 43   fail 0  skip 14
9   -Plan test/plans/feat/opt/e9.plan.toml                           -Tier all    total 244  pass 76   fail 0  skip 168
10  -Plan test/plans/feat/modules/autodiff_library_reverse.plan.toml -Tier fast   total 128  pass 69   fail 0  skip 59
```
日志：`D:\Temp\ten-audit2\<k>.log`（`1-pass_call_in_program`、`2-gir`、`2b-pass_call`、`3-cpp`、
`4-feat-opt-dir`、`5-collections`、`6-autodiff`、`6-autodiff-all`、`6-refleak-debug`、
`8-camel_passes-all`、`9-e9-all`、`10-autodiff_library_reverse`）。