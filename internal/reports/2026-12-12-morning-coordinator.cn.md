# 2026-12-12 上午协调者报点（北京时间 10:00）

本页记 12-12 凌晨到 10:00 这一段：四笔落地、发布闸读数、slow 层缺口、两处"读数语言"缺陷、以及我自己被读数否掉的几处判断。

## 一、发布闸与晋级

- 晋级 **203**（08:33–08:39）：`new_reds 0`、`unattributed []`、`vanished 14`、`known_by_card []`、`libraryReds []`；`crashed 0`、`timedOut 0`、红表 `signal` 行 0。**201=10 → 202=2 → 203=0**。
- 覆盖：12 个后端读数（`all`，因为 `growable.cpp` 被动）、`backEndsNotSelected 0`。
- `develop 1b8aa80955 → bb149b341d66`；`integration` 随后由文档批推到 `ad2bc71f8440`；tag `promotion/203`。
- **发布闸仍绿**：`新增崩溃 0 / 新红都有卡`。整快层的最后两条 SIGABRT 已消失。
- 一处**未归因**：`feat.modules.onnx_cc_backward cc_backward_residuals.nvm` 在 202 红、203 绿，**不在我的消失名单里** ⇒ 记"消失但未归因"，不算任何人的修复。

## 二、四笔落地（昨夜到今晨）

| 工作 | 提交 | 读数 |
|---|---|---|
| `1091` 元组没有布局 | `de7b3cf0a0` | `compile 1 of 1` |
| `1093` opt 节点计数 | `bb149b341d` | `compile 1 of 2`、`ast_hashes` 1 行 |
| `1089` 双等号诊断 | `bf96971d46` | 点名 slow 条目 PASS 37.10 ms |
| `1074` 第一批（用例） | `5b472e0255` | `builds 0`、`ast_hashes` 8 行、`moved-entries` 0/0/0 |
| `1074` 第二批（用例） | `c0832dabac` | `builds 0`、`ast_hashes` 1 行、`moved-entries` 0/0/0 |

`integration` 现尖 `c0832dabac`；`develop` 仍 `bb149b341d66`（下一次晋级才快进）。

## 三、slow 层：发布闸只看快层，这是结构性的

读数（0 构建，`origin/integration 306cb9f83c` 的导出副本；口径与 `tier-report.mjs --tier slow` 逐字对上）：

```
slow 条目          2420 条 / 253 个计划 / 1054 个 case 文件
计划默认 fast、条目自己 slow   1662 条 / 171 个计划   ⇐ 晋级选择器结构上看不见
最近一次整层 slow   12-11 02:01（fast+slow，29.2 分钟，108 条红）
12-11 两趟合计      127 条 slow 红，今天的晋级红表一条都不含
钉图/钉导出         306 条（jgir 65、golden 202、snapshot 203、compare_to 36）
量级               整层 slow 约 10–20 分钟（8 并发、tangshan88）
```

**点名读过的 34 条"从未被任何本机记录读过"的 slow 自检**（1 次构建、`total 34 / pass 24 / fail 0 / skip 10`）：

- **24 PASS**，其中 `process_traces_commits`（2.01 s）、`merge_batch_shared_check`（1.36 s）、`promotion_record_new_reds`（469 ms）三条 ⇒ 本时段的"提交与记录"类读数可信。
- **10 SKIP，原因只有两句**：`have-windows.mjs` 判"本宿主是 linux，被测工具 Windows-only"（1 条）、`pwsh-selfcheck.mjs --probe／--probe-bash` 判"本宿主没有 pwsh"（9 条）。
- ⇒ **这不是排期问题**：闸门永远在 linux 构建机上跑，任何整层或点名跑都会命中同一句 `precondition not met`。这 10 条**从来没有一次真正的读数**，而它们量的正是宿主上放锁、同步槽、写回 AST 那一层——过去一个月出错最密集的一层。已开卡 `C-1210-1095`，判据是"在有 Release install 的 Windows 树上点名读，跳过数从 10 降到 0"，**不许改期望、不许改夹具**。
- **整层 slow 不跑**：要负责人批准（铁律 23），决策者的派工号不能代替；已报通道去要号。

## 四、判词落定的三件

- **`1091`**：约简本身没错，**访问要用成员的类型（`runTangent`，如 `float[][]`）**，不是元素的类型（`runElement`）；闸门 `typeEquals(runElement, stateTangent)` 只决定**要不要**约简，`addAccs` 一律用 `runTangent`。
- **`1093`**：`analysis.cml` 把轮数门控在 `len(nexts) == 1` 上，而 `1042` 之后 fill 会把同一个状态值列两次（状态槽 + 它的收集槽）⇒ 新规则：**按值判，不按位置/计数判**——"fill 列出的分量必须全都指向同一个值"；`two_variables` 仍须拒绝。
- **`1092`**：律层**给不出**长度，只能"被给"（操作数类型写明 extents，或算子自带长度操作数）。`std:struct/last_arr` 两样都没有（`builtin.cpp:714`、`__last_arr__` 只读一个操作数）；而前向值侧已经有这条律（`lastArrayVjp` 用 `len_arr` 从 `call.inputs[0]` 取长度）⇒ **要让它进律层只能改算子面，属设计层**。实测：写明 `float[4]` 仍被拒、`LAW_APPLIED` 为零、拒的是律的存在（`reason=unbound` + "the family holds no rule"）。
- **`1094`**：范围版 `fold` 的正文（`prelude.cml:1204-1206`）与声明返回类型不符而未被检查（`with` 泛型体不检查）；`let b: int[]` 过、`let b: int` 报 `DeclaredTypeMismatch`。**红线：不许给范围版加 `->last`**，正确形状是 `if len == 0 then initial else (loop …)->last`。

## 五、`1089`② 的内存读数：分不开，且是结构性的

同一条程序两限并排（`para/core/bootstrap_medians`）：

```
--spaces block_mb=2048 → allocs=32749 peak=1065212 KB reserved=2048.0 MB used=1048767 KB segments=13
--spaces block_mb=8192 → allocs=65527 peak=4211566 KB reserved=8192.0 MB used=4196991 KB segments=37
```

- `allocs` 是 **2.0×** 而限是 **4×**（半比例，同比例的是 `used`）；平均分配尺寸 32.0→64.0 KB 也是 ×2；失败请求 128→257 KB 也是 ×2 ⇒ **被反复分配的那个东西随可用内存放大**。
- `peak/used` 只有 1.016 / 1.004 ⇒ **"按轮复制后丢弃"被否**（真丢弃会留明显峰值）。
- **判词**：`reserved = limit`、`room = 0`、`used/limit` 两次都 50.0% ⇒ **碎片 + reserved 只增**；**"保留不释放"与"复制并保留"在现有读数上是同一件事**——`SpaceUsage`（`growable.h:117-124`）六个字段里**没有任何释放侧计数**。要分开必须加 `releases_`/`releasedBytes_`，那是产品代码加计数，归设计面。
- 推断（非读数）：失败请求 ≈ 4 × 平均分配尺寸 ⇒ 失败块正是"下一次复制"的尺寸；若"每轮留一份"成立，`used ≈ 2 × 最后一份`、最后一份 ≈ 限的 25% ⇒ 正好在 `used ≈ 限的一半` 时失败，与两次 50% 吻合。

## 六、两处"读数语言"缺陷（比卡本身值钱）

1. **`refusal_text.cpp:482-485`**：除 `CallNoTranspose` 以外，**一切 transpose 原因一律记成 `cause="none"`** ⇒ 记录里那个字段**不能证明"缺律"**；真原因（`reason=unbound`、整句 "the family holds no rule"）只在人读的日志与句子里。**能被机器读的字段丢了原因。**
2. **`libraryReds` 只存诊断第一行**（`preflightLibraries`，`run-tests.mjs:944-993`）⇒ 报"某库编不过"时拿不到 `file:line`；且探针只 `import` 不调用，**泛型只在被实例化处才检查** ⇒ `libraryReds 0` 只证明声明编得过。

## 七、`1074`：用例迁移改成红表驱动（推翻我原来的做法）

- 全树普查：411 个 case 含值形式 `loop`、809 个站点；静态"候选"198 个 case（上界）。
- **但 203 红表 314 行 → 100 个 case，只有 23 个落在候选池，175 个候选仍绿** ⇒ "静态形状像旧主张"不等于"现在是错的"（产品还没交新形状）。**整批扫会改出一堆没有读数变化的提交**。
- 23 个里：**9 个 case / 21 条是旧主张型**（其余 14 个是产品侧，改了白改；其中 3 条从 `1074` 划到 `1078`）。
- 两批把 **21 条全部落地**：6 个真迁 + 2 个**半迁且写明原因**（`operator_for` 的流站点、`while_effects` 的 `drain`：恢复旧写法，并在 case 注释与计划 `desc` 两处写"这一格今天是状态、设计说该交流、等产品"）+ 1 个 D 形里夹的 `while` 声明问题。
- **一条不对称读数**：`while`-only 单状态交"各轮状态的序列"，**多状态交"状态元组本身"**——同一种构造两种交付形状（归 `C-1210-1084` 那一族）。
- **验收方式**：下一趟晋级（204）逐行核 203 红表里点名这 9 个 case 的每一行；已让车道**先写预测表**再等真值——**对的记下、错的更值钱**。

## 八、今晚被读数否掉的、我自己的判断

1. **族 C 三条** → 是**两条**：晋级表里只有 `.runtime.nvm`/`.macro.nvm`，`.tape` 来自某条车道自己的 854 条表，且它 `tier = slow` ⇒ 晋级不启动它。
2. **`ast_hashes` 该动 6 行** → 真值 **8 行**：两个"未迁"的 case 是**半迁**，各保留一个已迁站点。**"未迁"指站点，不指文件**。
3. **用例批判据写 `compile 0 of N`** → 工具真话是 `no compile: none of the batch's N file(s) is a path the build reads or a script the build runs`（`builds 0` 是后果）。**判据要写工具原句。**
4. **"把 `linear.loops` 与 `linear.fvm_nvm_diff` 同 case 合批"** → 这 23 条里**没有**这两个计划的主用例；今天真正跨计划共享的是 `fannkuch_v1_original.cml`（`compile.ssa_lowering` 1 条 + `regress.nested_loop_stale_read` 6 条）。
5. **"13 段 × 8 MB"** → 8 MB 只是首段初值；`nextSegmentBytes`（`growable.cpp:137-143`）按倍增、封顶 `maxSegmentBytes = 256 MB`，13 段与 37 段都按公式核对过。

## 九、口径

- 探针前先交"我要碰的符号与类型清单"（字段真实类型、计数器是否真在该结构体、格式符与实参宽窄、这行是否真会进它要观测的路径）——**一次构建买一次读数**。
- 一条判据写下来时要能回答"什么情况下它会红"；答不出来的不是钉子，是占位。
- 判"某个数该不该动"只写**一一对应关系**（每个被改的文件一行），不写绝对行数。