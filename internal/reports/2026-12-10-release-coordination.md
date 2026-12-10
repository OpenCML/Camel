# release-0-3-0 协调读数（12-10 早）

本页只记协调者亲眼看过的读数与判断，不记印象。每条都给"在哪棵树上量的、量的是什么"。

## 一、晋级与尖

| 项 | 读数 | 说明 |
|---|---|---|
| `origin/develop` | `193618c7fc` | 晋级 173 发布后的 develop |
| `origin/integration` | `9a32377e26` | 07:49 把 `origin/fsh-dev` 整枝合入（`Merge origin/fsh-dev into integration`） |
| 晋级 173 读数 | 5540 cases · 5361 pass · 124 fail · 52 skip | `readings.total 5540` |
| `check-doc-links` | exit 0 | 每次晋级都带 |

### 晋级 173 的"18 条消失的红"是读法面造成的（已撤回为进度）

```
172 记录 backends.read = "all"   → readings.total 8209
173 记录 backends.read = "fvm"   → readings.total 5540（why "default (fvm)"）
                                  note: 1123 entries declare more than one back end (3801 copies); the reading names fvm,
                                        so the other copies are not read
⇒ 少读 2669 个副本
173 报 vanished_reds: 18 —— 18 条全是非 fvm 副本：jit 4 / nvm 11 / prl 3，无一条 .fvm
每条在同族 .fvm 上仍然红（两条表逐行对过，class 与 evidence 一字不差）
172 尖 abc66f0189 .. 173 尖 193618c7fc：13 笔、13 个文件，无一个 test/plans/**、test/cases/**、src/**
⇒ 不存在能修好它们的提交
反向：.fvm 面 only-in-172 = 18、only-in-173 = 0 ⇒ fvm 面收紧，没有偷偷变绿的 fvm 红
```

判断：173 的"新红 0"仍然成立，fvm 面确实收紧；但 **"消失的红"不能当进度**——记录里诚实写了 `backends.read`，比较却没读它（`baseline_note: null`）。已开卡（`C-1210-613`）。

口径（决策者 `D-1207-578` 定，工具层由他那边改）：**基线的红只有在"这次真读到同一副本且不红"时才算 `vanished`；没读到的另计 `unread` 并逐名列出；记录里写明两次各读了哪些后端。** 174 按 `all` 读。在这笔落之前，报点里不出现"消失的红"。

### 把账读平之后（同一批条目按 `-Backends 'nvm,fvm,jit,prl'` 重读）

```
18 条未读副本：**3 条已绿**（attempt.library.inline_opt 的 nvm/jit/prl，608 的 golden 修好，四后端都打 397:12）
              **15 条仍红**
entering.fallback_chain {nvm,jit,prl}            3   快照不符
entry.error_json {nvm,jit,prl}                   3   verification exited 1 / SyntaxError … position 725
loop_gradient.loop_array_append_gradient.nvm     1   expected exit 0, got exit 1
autodiff.{append_both_legs, loop_collect_grad, loop_collect_range,
          loop_collect_tangent, loop_in_place, two_loops}.nvm   6   同上
train_step.loss {nvm,jit}                        2   同上
⇒ 没有一条是"没在读所以假绿"：173 那天没读到，今天读到就红，class 与 172 一致
```

读数工具的两处陷阱（都已记卡，元层）：`build = ["release"]` 的条目在 Profile 构建下整条 `[SKIP]`、摘要只给总数不给名单（`C-1210-616`）；日志尾 `check-doc-links exit N` 是整趟退出码、不是 checker 红（`C-1210-617`）。

## 二、今晚新发现的一族缺陷：读数说"绿/无"时没人问它是怎么绿的

| 位置 | 它说的 | 实际 | 处置 |
|---|---|---|---|
| `stdlib-reference` 的 arity 检查 | `upload` 的声明 arity 是 4 | 机器给的 `with=0, norm=1`；它把描述句当位置表 | 改成信机器计数，`declared arity differs` 4→3，announcements 21→20（`5abbdde6e2`） |
| `--alloc` 读数 | 分配量相同 | profile 在调度 pass 之后根本没跑，两次"读数"取自空集且稳定 | 改成读 `std::profile` 的 JSON `allocations`，两次运行逐字相同 |
| `diagnostics-catalog` 的 `pinned_coverage` | `X is declared and no test mentions it` | 26 条里 **15 条用例就在那儿**，只是断言形式它不读（golden 页、`expect_*_contains`、`verify_script` 字符串、`.py`/`.mjs`） | 扩读取面（不改严格度）、动态 `RuntimeDiag::<kind>` 排除、8 条只在散文里的开卡（`C-1210-610`） |
| `check-operator-panic` | 同一仓库两处读法给出两句不同的话：`387 registrations are in a map no single module answers on` 与 `0 operators registered in 22 implementation maps` | 两者不是同一处判据/同一组输入 | 正在核出处行号与前置条件 |
| `namesInList`（`stdlib-reference:2507-2534`） | 名字列表 | 返回 null 就静默跳过 | 已记录，待改 |
| `gate 9` 的判决 | 红/绿 | 取决于读的是哪一句（见上一行） | 等 `f59009305e` 落尖后重读 |
| `stdlib-reference` 的"名字没比较"读数 | `not compared for 16 operator(s)` 后面四类相加 17 | 实际五类、相加 19；而 16 是**名字数**、19 是**停止处数**、`::<T>` 那类又是 **2 个名字背后 13 条签名** | 输出里加一行 `the stops, by the piece that made each one: 19 (a name that stops at more than one piece is counted once per piece)`；两个口径都写进读数 |

共同形状：**判据的命中范围比它声称的事实窄/宽，而输出读起来完全正常**。今晚的同族第 4、5 例。

## 三、读数的可信度：脏树普查

```
test/results/fetched/** 两天 1148 份读数里，583 份是在脏树上量的
（20261209: 545 份中 289 脏；20261210: 603 份中 294 脏）
N=1 175 份、N=2 163 份
脏在 test/plans 相关 390 份；含 zz-tmp-* / test/probe/* / _probe_own.cml / scratch* 的 237 份（那些文件没有任何提交收它们）
只脏在 src/ 153 份；跨子系统混合 60 余份
```

口径（决策者 `D-1207-575` 定，与协调者的验收口径一致）：

- 车道开发中在脏树上量是正常的；
- **合并与晋级的读数都在干净树上取**；
- **只有"拿脏树读数当判据交回"的才退回**；登记时须写泥文件名单 + 是否已提交 + 提交 sha。

实例：`streams` S1 两笔的四份读数全是脏树（`dirty: 2 files`，内容与提交一致）。补一次干净树 `-Tier fast -Jobs 8` 读数：`9201 / 5281 / 125 / 3791`，与尖上干净基线逐字相同、125 条红名单 `Compare-Object` 两侧为空 ⇒ **不再是"运气对上"，是复现过**。

## 四、合并队列（已核可排，按依赖排序）

| 枝 | sha | 笔 | 状态 |
|---|---|---|---|
| operator-panic reads registration tables | `f59009305e` | 1 | 无主，先落（门 9 的判决依赖它） |
| range-counting-form | `011ad51684` | 6 | 带卡 `C-1210-605`（split red） |
| machine-arity | `5abbdde6e2` | 1 | |
| streams S1 | `0c2433f884` | 2 | 含干净树读数 |
| member-init | `0efa078725` | 1 | `[PASS] tools.member_init.sweep` |
| graph-draft ledger path | `e2640009e3` | 1 | 放大验证：改回旧路径必红 |
| core-operator-protocol | `f22111a960` | 3 | 红 46→7、agree 377、协议 21 无空名 |
| stale golden lines | `a06aa83b56` | 1 | 改前 4 红→改后 4 绿 + 反向证明 |
| guard-count | `bcfe58e1ce` | 2 | |
| exceptions-keys | `7973baeb36` | 1 | |
| fvm-boundary | `7ced40209c` | 12 | 第三笔已提交，读数卡在构建机 TreeLock 队列 |

已撤：`e99d3e1c4f`（core-uri-protocol）——只改了头文件注释与 `:` 分支，`""` 工厂还在，单独合是半成品。

## 五、闸门与分支

```
未合 lane/ 分支 42（上限 40）⇒ 本轮不开新枝，只把已交回的合掉
工作树 78 棵；运行中车道 13（merge 2/2、dev 8/8、misc 1、buffer 2）
离题枝 16 条（多数其实有卡，缺的是事项里 branches[] 的登记）
已合未删本地分支 27 条（上限 20）
```

## 六、构建机

```
宿主 32 核、load 13.65–22.05、测试进程 15；并行 run 6
一条车道为了一次 permit 等了 40 分钟（TreeLock 队列，不是 CPU 饱和）
```

待核：谁持有 TreeLock 那么久——若持有者是已交回/已死的车道，放锁即可；若是一批叠树长跑，那是本轮的吞吐成本，要记账。

### 测试槽的 CPU mask 是 1 核（会改变 prl 层的判断）

```
产品诊断第一次把池宽印出来：`[taskflow] each 'main' runs the linear way: only 1 free worker(s) of 1`
—— args 是 `--threads 8`、plan 写 `cores = 8`，实际池宽 1
context.cpp:275-291  hardwareThreadCount() = sched_getaffinity(0) 的 CPU_COUNT
context.cpp:303-305  threadLimit() = maxThreads ? maxThreads : hardwareThreadCount()
taskflow.h:369-373   workerCount = min(max(1, threadLimit), hardwareThreadCount) = min(8, 1) = 1
⇒ 测试槽给进程的 mask 是 1 核；`--threads` 与 `cores` 都只是许可记账、不钉核
⇒ freeWorkerSlots() == 1 ⇒ 块路径常态化静默退线性（两个枝、两次 -Jobs 都复现，不是抖动）
```

后果：凡“并行才走到”的路径（块路径、fan-out 计数、并发分配）在这台宿主上基本没被跑到；`feat/para` 现有三条红（`leaves that met a peer: 0 of 8` ×2、`step 0 was still open when step 1 began`）在尖与本枝上逐字相同，既不能证明是坏的、也不能证明是对的。

已裁（`D-1207-579`）：**给核、不跳过** —— `cores = N` 按声明分配并钉掩码，不足就排队等、不悄悄降成 1；每条读数记 `cores=<声明> mask=<实际>`，`mask` 小于声明打警告。运行器由决策者那边改、落 `fsh-dev`；落地后 `feat/para` 那三条红重跑再判“真坏 / 测不出来”。

## 七、仍悬着的判断

1. 晋级 174 的后端面按 `all` 读（已裁）；`vanished` / `unread` 的比较口径与工具由决策者那边改，协调者不动工具。
2. `concurrent_alloc.prl_fans_out`：已裁"塑形"（轮间并行提供并发分配，顶层 fan-out 另成一条小用例）。
3. CPU 余量判据：已裁"退回 20 s 超时、把 `run-tests.mjs` 里 1/4 那条计时判据改成只记录不判（全局一处），墙钟超时照旧"。
4. `graph_draft_ledger` 认搬家（`--find-renames`）：已记卡，不急、不改工具。
5. 8 条只在散文里出现的诊断码：开卡，逐条写出路（补用例 / 具名例外 + 理由）。

## 八、读数方法：今天真正反复出错的不是代码，是“一个数没有说清它是哪个数”

四次都是同一形状 —— **数没错，量纲或前提错了**，而错了之后没人看得见，因为它长得像一句完整的话。

| 形状 | 实例 | 更正方式 |
|---|---|---|
| 名字数 / 停止处数 / 签名条数混在一句话里 | `the parameter names were not compared for 16 operator(s)`：16 是名字、19 是停止处、13 是签名条 | 输出里加一行 `the stops, by the piece that made each one: 19 (a name that stops at more than one piece is counted once per piece)`，两个口径都印出来 |
| 用 sha 判“是不是同一件事” | 12 条 try-exit 枝被判成“一条 trunk + 两份重写”；`patch-id --stable` 一算，三份核心 8 笔全同 ⇒ 实际是 1 份核心 + 各自独有 | 判“是否同一命题”一律用 `patch-id`；sha 只说明“那一刻的枝头” |
| 一次读数被当成常设事实 | “8 条无卡红”清单是 `461436898d` 那趟的分类结果，之后没重核 ⇒ 其中 `selection_ast_scope` 一直是绿、`order_direct_user.graph` 因期望改写而绿 | 底账要写“在哪个尖、哪一趟量的”；重核时逐条给原文行 |
| 半读半推 | 许可 4 张（跑手账本读到）、wall 40.04 s vs cpu 31.5 ms（读到）、实际 worker（跑手账本与 `meta.json` 都没有记录点）| 缺的那一项写“没有记录点”，不拿别的条目的读数顶替 |
| 读数说了真话但被当成没说 | `no [SUMMARY] … Treated as a failed run, not a green`、`refusing to run: a reading taken through a mirror that is not the tip … Nothing was measured.`、`an unread call is not a raise that does not happen`、`the reason is unknown and must not be guessed` | 工具已经在说这些话；听见它们，比再加一条检查有用 |

**由此落下的三条口径**：① 任何读数先问“什么时候、在哪棵树上、哪个构建模式、`-Jobs` 多少、`mask` 多少”；② “未取得 / 无法判定 / 没有记录点”是一等结论，不当绿也不当红；③ 判据的前提（那行代码、那项检查、那个 sha）要先核它还在不在。

### 工具该有的两种话

今天出现过两类完全相反的通道行为，值得记成范例与反例：

| 类别 | 原文 | 为什么好 / 坏 |
|---|---|---|
| **说自己拒了**（好） | `refusing to run: a reading taken through a mirror that is not the tip … Nothing was measured.` | 拒跑而不是照量；`Nothing was measured` 一句话把“这次没有读数”交代清楚 |
| **说自己没读到**（好） | `no [SUMMARY] found … Treated as a failed run, not a green` | 未读既不是 pass 也不是 unknown，它明说了 |
| **说自己在等**（缺） | `staging push phases …` 之后 40 分钟无输出；`-NoBuild` 因并发取头文件链接而 `exit 4` | 工具在等的时候不说在等什么；人只能猜是卡死还是排长队 |

决策者据此定了改法（`D-1207-591` ②）：`camel-remote` 在**staging 推送、取头文件链接、等锁**三处，每分钟打一行 `在等 X（已等 N 秒）`，超时说明卡在哪一步。**这三处正是今天白烧时间最多的地方。**

### 读数头里的两个 sha

今晚一份运行记录里同时出现两个 sha，谁也没核过它们的层级关系，于是没人敢用那组读数：

```
[camel-run] CAMEL_RUN be005a3c6429 lane=… branch=…
run.json    revision 9600550550
```

核清了：`be005a3c6429` 在本仓库**不是对象**（`git cat-file -t` ⇒ `Not a valid object name`），它是**宿主镜像/插槽树的标识**，不进 git，只说明"跑的是哪棵镜像树"；`9600550550` 才是**提交 sha**，可追溯。另外 amend 只换提交消息、不换 tree，所以"改前/改后"那两组读数里 revision 写的是 amend 前的 sha，对 amend 后的枝尖同样有效，不必重跑。

**通则**：读数头里两个 sha 并列时，先分"镜像的"与"提交的"，再谈"是不是尖端"。今晚两处误判（一次说镜像不是尖端，一次怀疑 run.json 记错）都出在没有这条区分。

### 读数只在某个时间窗口里存在（三个实例）

今晚三次把“此刻读到的东西”当成“一直都在的东西”，三次都错：

| 现象 | 我当时的结论 | 真相 |
|---|---|---|
| `/tmp/cppexec-standalone-*` 下的生成 C++，`find` 到路径、同一分钟内 `cat` 报 No such file | “取不到就算了” | 并发车道按公共前缀清理，把别人正在读的证据一起删了（`C-1210-656`） |
| 合并批的日志文件刚创建时 `Get-Content` 得 0 行 | “可能根本没起批” | `Tee-Object` 还在缓冲；文件在，只是没落盘。十分钟后 327 KB |
| 一件正在跑的批“十分钟没有新尖” | “可疑，可能卡死” | 它在第二遍 `--check`，30 余条生成物每条 4–6 s，主机 load 25+ |

**共同形状**：读数是**一个时刻的切片**，不是一条持续存在的事实。要判断“没动”，必须先排除“我读的那个东西还没写出来”“它被别人删了”“它此刻在别处”。

### `git diff --stat <尖>..<枝>` 在枝比尖旧时说的不是改动面

今晚 1 号位准备落批时报了一次 `56 files, +1569/−2685`，读者很容易把它当成“这条枝要删 2685 行”。实际相反：**枝比尖旧**，尖上后加的文件（`merge-batch-stop.test.mjs`、`-unread.test.mjs` 等）在枝侧根本不存在，于是以“删除”的形状出现在差里。

这条枝自己的改动只有 2 笔（`scripts/check-prl-item-disposition.mjs` +233、`test/…test.mjs` +153 那类）。

**用法**：读改动面要读 `git diff --stat <merge-base>..<枝>`，或读 `range-diff`；`<尖>..<枝>` 只在枝已经包含尖时才是改动面。**同一个命令，换一个左端点，读的是两件事。**

### 两个我自己的工具把戏，都演过一次

**一、`.Replace(old, new)` 在 .NET 里换掉的是**所有**出现，没有“只换第一个”的重载。** 我用它给一张卡插一段收口文字，结果同样的文字被插进了两条不相干的卡；随后清理时又用 `[ \t]*` 收尾，把被插行末尾的 ` | ` 分隔符一并吃掉，两行卡各断成两行。发现方式不是靠检查，是靠**读 `git diff` 时看见 `+ | 09:50 |` 单独成行**。

**二、算出了替换结果却没写回文件。** 一次批量改卡里我计算了 `$rc`、打印了“已替换”，但写文件时用的是**重新读进来的旧内容 + 新内容**，`$rc` 被丢掉 —— 文件没变，脚本却报成功。发现方式是半小时后复查某行行尾。

**共同的形状**：**脚本的自述不是产物。** 判据要落在 `git diff`、`porcelain`、行数上，不落在“已替换”“rc=0”这种话上 —— 这与今晚查过的 `diag=00000229`（碰巧对上的数）、`Tee-Object` 的 0 字节（还没落盘）是同一族。
## 两件事：锚没了要改，前提没了要关

摘锚的审计顺带核出两张卡，它们的**阻塞前提已经不在了** —— 这类不能靠改锚救，改了只是给一条已经消失的阻塞续命。

| 卡 | 原来的阻塞 | 现在 | 处置 |
|---|---|---|---|
| `C-1204-121` | “三处归属算法只过其一”（推前闸 `reading-record-check.mjs` 只对新红要归属；合并位 `batch-reading.mjs` 在 `new!=0` 时要求每条 `red=` 有 `attribute`） | 两个工具都已退役（`c677574b3d` 推前闸退役、`61d3540deb` 合并位读数闸退役）⇒ 缺陷随之消失 | **关**。**不要**把锚挪到 `merge-seat.md` —— 那会造出一个不存在的缺陷 |
| `D-1123-121` | “两条对照未跑成：卡在 `merge-record.mjs:113` 要 `diff.planSet.hash`” | `planSet` 在 `scripts`/`test` 下 **0 命中**（4 处全在卡里）；记录校验器 `promotion-record.mjs#promotionProblems()` 的字段表里**既无 `plans` 也无 `hash`**；而摘要本身还在、还更强 —— `promote.mjs#layerPlans()` 的 `plans.hash` 覆盖**排序后的列表 + 每个 plan 文件的字节**（注释原话：*a change inside a plan that leaves the list the same still changes the hash*） | **关**。留一句信息：计划集合摘要现在是 `plans.hash`，记录校验不要求它 |

**判法**：**锚没了但前提还在 ⇒ 改锚；前提也没了 ⇒ 关卡。** 报锚时顺带核前提，否则会把已死的阻塞留在板上，下一个人还会去修它。
## 金标行号类漂移的一般判法

先只读 → 只比行号 → 追成因 → 再改。

1. **先只读，不改。** 取失败那次留下的实测快照，与金标**逐行**比对，先把两个数报出来：总行数是否相等、不同行数是多少。行数不等或不同行数 > 1，先别谈“漂移”。
2. **只比位置。** 差异必须**只**落在 `文件:行:列` 的**行号位**上；同一行的诊断名、列号、以及其余每一行都要逐字相同。**任何第二处差都停手** —— 那是行为变了，不是金标旧了。反过来同样要防：**行号没变不等于没问题**（`N16 GATE` 那次的 `value_type` 由 `string` 变成 `void`，行号没动），所以这一关比的是“除位置外的全部字节”。
3. **追成因，别停在“改了它就绿”。** `git show <sha>:<源文件> | grep -n '<锚点>'`，沿“写下金标的那笔 → 当前尖”之间**每一笔动过该文件的提交**各取一次数。要能说出是哪几笔、各推了几行，并指出那几行加在锚点**上方**的什么地方（doc 注释、把 `#op` 声明改写成函数体这类“不改变行为的改写”是最常见的来源）。一次跳 4 行与 1+3 两笔，写法完全不同。
4. **再改。** 只改那一处；提交说明里写三样：**证据**（行数 / 差异行数）、**成因**（哪几笔、各几行）、“其余逐字相同”。顺手核一遍：同一改动是否已在别的枝上逐字存在（存在 ⇒ 后落即空操作，排队时先落基更新的那支）。
5. 一句话：**金标指向的是一行源码，源码可以因为“跟行为无关的改写”而移动；所以行号漂移要证明的是“动的是位置、不是答案”，而这个证明只能靠逐行比对 + 逐提交取数，不能靠“改完绿了”。**
## 今夜新增的四条判法（每一句都有当晚的读数撑着）

### 1. 尖在批中间前进，是合并工具要处理的情形，不是排班要绕开的情形
`merge-batch` 已经会处理这件事（`20d4ad5b00` 在尖上）：批跑到一半尖前进了，**只要新进来的提交不碰构建输入**，它就**原地重合并**，只重跑“输入真到了”的那几项检查，日志里写 `ran/skipped`。所以记录页这类提交落进来，**不该让批被拒，也不该让整批重起**。
**判法**：遇到“尖在批中间动了”，先看日志有没有 `ran/skipped` 这一行、批是不是照常在原来的树上收尾。**被拒或整批重起是工具缺陷** —— 贴原文报决策者，由他修工具；**不要用排班（谁先谁后）把它绕过去**，那会把缺陷藏起来，下一次换个形状再撞。
### 2. 一个修复对“引入它自己的那一批”天然无效
`8530a97381`（检查去重）随 `fsh-dev` 批加入。这一批的 check 条数是 **148 → 148**、重生成 **2 → 2**，看上去“没收益”。原因不是修复无效，而是**这一批跑的是批开始时的工具**（树 `3bdc71f0c4`，那笔是批里才合进来的）。**第一个能验它的批是下一批。**
**判法**：给任何工具修复判效果时，先问“这一批用的是修复前还是修复后的工具”。答不出，就先说“这一批无法判定”，不要写成“没收益”。

### 3. “没出现在某处”不能证明“推不出来”
打印器把泛型调用补成 `map::<int, int>(…)` 时，回读得到的是**不同图**。第一版的门槛是“某个类型实参不由形参承载就补”，而 `map` 的 `U` 只出现在返回类型 ⇒ 按这条规则必须补；补了反而错。原因是 Camel 的推断**会读调用所在位置的期望类型**（`let ys: int[]`）。
**判法**：实参里没出现一个类型，只证明它没在那几个位置出现，不证明推不出来。门槛因此收成“实参类型一个类型实参都不承载时才写 `::<…>`”。同形状的错今晚还有两处：金标行号的“分支读数当尖基线”、`mask=unknown` 被当成“宽度不一致”。

### 4. 一条红了几十趟的条目，可能是“从写下那天就不可能成立”
`run.exec.under.node.vm.refuses` 钉 `'hot_sync'`，而用例里 `main` 先调 `hot`、拒绝即结束 ⇒ `hot_sync` 永远到不了。它红了几十趟，每趟都被当成“待修红”。同一条目的**位置**也一直是所在函数的 `func` 行，而不是调用点——两件事叠在一起，让它看起来像“诊断点名称错”。
**判法**：处理红表时先问一句“这个期望在今天的代码路径上**有机会**成立吗”。回答“不可能”的陈条目要单独成类（普查已在跑），否则红表的基数本身就是虚的；修它们属于**修判据**，不是改期望凑绿。
### 5. 判“这一枝改了多少”只能用 `merge-base` 那一组数
同一个枝的两组数会差出一个量级：`git diff --shortstat <尖>..<枝>` 在枝落后很多时，把**尖上新增的东西**算成**枝删掉的东西**。今晚实例：一条枝按前者是 `53 files, +1403 −2037`，按 `git diff --shortstat $(git merge-base <尖> <枝>) <枝>` 是 **`5 files, +25 −7`**。`behind 51` 把它放大成了假象。
**判法**：报“枝的尺寸”必须写明是哪种差；判大不大只看 `merge-base` 那组。同形状的错今晚还有两处（“对尖的差”当“本枝改动”、分支读数当尖基线、`mask=unknown` 当宽度不一致）—— 共同点是**两个数看起来是同一件事**。
### 6. 检查去重的第一个生产实证：`148 条 → 5 条不同命令`
合并批的生成物检查原来是**逐文件**跑的：`gen-registrations.mjs --check` 一条命令换了约 140 个目录，于是同一批里出现 148 条 check。按命令去重之后，`603` 那批的 check 段是：
```
5 条不同命令，各跑两遍（重生成前的判词 + 重生成后的复查）：
  coverage-table --check ｜ diagnostics-catalog --verify-doc ｜ gen-registrations --check
  ｜ generate-pass-kernel-registry --check ｜ reports-index --check
逐条 `took` 行合计 14 行；`gen-registrations` 在日志里作为参数被列出 71 次，实际执行 2 次
```
**判它有效之前要先过一关**：`fsh-dev` 那批（引入这笔修复的批）同样是 148 → 148，看上去“没收益”。原因不是修复无效，而是**那一批用的是批开始时的工具**。所以“修复对它自己那一批天然无效”，第一个能验它的批是下一批。
**判法**：给工具修复判效果，先看**这一批用的是修复前还是修复后的工具**；两个批的 check 条数要按“不同命令数”比，不能按“逐文件行数”比 —— 后者在去重之后天然塌缩，比它等于没比。
### 7. 未合分支数从“闸”降为“读数”（`D-1207-620`）
今晚一度按“未合 `lane/` 超过 40 条不开新枝”办，四条车道因此被限在既有枝上、两条撞到“没有可复用的既有枝”的墙（一条批了新枝、一条先按例外批、随后又被撤回）。
决策者的裁定：**40 是管理读数，不是闸** —— 现阶段不往各处加关卡；**积压靠合并消化**（合并批现在每批 10 分钟上下），不靠不开枝。开枝不再逐条报例外，按事项编号直接开（`lane/<事项>-<描述>`），在报点累计“新开枝数 / 未合枝总数”。
**仍硬守的一条**：`check-layer-includes` 现在正好 **50（零余量）**，所以动内核/标准库装载边界的那类改动，**一条上层包含都不许新增**；冲突就停下记缺陷，不为绿改语义。
### 8. 推送卡在 `pack-start` 之后：抓现场的四个位置（`D-1207-625`）
那趟 `staging push` 卡了 30 分钟：`push gate: permit 0` → `waiting for the staging push (refs/camel-scratch/…)` → `staging push phases: gate=… ssh=… receive-pack=… advertisement=… pack-start=…`，之后零字节增长。**不要专门复现**；下次卡住时（等待提示每 60 秒报一次）**当场**取这四样，并回报 `hostname`：
```
① 工作站侧：git pack-objects 进程在不在、CPU 占用（`Get-Process git`）
② 宿主侧：`ps` 里 git receive-pack / index-pack / gc 的进程与已运行时长
③ staging 仓库里：锁文件（`*.lock`、`gc.pid`、`gc.log`）
④ `git count-objects -v`（对象数、打包是否失控）
```
判读顺序：**客户端打包慢**（①有进程且在吃 CPU）/ **宿主收包慢**（②有 receive-pack 或 index-pack 在跑）/ **自动 gc 占锁**（③有 `gc.pid`/`*.lock`，④对象数暴涨）。三者处置不同，先分清再修。
### 9. 引用一条读数，必须连它的“读于几点”一起引用
今晚一次误判的来源：插件快照的 `at` 是 **11:30:26**，我拿它对 11:57 的 git 状态，得出“面板读旧值”；而 `develop` 变成 `b81df0c45c` 是 **11:33:37** —— 那一拍之后 3 分钟。快照自己有 `at`，我没看它。
**判法**：报任何读数都写“读于 HH:MM”；跨过两拍就写“**旧读数**”，并说明它快照之后发生了什么。反过来也一样：拿一个时刻的读数去解释另一个时刻的现场，是今晚反复出现的“半读半推”。
决策者那一侧的修法是把“读于 HH:MM / 旧读数”写进提醒文字本身（读数不变），落 `fsh-dev`。
### 10. 红表数字下降，要分两栏
普查把 174 红表的 142 行判成：可修的红 66 ｜ ① 顺序/可达性 4 ｜ ② 旧拼写判据 61 ｜ ③ verify 机制陈旧 6 ｜ ④ 用例前置形态被收紧 5。也就是 **76 行（54%）是判据写错了**，不是待修的红。
② 那 61 行有**一个**根因：一次改名（核心算子的协议前缀从空变成 `std`）没有跟改用例。改的口径是 **“期望写今天的拼写”** —— 用例源码里 `#op(':op/…')` 一并改，**不给旧拼写留兼容**；每条改动必须引**那次运行自己的 got 侧**（`expected ":op/add_l" got "std:op/add_l"`），不许“看起来该是这样”。
**报点的规矩**：下一次晋级的红表会变小，但那个数要拆成两栏报 —— **“判据修正掉的行”** 与 **“真修好的行”**；把两者并成一个下降数，等于用改判据的收益冒充修缺陷的收益。转绿的行从红表与卡里一并删掉；改完仍红、且是**真行为差异**的，另开卡。
### 11. `restored` 里出现登记过的生成物，不是缺陷信号
槽位树的 provenance 出现 `restored restoring <槽树> to <tip>: discarding 1 change(s): test/selection/coverage-table.json` 时，**先别问“哪一步在写那份入库的生成物”**。查过的结论：写者只有它自己（`scripts/generated-files.json` 的 regenerate，由合并位的生成物步骤在**自己的树**上跑完即提交；以及人手工跑），运行器、`check-generated.mjs`、`camel-remote -Generate` 都不写它（后者只跑标 `host` 的条目，这张表没有）。槽位树里那份改动来自**被镜像过去的车道树**：车道为了让自检绿，手工重生成了一次，而生成物不许随枝提交，于是留成未提交改动，`restored` 把它当残留丢掉。
**判法**：这一行是痕迹，不是缺陷；它经常出现。要问的是“那棵车道树是不是手工重生成过”。
两种治法（让自检用 `--out` 写到临时路径；或让 `restored` 对登记的生成物单独一行）都评估过，**现在不值得改工具**。
### 12. 判“已并入”只能用当尖的 sha，不能用各树自己的引用

一晚上撞了两次“读的是旧引用”：一次是面板快照的 `at`，一次是**工作树里的 `origin/integration`**。后者更阴：每棵树自己的远端引用会落后，于是 `git merge-base --is-ancestor <枝头> <树里的 origin/integration>` 会把**已并入**读成**未并入**（实测：`tool-fsh` 被判“未并入”，改用当尖 `582e0acc9d` 重判是“已并入”）。

同一晚还有第三种读法错：`git -C $pwd merge-base …` 把 `$pwd` 当成目录名传给 `-C`，于是所有行都报“未并入”。判据错的时候，读数看着完全正常。

⇒ 判“这条枝进没进 integration”只有一个输入：**当尖的 sha**（`git rev-parse origin/integration` 取到的那个 40 位），而不是某棵树里的引用、也不是上一个命令留下的变量。
## 九、12:00–13:00 这一段：读数把三张卡的前提各改了一次

### 684/693：`merge_sort_small` 的 `0 of 8` 不是预留、不是池子、不是计划边

一份逐图台账把三个候选一次读掉（profile、`stats=true`、`-t 4`）：

| 候选 | 读数 | 判 |
|---|---|---|
| 预留被上层花光 | `asked=81 taken=65 in_place=16`，65 份全在 `prelude::range_nth`(64)+`range_count`(1) | 不成立：递归层 16 次询问**全 `in_place`** |
| 池子不够 | `-t 2` `81/0/81`；`-t 4` 与 `-t 8` 都是 `81/65/16`，wall 三次都 40.00 s | 不成立：宽度不参与判定 |
| 计划把兄弟排成先后 | `678` 的规则把“第一次被读”落在绑定项；把字段挪到后面读**仍然 `0 of 8`**；改成单值返回才 `8 of 8` | 不是计划边：是**多字段返回值的物化拷贝** |

⇒ 机制三条叠加：递归层的询问被 `callerWaits` 早退；交出去的调用在**元组解构点**立刻被等回；`sort_leaf` 在尾位是尾调用、永不交出。
⇒ 叶子时间线是硬证据：每片整整 5.000 s、`met 0`、相邻两片只隔 0.13–0.5 ms ⇒ 串行链，wall = 8 × 叶子超时。
⇒ `fanout_all=true` 是上界：`forced=81`、`8 of 8`、73 ms。

**这张卡因此分成两件**：`C-1210-693` 走产品侧的 arm 修法（未合枝 `570` 上 `merge_sort_small` **PASS 72.51 ms**）；`C-1210-700` 走值表示那一格（物化拷贝不该算“第一次被读”，汇合要落在拷贝的读者处），判据是“不靠 570 也 `8 of 8`”。

### 687：12 行里 6 行绿、另 6 行换了新墙

`ruleKeyOf` 的 core 分支在 `op/` 与 conversion 都不成立时先问 `writtenName`（1 文件 9+/1−），`append_arr` 那 6 行转绿；余下 6 行撞 `std:struct/copy_arr`（律在、键无）与 `std:tangent/zeros_arr`。
线里还有一次自我更正：第一步说“plain 缺 `declareCallForm`”，读数反驳 —— 只加内核那 9 行就绿了，`builtin.cpp` 一行没动。

### 697：判据与它自己的用例互相排斥

`kg` 是节点种类本身（`region_effects.cpp:55`；`:25-36` 纯映射），而推导式图上一律是按下标收集的 `LOOP`（`docs/design/repetition/README.cn.md:52`），`repetition.ordered="comprehension"` 正是那个记号 ⇒ 那行不矛盾；但判据要 `kg=EACH` + 两条 `condRegion=`，而 `condRegion=` 只对 EACH 印、用例全是推导式 ⇒ 那两条永远印不出来。改用例、判据不动。

### 699：以为缺、其实有（第五个“没搜到 ≠ 不存在”）

先搜 `NativeDeclarationForeignOperator` 与两个**不存在**的名字，判“缺一格”；再搜发现 `test/cases/compile/native/missing_module.cml` + `native.declaration_not_loaded`（`0x0300017C`）就是那一格。顺便解释了一个现象：自建的 `#op('demo:nope')` 除正确诊断外还会追加 `Unresolved reference`（被拒的声明不再给出名字），这正是现有用例不带 `main` 的原因。

### 三条闸门/量具读数

1. **`check-node-kind-switch` 的 `knownOutside` 是旧账**：守则写“每天跑一次”（`merge-seat.md:64`），但那个接法从没上线（`handoff-coordinator.cn.md:78`）⇒ 全树读数自那批 stdlib switch 出现后没再取过。按真规则（`home-ownership.mjs:194-205`，home = 枚举声明文件 + 目录子树 + split 谱系）重算：种类 switch 23 处**全在 home 外**、种类读 572 全在外、`dataIndex` 读 451 里 home 内只有 6 ⇒ **home 内今天一个种类分派都没有**。
2. **合并闸的“记录”口径按目录判**（`internal/reports/`、`internal/work/` 一律），而“生成物”按文件登记（`scripts/generated-files.json`）⇒ 两套口径；`internal/work/` 里是**手写设计页**，被当成记录拒了三次。
3. **`camel-remote -AsMerge` 排除 `-Plan`** ⇒ “在合并树上点名条目”走不通；try 批的入队判据改为“临时 detach 树里本地 merge 一次、再 `-Plan`”。

### 第四次“两条发散的线做差”

try 批的枝 `8dbec67e98` 与对照侧 `2f8a355ea6` **不是祖先关系**（merge-base `fc7a945060`），于是 `diff` 混了两个方向：`atomic` 的 `total 42 → 38` 看着像“这批删了 4 条”，实际是基线一侧新增。判法：改动面只认 `merge-base` 那一组数；回归只认“合并树 vs 同一尖”。
## 十、13:00–14:00

### 落尖：`645` + `679③`（尖 `f6f0cfa2fb` → `22b443a58f`）

`merged 2`（`645-cores-mask-pins 8c205a7092`、`679-jit-exec-name 12e114de37`）、`skipped 0`、`builds 1, 72.8 s`、`total 870.2 s`、`pushed yes`。`ast-hashes` 走“按合并树重算”的正路（日志三行，无手抄、无不一致）。guards 全在基线：`check-layer-includes 50/50`、`check-operator-uri-literals 379/379`、`check-edge-kind-layer 49/49`、`check-internal-files 300/300`、`check-internal-lines 80689/85000`。

### `internal/` 名额：300 → 287（退役 13 个）+ 留存第六条

守则量的是 `git ls-files -- internal`（每个被跟踪文件算一个）。A 级 13 个（两个超额晋级记录、`ssa` 两个 patch、`tools` 两份工作清单、7 个一次性脚本、旧配置模板）已退，引用改指提交（`reports/README.md` 由生成器重生成；`backlog.md` 3 行、`work/ssa/history.md` 2 行、两份 `benchmarks/cc/paper-data` provenance 各 1 行）。读数 `internal: 300 file(s), 80689 line(s)` → `287 file(s)`。**留存第六条**：已完成或作废的事项满 14 天整目录退役，退役前把 `history.md` 里仍被引用的读数改指提交；“满 14 天”按**时刻**算。B 级 12 个事项今天一个都不满（最早 `commit-check`/`var-paths` 到 12-14 19:55）。

一个留下的：`internal/work/tools/cpu-budget-retirement.md` 是在办卡 `C-1204-225` ① 的规约，不删。

### try 两条老枝：25 删 / 1 丢 / 0 并入

方法（决策者点名）：每笔 `git show --unified=0` 取 `+` 行，在批次树 `8dbec67e98` 的**同一路径文件**逐字查；604 条增行 / 79 个文件（批次树里 77 个仍在），26 行 = `1b-nvm` 12 + `1f` 14（8 笔共用）。阈值 ≥75% 判删、<75% 对设计稿。校准笔 `413aa73e71`（“克隆图自己声明出口、不继承”）同文件 **0/5 = 0%** ⇒ 对稿第 31 行“复制出来的仍是同一个函数、出口行为照搬” ⇒ **丢**，与决策者判词一致，阈值不用调。批次树里正好是它的相反句（`draft_clone.cpp`）。处置：`archive/try-exit-1b-nvm-settled @ ee3e3ba07a` 保留、`1f` 用既有 `archive/escape-shape-1f-negative-pins @ 7f037fa00e`，两条原枝删；远端 `archive/*` 仍 0。

方法上两个盲区：**纯删笔**（`8d597e5efc` 0 增 4 删）命中率法失效，改按“批次树状态核对”；**通用行**（`kind = "negative"`、`}`、`#include`）天然满命中，凡满分笔都要另做内容核对。

### `693` 更正：那条顺序边不存在，`8 of 8` 曾被当成读数

加兄弟 `next` 边的唯一处是 `builder_resources.cpp:1544 orderEffectsOnOneResourceIn`（判定 `:1668`、`addBefore :1676`、`linkNodes :1731`），在两支里**都不开火**：自递归调用读到定点底（`builder.cpp:1960-1964`、`builder_resources.cpp:1100-1132`），两支唯一共享的 `rendezvous_point` 是 `unordered`（`resource_semantics.h:240-243`）⇒ 不加边。**单一差异是返回值是元组**。旧读数 `8 of 8` 是条目与注释里的**期望文本**（174 红表第 108 行原文即 `0 of 8`）。

在当尖 `22b443a58f` 上复跑（构建机 `zjwei`，Release）：`[PASS] concurrent_recursion.prl 34.97 ms`、`[SUMMARY] total 1 / pass 1 / fail 0`、`[provenance] tip 22b443a58f… sha256 5eaa22f3575b` ⇒ **`8 of 8`，678 在尖上生效**；先前 `0 of 8` 是 `365380ef10`（进尖前）读数。绿用例不留 stdout，判据是严格相等 ⇒ `[PASS]` 只可能由该行逐字成立而产生。

### `para` 面“几个几个”的判据：5 处，2 处今天达不到

全在 `test/plans/feat/para/core.plan.toml`：`:257`（达到）、`:273`（达到，两个非递归不同函数真并发）、`:290`（达到）、`:306`（`8 of 8`，旧尖 `0 of 8`，新尖已绿）、`:326`（`merge_sort_small.prl` 期望 `8 of 8`，Release 实读 `0 of 8`，且 `build = ["release"]` ⇒ profile 层静默跳过）。`:281`、`:314` 的数字只在 `desc` 里，但 `:314` 的前提与 `:326` 一起错；三份用例头注释与它们互为引用。

### `#op` 迁移后的三族事实：能力消失（死在实现关）

`#impl` 的 body 今天**只能挂本模块的算子**。四条探针（跑完即删）：`std:op/…` ⇒ 声明处 `NativeDeclarationForeignOperator`（0x03000181）；`<本模块名>:op/…` ⇒ 名字关过了（`module.h:285` 默认 `operatorProtocols()={name_}`），但 `builder_modules.cpp:610-615` 的 `findWithoutImport(uri)` 没有 executor ⇒ `NativeDeclarationNotLoaded`（0x0300017C，`registry.tsv:346`），并连带 `The '#impl' tag … is no body-less declaration`。`.cml` 拥有算子的唯一机制是“声明模块”（同名 `.cmo`，`analyze.cpp:542-552`，`test_support` 即此形态）⇒ 三族原观测整体失去活覆盖，记 `C-1210-701`（语言面，待负责人过目，不修）。唯一还能测的一半是 `C-1210-703`：用 `test_support.impl_disagreement` 夹具断言 `std::opt` 后 `IMPL graph … body=yes` 仍在。

### 推流摸底（只读）：三块都在、都在跑，但都是空转的架子

`yield` 前端今天建成步进闭包 `__gen_step__`（`gct/builder_func.cpp:324`/`:501`/`:509`/`:582`），`git grep kYieldOperatorUri -- src/compile` 0 命中；`std:op/yield` 只有名字（`graph.h:301`）与两条 seal 检查加 nvm 查表，算子表 16 条里没有槽；消费侧唯一 `open()` 在 `nodevm.cpp:441` 且返回值被丢弃，`resume()`/`done()` 没有调用点，头文件自陈“No front end builds a producer”。**`forward.cpp:241-262` 并不拒 `std:op/yield`**（返回 `nullopt`，“No key, no guess”）⇒ 旧卡“forward.cpp 不接受”的前提失效。

### S1/S2/S3

- **S3 的判据今天已是 0**：`camel-remote -Check layer-symbols -Build release` ⇒ `read 863 object(s) under build, 14156 camel:: use(s), 0 finding(s)`；源级同向（`src/kernel` 含 `camel/passes|compile|service|standalone` 头 0、各命名空间 0 处）⇒ S3 不用等 S1。
- **S1 第一刀**：`CMakeLists.txt:125` 才是 `add_library(libcamel SHARED …)`（`:109` 是注释），块早已是独立 OBJECT 库（`layout-blocks.cmake:471`）。真正要清的只有 2 条出块引用：`declareStdPassCallTraits()` 走“搬调用点”（删 `globals.cpp:28`/`:2274`，在 `install.cpp:51 installAll()` 后加一行，**2 行**）；`registrations::std::installExecutorFactories` 随 `builtin/` 搬家自愈（那条宏就在同文件 `:2297`）。`CAMEL_DLL_EXPORTS` 按 DLL 化与 `cmake/components.cmake` 都是 S3。
- **S2 不开**：`yield` 已退役，不建 yield 前端、不实现 `std:op/yield`，`C-1204-283` 按被取代关卡；规格按新的重复语义改写后再排序。

### 推送闸的遗弃互斥量：一天三次，修在 `fsh-dev`

2 号位两次（`-Generate` 撞 `all 3 busy` 后 `WaitAny` 拿到 `abandoned mutex`，整批 `pushed false`，座位复位）、`libcamel-s2` 的只读 `-Check` 一次（白等 360 s）。载荷本身干净（`merge-tree` rc=0、构建 451.6 s 成功）。修在 `fsh-dev 9d245ccc1f`（撞到死持有者的许可时接住异常、把许可交给等待方，等待返回的许可直接用），随下一批合入；合入前再撞就重起一次。`-Generate` 走闸是对的，不改。

### 第四条“读数被人踩掉”

`witness` 那趟 `[provenance]` 里有 `restored … discarding 3 change(s): test/cases/compile/rulesets/c687_keys.{cml,py}、test/plans/feat/compile/c687_keys.plan.toml` —— 构建槽换底时**丢弃了别人未提交的探针**。判法：探针先 `git add` 再跑；见到 `discarding N change(s)` 照实贴进交回，由原主重建。
## 十一、13:15–14:00

### 又落两批：`604` 与文档批

`604`（`lane/C-1210-604-machine-arity @76e2f53c60`）：`merged 1`、`builds 0`、`pushed yes`，尖 `22b443a58f → af2d7c1a47`；`moved-entries` `8094 → 8096`，2 added、0 removed、0 moved（`consistency.comprehension/find.over_map`、`race.over_map`）。那两条用例按 `D-1207-658` 留着，随重复构造实施改写成 `->first` / `each arrived for`（卡 `C-1210-704`）。

文档批 `af2d7c1a47 → a2d47721d6`（9 笔，只有 `internal/` 与 `benchmarks/` 路径）：`check-internal-files 300 → 287`、`check-internal-lines 78871`、`reports-index --check` rc=0、`check-doc-links --citations` rc=0（971/971 符号、3362 路径）。推的过程中被 `pre-push` 拒两次，都按铁律 29 改后重推：① 在合并顶点上再加一笔 ⇒ 单亲、`is a lane commit that went straight in`；② 提交消息写了 `the coordinator's page` ⇒ 命中"role 不进提交消息"，用 `--msg-filter` 改写成内容描述。

### `fsh-dev` 整枝两次被拒：一次是名额、一次是工具自己卡自己

第 1 趟：`the guard ratchet: check-internal-files is 302, over the cap 300 by 2`、`first failing lane: origin/fsh-dev (9d245ccc1f2a)` —— 真因是**我的退役批还在本地没进尖**（`300` 之上再加 `fsh-dev` 的 2 个）。文档批推上后变 287，条件消失。

第 2 趟：`origin/fsh-dev: it carries commits that change only generated files or records (internal/reports/, internal/work/), which a lane does not commit: c52f1cd64e The stream spec …` —— `fsh-dev` 里那笔 `96115482fb` 改的正是这条规则（`internal/work/` 下的设计页与计划页按普通页合并），**修好的规则在枝上，座位用的还是老树里的老版本 merge-batch**。判法：这是"判据的前提不成立"的又一例——要合这枝，得先让那笔工具修复进尖，或让那一次到达带显式上下文。

### `700` 的三件一组：差异被夹死在"递归 + 多字段返回"

同一尖 `22b443a58f`、同一构建、同一 sha256 `5eaa22f3575b`：`concurrent_recursion.prl`（递归、返回 `int`）`8 of 8` PASS 34.97 ms；`merge_sort_small.prl`（递归、返回 `(int[],int)` 并解构）`0 of 8` FAIL 40.10 s；`concurrent_calls.prl`（非递归、两个不同函数）`calls that met a peer: 2` PASS 33.61 ms。⇒ 非递归并发正常、递归+标量正常，只有"递归 + 多字段返回"串行；不是解构语法（字段挪到使用处读仍 `0 of 8`）。

两条附注写进卡面：`fanout_all=true` 时同一程序 `8 of 8`/1.58 s（`C-1210-684`），而它默认 `false`（`std.cml:319`、`taskflow.cpp:1976` 自陈对照读数）⇒ 验收必须写"默认配置下 8 of 8"；`8 of 8` 的期望来自 `74fd11d258`（用例与条目同一次提交），仓库里没有任何一次绿的读数，`e16a160aba`（12-06）又给它加了 `build = ["release"]` ⇒ Profile 快层自那以后不跑这条。

### `687` 的八行：一件是键取不到、一件是真缺律

`A key:std:struct/append_arr = append/1`、`A lookup:rulesets.jvp append/1 = jvp_append`、`A key:std:struct/copy_arr = none`、`A lookup:rulesets.jvp copy_arr/1 = jvp_copy_arr`、`A lookup:rulesets.transpose copy_arr/1 = copy_arr_t`、`A lookup:rulesets.jvp zeros_arr/1 = no rule`、`A lookup:rulesets.transpose zeros_arr/1 = no rule`、`A key:std:tangent/zeros_arr = none`。

`copy_arr` 的律在、键为 `none` ⇒ 属 `C-1210-694`（`ruleKeyOf` 的 written-名字回退）。但按代码读 `writtenName` 的尾名回退应当给出 `copy_arr`，实测 `none` —— 这一环没解释之前不许改代码，先加一行临时打印确证 `writtenName`/`nameOf`/`callFormOf`/`plainForm` 四个返回值。`zeros_arr` 两个族都没有律 ⇒ 真缺律，另开 `C-1210-708`，要决策者定"该不该有律"。

### `-t 8` 不稳定：与 `570` 分开记

`570` 在 `-t 4`（条目自己跑的宽度）上成立：`[PASS] merge_sort_small.prl 74.39 ms`、`8 of 8`；`grain.four_threads` 的 `asked 587578` 不变而 `taken 181772 → 279100`、`in_place 405806 → 308478`（恰好 97,328 个询问从 `in_place` 移到 `taken`）。但 `-t 8` 同一棵树两次读数不一：`6 of 8`/10.08 s 与 `8 of 8`/75.54 ms ⇒ 单独开 `C-1210-705`（8 线程下仍有配对不齐的路径）。

### S2 规格改写后的施工序列

规格在 `fsh-dev c52f1cd64e`（`internal/work/release-0-3-0/streams-core-spec.cn.md`，326 行）：无 `yield`，生产者=按迭代空间以流交付的 LOOP/EACH，流是它的序列输出端口；第 8 节裁了 Q1–Q5、Q7、Q8、Q10，Q6/Q9 待负责人。重出的序列：S0（删线性检查+tee）、S1（nvm 走法变对象，等"故障是值"）、**Q1 前置卡**（"重复的值"，先于 S2 合并）、S2a（删 Local 端口组，D11 要求单独合）、S2b（删 yield 文法与状态机，等 try 落尖）、S2c（执行侧，Delivered 在"一轮结束"）、S2d（库侧重写）、S3–S8（其中 S7 等 Q6）。旧表"一步 8–10 天"拆成五个交回。

现场与规格的漂：`compile/stream/` 今天 94 个用例（规格 96）、`stream.plan.toml` 115 条 `name=`（规格 118）、`tee_*.cml` 在尖上一个也没有（规格 8 个，应在 `6b93e49c1a` 上）。

### 构建槽的"还原"与未提交改动

今天第三、四起 `restored … discarding N change(s)`：`build-1` 丢了 `misc` 的 697 两个未提交文件、`build-2` 丢了 `rules-engine` 的探针、`build-2` 又丢了 `each-strings` 的 formatter 改动（已提交后才被丢，无损失）。判法：**探针与新 case 先 `git add` 再跑读数**；见到 `discarding N change(s)` 照实贴进交回，由原主重建，不由旁人补。

### 树旧造成的两处假红

`check-doc-links` 在基于 `98219c42c4` 的树上是红的（`src/stdlib/std/cml/cml.cpp:5102: 'internals/generics.cn.md': no such file`，每次运行以 exit 2/11 收尾），当尖 `a2d47721d6` 上是 `971 of 971` rc=0 —— 那条引用指向的文件是后来的合并批才进来的。判法：读数里写清"树在哪个 sha"，并指出当尖的读数，不据此改源码。
## 十二、14:00 报点

### 今天的到达（截至 14:00）

```
617ea0b430 → 17d003ade1 → 98219c42c4 → f6f0cfa2fb → 22b443a58f → af2d7c1a47 → a2d47721d6 → a668e68cf2
```
`604`（machine arity）、文档批 9 笔、`706`（formatter 钉子的旧拼写）+`696`（`match_case` 绑定名）+`trans-ledger`（无卡红账）三条一批、`570`（调用方等待不进分支臂）+`697`（`each` 区域效应新 case）两条一批。`fsh-dev` 整枝（12 笔，含闸修复与规格改写）因“工具自己卡自己”两次被拒，第三次按 `D-1207-663` 带 `--records-branch origin/fsh-dev` 放行。

### `S0` 早已落尖：只补读数

核对表逐项为 0 命中：`tee` 在 `src`/`test` 词边界 0；`operators/stream.{cpp,h}` 两个文件已不存在；`builder_linearity.cpp` 不在、`StreamViolation` 一族与三个诊断全 0；`streamReadOnce` 已挪到 `captures.cpp:35`。8 个改写用例 + `fanout_effects` 都在，条目把语义钉成“消费两次=跑两遍”。读数：`total: 10, pass: 10, fail: 0`、四后端全覆（nvm/fvm/jit/prl）、`dirty 0`、`BUILD_EXIT=0`。**⇒ S0 不提交任何改动。**

### `S1` 第一刀：判据全绿，但要看清“哪条判据证明它”

`lane/release-0-3-0-s1-install-order @ e08be2786f`，一笔 6+/7−（`globals.cpp` 删 include 与那次调用、`install.cpp` 在 `call_once` 里 `installAll()` 之后调）。`BUILD_EXIT=0`、四条登记守卫各 0、`gen-registrations --check` exit 0、`startup.empty_program` `[PASS] 31.44 ms`、`feat/opt` 改前/改后 1286 条逐条差异 0（`fail 34 : 34`）、`guards: 0 above baseline`。

验收表里最重要的一句是**哪条判据不证明它**：那 10 条 `std:` 遍 URI 在 `(b)` 前后都是“内核 0 代码命中”（内核本来就没有），真正证明这一刀的是 `globals.cpp` 块外前缀引用 **3 → 2** 与 `feat/opt` 的逐条零差异。四个登记守卫与 `guards.mjs` 是**下界**，不是“改对了”的证明。

### `S2a` 清单：两处口径在动手前先钉住

`S2a` 的四项删点已列成清单（`PortGroup::Local` 与 `localPort` 共 14 处含 `validateRuntimeLocalPorts` 整段、两处读者、测试侧整文件与两行生成物、`ast_hashes` 单行）。规格一处要更正：`graph_encode.cpp` 里 `localPort` 0 命中，S2a 不动它。

两处先钉口径：① 删 `validateRuntimeLocalPorts` 会连带删掉段内两处 `kYieldOperatorUri` 比较 —— 这是“删 0.11 的残迹”，常量本身与 nvm 的 `Yielded` 一律不留动；② “缺上界的区间对作迭代空间”没有现成落点（`LoopIterableForm` 只有 `Array`/`Interval` 且数值已冻结），S2a **不加第三种 form、不改编码**，只落良构检查，走哪条由决策者定。

### `C-1210-704`：分四批，整体门是“`->first` 与 `each arrived for` 先在树上可用”

21 个 case / 30 条条目，全在 `comprehension`(28)、`compile/atomic`(1)、`format/core`(1)。批 A（`find`→`->first`，6 条）、批 C（一个文件里两族都写的，3 条，单独成批）、批 B（`race`→`each arrived for`，17 条，形状条目必须同批）、批 D（退役即删，3 条）。四批都改同一份 `comprehension.plan.toml` ⇒ 串行，A→C→B→D。改名 20 条 + 删除 4 条，`first.`/`arrived.` 前缀现尖无人用（核过）。当尖基线 `total: 184, pass: 183, fail: 0, skip: 1`，失败清单为空。

**⇒ 四批都等“重复构造实施”落地，现在一个文件都不改。**

### `S1` 连带找到的三类 std 遍名

内核里还有 4 处 std 遍名，分类：`std:run`（回退遍，内核读 `passes.run` 后转交，不装 std 也要能跑）、`std::nop`（丢图遍，`pass.cpp:2713` 用它判断管线是否只丢图）、`rfind("std::")`（协议段前缀的通用判断）—— 都属“内核确实需要”；**只有 `pass.cpp:2734/2742` 读具体 `std::profile` 与其 `opstats` 参数是候选漏搬**（设计 3.1 说“内核不含遍”），性质待决策者定。

### 枝账：今天处置的 13 条

`kernel-three-entries`、`member-init`、`slot-sync-rebase`、`streams-s1`、`uncarded-reds-trans-ledger` 判“存档后删”并执行（逐条 `git cherry` 0 行 + `rev-list --count` 0 的空证）；`C-1210-548-fvm-boundary`（13 笔）存档删除 —— 8 笔是已丢弃的 `try-exit-1b-nvm` 线的逐补丁复制，**5 笔 fvm/jit 边界开启未落地**（`a85938beca`、`bdb426d2c1`、`38903cf018`、`e51ca377ca`、`7ced40209c`），做 `try` 的 fvm 侧时去 `archive/C-1210-548-fvm-boundary-7ced4020` 找。四条无编号枝改名到事项前缀：`bind-call-param`、`cml-kind-sentinel`、`each-round-ports`、`clock-stream-planned-instants`（最后一条**名字与内容不符已修**：内容其实是时钟流）。

### 四处“读数看起来是那样、其实不是”

1. **`mask=4` 不是 `mask=32`**：`-Jobs 1` 下 `cores=4` 读到 `mask=4`；加宽修的是“拿不到 4 核”，不是“把 4 换成 32”。
2. **`rc=11` 不是 case 红**：`handoff` 45/45 全绿，退出码红来自树旧的 `check-doc-links`（当尖为 0）。
3. **`discarding N change(s)` 不一定是别人删了你的文件**：先看 `[provenance]` 的 `tree` 是谁的槽、被丢的文件是否已在某棵树里提交；今天两起都属“槽还原、无损失”，真正要重建的一次都没有。
4. **`-t 8` 的 `6 of 8` 只出现过一次、且在 rebase 之前**：换到含 678 的基上两次都 `8 of 8` ⇒ `C-1210-705` 按“观察到过、未复现”读，第一步判据是连跑 5 次。
### 三条裁定在报点前落地

**`694` 的方向换了**（`D-1207-664`）：律键不再按任何拼写取，改成**用算子 URI** —— 律编译时律头已解析成算子本身（律表每条有 `lhsOperatorUri`），节点也有 URI；`_owned` 这类原地形式按登记的 plain 形式（`setInPlaceForm`）折成语义算子 URI 再查；`ruleKeyOf` 里按 URI 前缀分支的那套随之删。**先别改登记名**，先出改法与三处旁证（`rulesets`、`rules_angle_args`、`vjp-parity` 前后零差异）。这条推翻了“`writtenName` 与律登记头不同形、改登记侧”的那条岔路 —— 打印确证的四行（`callForm=yes`、`formName=[kernels::copy_arr]`、`written=[kernels::copy_arr]`）恰好说明名字这条线根本不该走。

**`708` 不补律**（`D-1207-661`）：转置只对**有线性输入**的节点要律；`zeros_arr` 没有线性输入（造的是常量零切向），流进它的余切直接丢掉 —— 这应是**转置引擎的通用规则**，不是给 `zeros_arr` 单写一条。要查的是“引擎今天为什么对它要律”，若是“凡在切向路径上的节点都查律”就改成先判有无线性输入。

**`704` 的两条判据定了**（`D-1207-666`）：① 不留“null 不算到达”的特例 —— 重复交出的序列里 null 是普通值，按到达的第一个就是最先完成的一轮；要“第一个非空回答”就在序列上先筛再取 `(each arrived for m in ms do ask(m))->filter<非空>->first`，两条用例照此改写、可观察行为不变。② 库函数 `find` **不退**，内部改成 `(each for x in xs->stream if p(x) do x)->first`。

### 本轮新开的卡

`706`（formatter 钉子的旧拼写）、`707`（“重复的值”：循环的值是各轮之后状态的序列）、`708`（转置引擎“无线性输入不需要律”）、`709`（封闭程序不装 std 时 10 条 `std:` URI 失去 pure，归 S7/S8）、`710`（库 `find` 内部改到重复构造之上，等 `->first`/`->stream`）、`711`（内核读 `std::profile`/`opstats` 是漏搬，改成安装时登记钩子，算 S1 剩余项）。
### 批中途换尖：自愈第一次真跑通

`570`+`697` 那批第一次推被“非快进”拒（1 号位先推了 `fsh-dev` 整枝）。第二次从新尖重起时，尖在批中途又前进了 8 笔（文档批），工具这次**没有整批重来**：它认出那 8 笔**不碰构建输入**，于是只重跑两个与 `internal/` 相关的检查（`check-doc-links`、`reports-index --check`），把生成物那一步与 67 个注册件检查**全部 `skipped`**。这就是“重起 vs 原地重合并”的分界证据；此前一直看不到 `ran/skipped` 行，不是它没工作，是当时尖没有在批中途前进过。

同一批还给了闸修复（`9d245ccc1f`）的第一个真实通过：`push gate: permit 0` 一次拿到闸位，不再出现 `waiting … all 3 busy` 与 `abandoned mutex`。

### 两条读数受限的事实

**全树 `node-kind-switch` 读数在 `camel-remote` 这道闸里取不到**：checker 本体 2,398 s 撞它自己的 40 分钟时限（`exit 124`），包装器注释自陈“the whole tree does not fit the checker's time limit”。⇒ 每日全树读数（`D-1207-646` 交给决策者的那件）**需在宿主上无时限直接跑，或按目录分批**；车道侧改走“关键子集 + 交接页”，子集读数明确标注“不是全树基线”。

**`8 of 8` 属于哪棵树**：`merge_sort_small.prl` 的 `8 of 8` 只在**含 `570`** 的树上出现过（`e7bc493f2f`、`2a549b825a`）；**不含 `570` 的树不是 `6 of 8` 而是 `0 of 8`**（`582e0acc9d`、`c10273195c`、当尖 `a2d47721d6` 共 8 次读数，40.08–40.11 s，8×5 s 首尾相接）。⇒ `C-1210-700` 的 fix 是 `570`；`C-1210-705` 的“8 线程不稳定”只在含 `570` 的树上见过一次，**不含 `570` 的树上不存在这个现象**。一处易混：`c10273195c` 上的 `8 of 8` 是 637 的两个改写探针 case，不是这条用例。
### 晋级 176：`develop` 快进 104 笔，`check-doc-links` 第一次在晋级账上转绿

```
pass 8015 / fail 132 / skip 76 / xfail 5 / crashed 0 / timedOut 0 / notrun 0 (上一轮 172：pass 7986 / fail 141 / notrun 1)
check-doc-links = pass（172 是 fail）
develop 2f8a355ea6 → b047645a4ca2（104 笔）；新红 0、消失 11 条
```
消失的 11 条里有一条是闭环样本：`opt.jit_compile|run.exec.under.node.vm.refuses` 由 `679`（13:07 落地）治好，`679` 的枝在 13:07 合入、176 的账上它转绿 —— “合并 → 晋级 → 转绿”这条链今天第一次能被逐条指出来。`check-doc-links` 转绿则是三笔合起来的结果（`6678acf64a` 的四模式修、本日文档批、决策者那条断链修复），任何单独一笔都不够。

### 读数与账的两个坑（今天各踩过一次，都已更正）

**`MERGE_BATCH_RESULT.tip` 不等于“推上去的 tip”。** 在“批中途换尖、工具原地重合并”那条自愈路径上，`tip` 是**批的树尖**（如 `5d0fa2262851`），远端是**合并提交**（如 `e852063261`）。只看 `tip` 的人会拿到一个不在 `integration` 上的 sha。⇒ 合并位交回必须两行分开报。

**“只加 N 行”要读成“只加 N 条”。** `scripts/home-ownership.json` 里每条是一个 JSON 对象（键 + `reason` + `migration` + 收尾），6 条就是 24 行。合并位核出 `+24/−0` 与纸面的“6 行”不一致时报了出来，是对的：对账要对“条”不对“行”。
### 176 消失的 11 条：11 条都能指到单一落点，但要分成两类

| 消失的红 | 落点 | 性质 |
|---|---|---|
| `compile.tagged\|match_missing_case` | `014b104633`（可失败 match 的缺 case 报告带绑定） | 行为被修好 |
| `modules.operator_semantics\|declared_math_numeric_semantics` | `365380ef10`（按树现在读到的样子重录期望） | **期望重录** |
| `modules.naive_in_expert_out\|train_step.loss.{fvm,jit,nvm}`（3 条） | 同上 `365380ef10` | **期望重录** |
| `opt.camel_optimize\|camel_optimize.rules_default_empty_accepted` | 同上 `365380ef10` | **期望重录** |
| `opt.jit_compile\|run.exec.under.node.vm.refuses` | `e7622aa627`（被重写的节点按被替换节点的位置报告；`af3b570237` 只是钉位） | 行为被修好 |
| `para.core\|{concurrent_recursion,merge_sort_small}.prl`（2 条） | `2a549b825a`（分支的臂不再被告知“调用者没活”） | 行为被修好 |
| `region.effects.each\|region.effects.each_body_and_cond` | `d62077ac88`（该条目改写一个 `each` 的用例） | 行为被修好 |
| `trans.cml\|never_and_fallible_round_trip_is_the_same_text` | `d8dd8b2bf1`（泛型实例的调用按泛型函数自己的形式写） | 行为被修好 |

两类必须分开写：`365380ef10` 一条吃掉 5 条，但它的性质是**把期望按新树重录**；其余 6 条才是“行为被修好、于是该红消失”。合成一句“修好了 11 条”会把这两种事抹平。

三轮整树快层的走势：172 `pass 7986 / fail 141 / notrun 1` → 175 `pass 7994 / fail 142 / notrun 1`（verdict `new red`）→ 176 `pass 8015 / fail 132 / notrun 0`（verdict `no new red`）；172→176 `pass +29 / fail −9`。
### 第三个读数坑：`builds 0` 不等于“跳过了生成物”

`merge-batch` 的日志里，`builds N` 与“生成物重算”是**两条路**。`builds 0` 只说明**这批的 4 个文件都不是构建读的路径**，构建步骤因此不跑；只要批碰了生成物输入，生成物那条路照样跑，而且它自己会**临时建一次 install**。今晚 `701` + `known-outside-six` 那一批就是：`builds 0`，而生成物重算花了 **192.5 s**（“the install here was not built from the sources this run sent (the -NoBuild guard refused it); building it once and regenerating with that build”），总 385.5 s 的大头在生成物这半。

判“绿是不是比实际宽”只看一句：日志出现 `the generated-file step is skipped` 才是跳过；只出现 `carries every generated file current` 是**跑完了**。
### 今日 42 个推成的批：分档与长尾

| 档 | 条数 | `total` 均值（min–max） | `builds` 均值（min–max） |
|---|---|---|---|
| 纯文档/记录（`builds 0`） | 14 | 664 s（172–1820） | — |
| 只改测试数据（`builds 1`，<170 s） | 21 | 973 s（370–2656） | 97 s（47–167） |
| 碰模块注册面（`builds 1`，≥170 s） | 7 | 696 s（501–974） | 200 s（170–255） |

四条从表里读出来的：

- **`builds` 的时长才是分档依据**：`≥170 s` 的 7 条全落在碰模块注册面（`slim2 177`、`streams0 217`、`structfield 170`、`t4-neg 201`、`506b 206`、`703 174`、`S1 255`）；`≤167 s` 全是小改。
- **`total` 的长尾不在构建**：`seat2-513` 2656 s 而 `builds` 只有 72 s，`batch-kernel3r2` 2269 s 而 `builds` 78 s —— 长尾是生成物检查加宿主负载。
- **`builds 0` 不等于改动小**：`batch-604` 是 `builds 0` 但 `moved-entries +2`；`graphpin` 同样 0 构建而两条是行为改动。`0 构建`只说明没有文件到达构建。
- **自愈 5 次全推成**：`4lanes3`、`603`、`570-697`、`649-643`、`S1` —— 自愈不是失败，是省掉一次整批重来。

另有 9 个批被拒、15 个 nothing-to-push；被拒的集中在 `553` 那四次与早上的非快进。
**最纯的一格样本**（`701` 方案 2 那批）：`builds 0（0.0 s）` —— 批里的文件一个都不进构建 —— 但生成物重算 `191.1 s`，因为 `ast_hashes.txt` 要用**按合并树建出来的 install** 才能算，于是它先建了一次。345.3 s 里有 191.1 s 在这条路上。`ast_hashes.txt` 是合批时**重算并格式化**的（“carries every generated file current”），枝上那份没有沿用、也没有手抄。

所以交回固定两行：`generated-file step: skipped|ran` 与 `host regenerate: <耗时>|none`。只写“跳过了 148 条检查”会漏掉这 191 s。
## 合并成本：`regenerate` 不是一个数，是两种

同一批（`6917757357 → 07c9e68f35`，三条：值表示的块大小公式、`--alloc` 的正式实现、一行注释）：`builds 1 / 199.4 s`（碰了 `src/kernel/core/mm/**`、`runtime/**`、`std/macro/eval.cpp`、`profile.cpp`），`host regenerate` **71.3 s，不带 "after one build"** —— 这次构建产物直接可用。

对照 `701` 方案 2 那批：`builds 0`，但 `host regenerate` **191.1 s，带 "after one build"**。差别不是批的大小，是**重算时手上有没有一棵按合并树建好的 install**：

| 形态 | 读数 | 例子 |
|---|---|---|
| 复用本次构建 | ≈71 s | 三条一批（`builds 1 / 199.4 s`） |
| 再建一次再算 | ≈103–192 s | `701` 方案 2（`builds 0`）、退场 4 条（103.0 s） |

所以成本表要记两行：`builds`（0 或 N）+ `host regenerate`（耗时，以及带不带 `after one build`）。只写“总时长”会把这两笔混在一起。

今天落尖序列：`9d72ccccb3`（703）→ `4e29ebf1c5`（176 记录）→ `e852063261`（S1 批，自愈）→ `b437ce16d3`（已知六处之外）→ `b926ee596e`（687 键墙 + 708 闸门）→ `1bc64bd075`（`701` 方案 2）→ `6917757357`（退场 4 条，`removed 4`）→ `07c9e68f35`（值表示块大小 + `--alloc` + 一行注释）。
## `694` 的前提在实现前被推翻：`lhsOperatorUri` 是“实例”的事实，不是“律”的事实

决策者认了 (d)「把律的声明写对」，探针三版也证明了机制成立（声明写对 → 头就是那个算子）。但接手工单的车道在读落点时撞到一层结构：

- `lhsOperatorUri` **今天就存在**，住在 `GenericRuleInstance` 上（`src/compile/include/camel/compile/gir/rule_templates.h:87`），注释原话是“a fact about **this instance**”；两处赋值都在实例上（`rule_templates.cpp:185` / `:337`）。
- 泛型律**懒实例化**：`settleGenericRuleMaker`（`builder_generics.cpp:566`）只 `registerGenericRule`，不建实例；模板 `GenericTemplate.func` 是没有图的 `node_ptr_t` ⇒ “settle 之后回写 URI”这条路不是慢，是**不可能**。
- 一条律**有多个 URI**：`jvp_mul::<T>` 在 `float`/`f32`/`int` 上分别是 `mul_d`/`mul_f`/`mul_i32` ⇒ `RuleObject` 上放一个 `std::string` 只能记住其中一个。
- 在 `program.cpp:1464 indexRule(...)` 那一刻，单态律有 URI、泛型律没有。

所以“索引按 URI 改键”不是一次改名，它要选一条路：预建实例（实例化时机前移）、多键懒填（查律顺序要改）、或把“声明写对”推广到全部律（head 即 URI）。**先数清第三种要改多少条**再选——14 行证据表里多数律的 lhs 已经是算子形式（`idx_take`/axis 归约/conversion/`append`/`add`/`mul`/`matmul` 实测等于节点 URI），真正“lhs 是普通函数调用”的也许只有少数几条。

这条记在这里，是因为它和今天反复出现的同一件事同构：**一个字段叫“算子的 URI”，但它记的其实是“某个实例上读到的那个 URI”**；名字看起来是律的属性，实际是实例的属性。读的人按名字理解，就会像今天这样，在实现前一刻才被推翻。
## “四后端全绿”与“fast 门绿”是两个数

同一份 `comprehension` 计划今天量了两次：

| 怎么跑 | `[SUMMARY]` | 读到的意思 |
|---|---|---|
| `-Backends nvm,fvm,jit,prl` | `total 113, pass 112, fail 0, skip 1` | 四个后端各跑一遍，逐字相同 |
| 不加 `-Backends`（普通 fast 门，`default_backend = fvm`） | `pass 55, skip 58`，其中 **57 条 `back end not selected`** | 只有 fvm 真跑过 |

所以“每个后端都回到绿”这句话，只有显式 `-Backends` 那一趟才作数；平时白拿的绿只证明 fvm。决策者定的口径（`D-1207-682`）：**不为此新增量具** —— 晋级在后端相关文件变动时本来就按 all 读全部后端（174/176 就是），新用例的其他后端在下一次全后端晋级里自然被读到；**只报告这个时间差**。
## 生成物那两行的第三种措辞，以及它说清了一件旧措辞没说清的事

今天见过三种：

| 措辞 | 那一批 | 实际发生了什么 |
|---|---|---|
| `the batch changes no generator script; the generated-file step is skipped` + `regenerate on the host took 191.1 s (after one build)` | `701` 方案 2 | 检查那一步不跑，但**生成物照样在宿主重算**（要再建一次） |
| `the generated-file step is skipped` + `regenerate on the host took 71.3 s` | 值表示三笔 | 同上，只是手上已有一棵按合并树建好的 install |
| `not running the host half of the generated-file step (…): this batch changes nothing a build sees, so it was not built, and the entries whose generator needs the built compiler are left to the host` | `520 + 519` | **两半都不跑**，没有重算耗时 |

第三条把前两条含混的地方说清了：**“没动构建看的东西 ⇒ 不建 ⇒ 宿主那半也不跑”**。前两条读到 `skipped` 时，重算其实跑了 71–191 秒；第三条读到这句话时，重算**一次都没有**。同一个词根（`skip`）落在两种完全不同的账上——这正是今天反复出现的那个坑：**读措辞之前先看它后面跟的是哪两行**。

## 一条元层的洞（已报决策者）

`520` 那批的 guards 只有 13 条，**`check-std-includes` 不在清单里** —— 那个 checker 是 520 自己带进树的（`scripts/check-std-includes.mjs` + 89 行自带测试），但 `guards.mjs` 不认识它，于是“批里看它是否仍绿”这件事**做不到**。合并位按规矩停下、自己手跑：`EXIT=0`、1565 个源文件、`fail 0`、1002.8 ms —— 然后写了一句：“判据绿，但绿是我手跑的、不是批判的。”

这件事的形状值得记住：**新增一道检查时，也要让它进“谁会跑它”的清单**；否则它只在别人记得手跑的时候存在。
## 批与晋级撞在同一个窗口：自愈是怎么发生的

`521`（`594-guard-count`）起跑时基是 `124cde54d0`；跑到一半，`177` 的晋级记录笔（`3bc12c3338`，合并成 `8710c7fa4d`）推进了 integration。批没有失败，它自己说：

```
the tip moved from 124cde54d03c to 8710c7fa4d2a, the 2 new commit(s) touch no build input;
after the re-merge it ran: reports-index.mjs --check; skipped: the generated-file step, test/tools/check-plan-fields.mjs, check of test/selection/coverage-table.json, …
```

于是这一批**批的树尖**（`717fc45102a7`）与**实际推上去的 tip**（`29a1835a8d`）不同 —— 后者是自愈后在真尖上重算的结果。今天第二次见“两行 tip 不同”（第一次是 S1 那批），两次都是同一形状：**窗口里插进来一笔不碰构建输入的提交**，批重做检查、跳过生成物那一步。

读的人要注意的：`merged 1` 说的是合进来的车道数；**“两行 tip 不同”不是异常**，它说明这一批是在一个移动的尖上收口的。真正的异常是“批的树尖 != 推上去的 tip **且** 那两笔碰了构建输入”—— 那时才该停。

## 177 晋级

`develop` `b047645a4c` → `ed8fec02b9`：177 之后又有 48 笔进尖（自 176 起）。晋级记录以合并笔进 integration（`3bc12c3338` → `8710c7fa4d`），所以下一次批的基就是这个记录笔，而不是 177 判定的那个尖。
## 177：“消失 18 条”不是一个数，三个数

晋级 177（job `20261210-070504-ed8fec02`，起跑尖 `ed8fec02b9`，整树 fast、`-Reserved`、Release）：`pass 8033 / fail 114 / skip 76 / xfail 5 / crashed 0 / timedOut 0`，**新红 0**，消失 18。三行对照：

| 晋级 | pass / fail |
|---|---|
| 172 | 7986 / 141 |
| 175 | 7994 / 142 |
| 176 | 8015 / 132 |
| **177** | **8033 / 114** |

消失的 18 条按性质分三档，**只有 10 条是行为被修好**：

| 档 | 条数 | 出处 | 读法 |
|---|---|---|---|
| 真修好 | 10 | `5a6e60a8c8`“transpose: a step whose operator registers no gradient needs no law” | 176 的证言是 `expected exit 0, got exit 1`（求导缺 law 直接报错），这笔治的是根 |
| 用例退役 | 4 | `f52015a49f`“the impl body cases under feat/opt retire” | 覆盖由 `impl.body_after_opt` 接手，删掉的是旧条目，**不是修好** |
| 证言修正 | 4 | `e33fac13dc`“the held-graphs witness reads its body from the library” | witness 改了读法（从库里读 body），期望跟着变 |

写法上的规矩：报点页里这三行必须并排出现。把 18 写成“修好 18 条”就是把“用例退役”和“证言修正”也算成修好了 —— 这正是今天一直在防的那类读数滑坡。
## 两个新的镜像错误（今天下午各踩一次）

- **“卡片自己引的 `file:line` 会过期”**：`C-1210-711` 的卡面引 `src/kernel/execute/pass.cpp:2734,2750`，车道在一棵**落后 111 笔**的树上核，得“未落地”；尖上那两行已不存在，而它描述的钩子形状（`registerKernelTimingProbe` 安装时登记、内核只遍历探测器表不问名字）**早在 `cd157c48ab` 就落了**（经 `5d0fa22628` 合入）。⇒ 核卡面之前先核“我读的是哪棵树”。
- **“存在 ≠ 已落”**：`C-1210-574` 的 case 判读，车道按字符串命中（尖上也有 `ORDER begin`）当成“已落”；实际尖上那份是**故意必红的旧探针版**（打印 `begin i+1`、断言必须失败）。⇒ 判“已落”要看**同一份内容**，不是看同一个记号名。

## 决策者裁的三件（`D-1207-686`）

- **`dispatch-meta` 放行**，口径原话：“超时照旧判红（跑过时限就是红），只是‘离时限近’不再判红、记进行里——构建机上的计时本来就不当判据用，与‘预警要归因’一致。”
- **`check-std-includes` 的假报**：`std::remove` 既在 `<algorithm>` 也在 `<cstdio>`；名字在多个头里都有时，**任一个被 include 到就算到达**。改 checker 这一处，`cpu_report.cpp:49` 作反例（保持原样）。
- **`C-1210-719` 缺规则**：给 `unitcache.plan.toml` 补一条选它的规则，一行级。**实测成因**：该计划的 `case` 是 `test/tools/unitcache/main.cpp`，`test/cases` 下没有镜像目录 ⇒ **目录规则永远走不到**，必须补文件规则。

## 一条量具形状的确认（`594` 的验收）

`guard-count` **不是** `-Check` 名字表里的名字；合并位改用它表里有的三条点名跑（`effect-facts`/`node-kind-switch`/`program-holders`），读到各自的自印行 `guard-count: … 0`、`…-readings 6`、`… 0`（raw 也 0）、`… 14` —— **没有一条从 0 变非 0**，且三条都标 `report only / does not decide the run`。这正是 `594` 要的形状：报告行读 checker 自己的 `guard-count:` 行，而不是转抄句子。
## 一次自己造成的写坏（15:57，已复原）

用 PowerShell 批量改 `internal/backlog.md` 的几行时写成 `$l=[IO.File]::ReadAllLines(...)` 再 `$L = New-Object ArrayList`，然后 `foreach($x in $l)` —— **PowerShell 变量名不分大小写，`$l` 与 `$L` 是同一个变量**，于是遍历的是一个刚建好的空表，脚本把整份文件写成了 3 行。发现后：`git checkout <上一个提交> -- internal/backlog.md` 复原 5546 行；随后 `git reset --mixed <上一个提交>` 把这条坏提交从本地历史里摘掉（**文档枝未推远端，可以摘；已推的一律作新提交撤**），再改名变量重做，写成 5549 行、`porcelain 0`。

⇒ 记两条：① **PowerShell 变量不分大小写**，同一作用域里 `$l`/`$L`、`$args`/`$Args` 都会互相覆盖；② 批量改长文件前先打印"读了多少行、要写多少行"，对不上就停 —— 这次的教训不是"小心"，是**没有先做那个对照**。
## 待派队列（分支闸关着时的排队顺序）

`lane/` 未合 43 条 > 20 ⇒ 不开新车道；下列活**有卡、有枝、没有车道**，闸一开或某条车道空出来就按此序派：

1. `C-1210-554` 负轴统一（→ 2 依赖它） 2. `C-1210-555` softmax 轴 3. `C-1210-557` 注释里 308 处空协议写法 4. `C-1210-558` 诊断正文里的派工编号 5. `C-1210-562-stale-half-width-uris` 期望过期 6. `C-1210-596` `guard-count` 统一打印 7. `C-1210-566-dispatch-value` 分派值不值（`taskflow.cpp:1971-2008`） 8. `C-1210-720`–`727` 八条旧枝对应的卡（`bind-call-param` / `builtin-uri-protocol` / `clock-stream` / `cml-kind-sentinel` / `gate-doc-pass-forms` / `vjp-parity` / `counter-assertions` / 拼写对齐）

**判**：前七条是“有主、有枝、落后 >100 笔”的，换底成本与收益要一起看 —— 换底后一次只接一件事，别把八条塞给一条车道。八条旧枝对应的卡**先不换底**：它们的枝都在 `lane/` 下、落后 100–350 笔，闸开时再按“最近一笔最值”排序。
## `D-1207-687`：S2a 的删除依据两边其实一致（旧规格 vs 现行规格）

车道交回时引“spec §5 的删除清单里没有 Local 端口这一项”，据此说口径要定；决策者裁：**现行规格**（`internal/work/release-0-3-0/streams-core-spec.cn.md`，`c52f1cd64e` 起）**§0.11** 列出局部资源端口的全部位置，**§5 第 297 行**就是删除项（端口组、草稿与冻结图上的端口、算子名、`validateRuntimeLocalPorts`、读者、测试遍与计划条目、用例），**§7 第 338 行**也写着删 0.11 ⇒ **删得对，不补行**；车道手里是**旧版规格**。

⇒ 记一条口径：**车道引规格条款时，先核手里那份是不是现行版**（同一个文件在 `internal/work/` 里会随事项前进而改），否则“文档与施工不一致”会是假的不一致 —— 与“卡片引的 `file:line` 会过期”“读数是旧尖量的”是同一族错误。
## 自愈的边界（今天四次实例之后的规矩写法）

`merge-batch` 在“批跑到一半尖前进”时有两条路，**分界线是新增的那几笔碰不碰构建输入**：

| 情形 | 工具原文 | 处置 |
|---|---|---|
| 新增提交**不碰**构建输入 | `the tip moved from <a> to <b>, the 2 new commit(s) touch no build input; after the re-merge it ran: …` | **自愈**：自动重跑并推成（今天两次：`570+697`、`521`） |
| 新增提交**碰**构建输入 | `the tip moved from <a> to <b> and the new commits touch build inputs (<文件清单>); stopped before pushing, rebase the batch on the new tip` | **不自愈**：`stopped before pushing`，座位原子复位（`this batch is atomic: it was not taken apart and no lane was pushed on its own`），需在**新尖**上重起 |

复位目标值得单记：`atomic: the seat: the seat is reset to <本批基>; nothing was left in it` —— **复位回到本批基，不追远端**，所以重起前必须自己 `git reset --hard origin/integration`，否则会拿旧尖再跑一次（今天 `522` 重起时差点这样）。

推拒侧的原文是推送自己的：`! [rejected] HEAD -> integration (non-fast-forward)` / `error: failed to push some refs to 'github.com:OpenCML/Camel.git'`。
## `total` 是展开后的拷贝数，不是条目数（我自己也在这里错了一次）

`each-strings` 与 `slimming` 都主动写了“`total` 是展开后的拷贝数”，这句话是对的；**但我把它写进这一页时把前提写错了**：我写“`feat.consistency.attempt` 那轮 `total: 112`（计划 11 条条目）”——**11 是那次通过的行数，不是条目数**。`slimming` 核过计划文件：`attempt.plan.toml` 的 `[[tests]]` 是 **42 条**，`[defaults] backends = ["nvm","fvm","jit","prl"]`。

而且 `total` 与条目数**不是乘法关系**：按“每条目的 `backends` 求条数再相加”算得 164，与日志 112 对不上 ⇒ 运行器另有合并/去重规则（条目只在“被要求且未选中”时计一次 SKIP 之类），**没人把映射推出来之前不许硬算**。

⇒ 口径三条：① 报 `total` 必须同时给“条目数（计划文件数出来的）”与“`total`（日志原文）”，并写明后者是展开后的拷贝数；② **不同选择面下的 `total` 不可并排**（`117` 那次与 `112` 那次选择面不同，并排就是假对比）；③ 要并排就都用同一 `-Plan` 列表的读数。

## 等槽时长（今天四条样本）

`editview` 改前读数等槽 **2460 s（41 分钟）**；`slimming` 两次等槽 **17 分钟**；`oper-shape-guard` 三趟共排 **约 14 分钟**；`each-strings` 那轮未见长等。⇒ 结论仍是“构建槽是今天的瓶颈”，不是“读数慢”。
## 面板的“落后/未合”数与现跑 git 不是一回事

`oversight_readings` 报主检出“落后 48 笔”，我现跑 `git rev-list --count HEAD..origin/develop` 是 **0**（主检出已 `ed8fec02b`，与 `origin/develop` 同值）；同一份读数里 `branches.unmerged 28` 与 `lane/*` 实有 35 条也是**不同口径**（面板不算存档枝、也不算刚合尚未清理的枝）。

⇒ 口径：**“多少笔、多少条”现跑 git 为准；面板的数当提示，不当证据。** 与今天另外三条同族：卡片行号会过期、存在≠已落、读数是旧尖量的、规格是旧版 —— 共同点是**读数带着时间与出处，不带着的时候就要问**。

## 文档枝的钩子预检

推之前先跑一遍 `node scripts/check-process-traces.mjs --root . --range origin/integration..HEAD`（注意选项是 `--range`，不是 `--commits`；`--commits` 会被判 unknown option）。今天这一遍：`scanned 6 commit message(s), no trace`、`guard-count: check-process-traces 0`、`exit=0`。
## `-replace` 没匹配上时**静默返回原串**——今天两次差点当成已改

改 backlog 某一行时用 `$x -replace '<旧的片段>','<新的片段>'`：片段写错一个字符（或原文里已有别的措辞），`-replace` **不报错、原样返回**，于是“改完提交”实际什么都没改。今天两次：一次是这条卡的判据段（`git commit` 报 `nothing to commit` 才发现），一次是同一条卡的另一段。

⇒ 口诀与 `$l`/`$L` 那次同源：**写完先核“变了没有”** —— 对 `-replace` 是比长度/比 `git diff`（`nothing to commit` 就是最响的警报，别跳过它），对整文件重写是比行数。
## 共享构建槽的 `restore` 会丢别人的未提交改动

一条车道取读数时，工具把槽位树 `restore` 到它自己的 sha，**丢掉的未提交改动不打任何招呼**。今天实例（`witness` 那趟 `[provenance]` 原文）：

```
[provenance] tip 95805fcab9… | binary built 2026-12-10T16:34:37 | tree /home/zjwei/camel-work/.slots/build-2
  | restored restoring … to 95805fcab9…: discarding 3 change(s):
    test/plans/feat/compile/golden/diag_render/sem_generic_instance.txt,
    test/plans/feat/opt/golden/algebra_rules.divergence.cpp.jgir,
    test/plans/feat/opt/golden/camel_passes.fold_fault.jgir
```

那三个文件正是`misc` 当时在重录的 golden。⇒ **口径**：凡要在宿主槽位上改文件（`-UpdateGolden`、`-Generate`、重录类活），**先在枝上提交成关键改动、再去取读数**；只留在槽位树里的改动随时会被别人的 `restore` 清掉，而且清掉时没有任何提示。
## 两条读数的口径（省摸索，`editview` 与 `each-strings` 各给一条）

**① `-Entry` 的 id 不一定带后端后缀。** `opt.generic/fold_cast.failing_fails_at_run_time` 用 `${run_nvm}` 参数跑后端，id **没有** `.nvm`；`transforms` 那批条目自带 `backends = ["nvm"]`，id 才带 `.nvm`。判法是**看计划条目怎么声明后端**，不是一律加后缀。写错时工具会给 `closest: '<去掉后缀的名字>'`——那句 `closest` 就是答案。

**② `-Check plan-debt` 只认同一趟里选中的那个计划的 run。** 单跑 `-Check plan-debt` 会写 `0 run(s) at this revision`、`0 plan(s) selected`，拿它当读数就是假绿/假红。⇒ 判据必须写成 `-Plan <计划> -Entry <条目> -Check plan-debt` **一趟跑**。

两条合起来是一件事：**读数的判据里，工具的“选择面”与“命名”都是判据的一部分**，写错了量到的是空气。
## 我收回一条自己下的口径：生成物**不为它单独提交**

下午我让车道“生成物单独一笔”，理由是“内容与生成物分开、批里被盖掉也不可惜”。今晚这条口径被证伪两次：

1. `lane/each-and-find-over-string`：内容那笔 + 只重生成 `coverage-table.json` 的一笔 ⇒ 批里 `merge-tree rc=1`；
2. 车道按尖侧重做、重新生成，再次 `rc=1` —— 因为**它重生成之后尖又变了一次表**（基 `6169ad1e8a`；尖 `924b9c90d7`；枝 `59138a8fe0`，两侧都相对基改了同一张表）。

铁律 31 原文就是“**不提交只改生成物的提交**（生成物在合并时统一重生成，车道生成的那份会被丢掉）”。⇒ 正解是**别让生成物进枝**，不是让车道追着尖跑：`reset --hard` 掉那笔、把表交给批在合并树上重算；车道那次 `--check identical` 的读数仍写进交回当“本地能复现”的证据，但不进历史。

## 环境告警（第一次见）

合并位的 `git merge-tree` stderr 带 `warning: unable to access 'D:/Projects/Camel/.git/config': Permission denied` —— 座位是主检出的工作树，git 找共享 config 时被拒。目前只是 warning，`merge-tree` 照常给 rc 与树；**若批里出现同类 warning 且读不到配置，第一嫌疑是它，那时停批报出来，不绕**。
## 十一支落后过百的枝：七支存档删掉，四支还被老工作树占着

`git cherry origin/integration <枝>` 逐个量过：**十一支都有未合内容**（`unmerged` 1–4 笔，少则 1 文件 1 行，多则 97 文件 1184/960），所以没有一支是“已经落尖忘了删”。处置按“存档后删”：

- **存档并删掉（7）**：`554-negative-axis`、`555-softmax-axis`、`566-dispatch-value`（内容已由 `566-570-dispatch-prl` 落尖）、`D-1207-561-counter-assertions`、`autodiff-vjp-parity-table`、`release-0-3-0-bind-call-param`、`release-0-3-0-cml-kind-sentinel`。标签名 = `archive/<枝名>-<sha8>`，本地保留。
- **只存档、枝留着（4）**：`558-diagnostic-numbering`、`596-exceptions-keys`、`try-exit-batch`、`694-rule-index-by-uri` —— `git branch -D` 被拒，因为它们**还被工作树占用**（`c520-tip-baseline`、`check-fifteen`、`env-ledger`/`slimming`、`ssa-tail2`）。这些工作树是旧车道留下的，里面可能还有未提交的东西，**不在这里强拆**；标签已打，枝留着不影响板。
- **`557-old-protocol-comments` 已经不在**（今天早些时候存档删过），面板那条是旧读数 —— 又一次“面板晚于 git”。

## 一个命名缺陷（我自己的）

`lane/each-and-find-over-string`、`lane/each-and-race-over-map`、`lane/find-and-race-over-string` 三支**没有以事项编号开头**（铁律 30）。枝已排进合并队列，改名会动 pin 与合并位的记录，所以**这一轮不改名**，只把它们登记进事项的 `branches`；下一次这类活一律写 `lane/C-1210-<编号>-…`。
## 合页第一轮落地：22 页并成 11 页，`internal` 从 297 到 282

决策者 `D-1207-690` 要“不删内容，只合页”，`D-1207-694` 又点了 11 组中风险的；这一轮先落**低风险那 15 个**（`witness` 更正了我上一张表的 16 → **15**，A 组我多算了一条）：

| 目标页 | 旧页 | 行数 |
|---|---|---|
| `work/release-0-3-0/audit.cn.md` | `audit-structure` + `audit-principles` | 279 → 291 |
| `work/release-0-3-0/weeks.cn.md` | `week1` + `week2` | 232 → 244 |
| `plans/daily-review.cn.md` | 12-07/08/09/10 四张 | 171 → 189 |
| `plans/2026-12-04.cn.md` | `by-ten` + `freeze-acceptance` | 385 → 397 |
| `collab/reading-discipline.md` | 本体 + `-ten` + `six-rules` + `number-scope` | 479 → 493 |
| `collab/references/baseline-reds.md` | 本体 + `baseline-74` | 243 → 252 |
| `collab/references/dead-and-live-trees.md` | `dead-tree-criteria` + `audit-by-content` | 156 → 168 |
| `reports/prl-each-readings.cn.md` | 两张 prl-each | 110 → 122 |
| `work/release-0-3-0/value-repr-readings.cn.md` | 本体 + `value-repr-allocation` | 131 → 140 |
| `README.md` | 本体 + `retention-cleanup` | 102 → 111 |
| `handoff/tasks.md` | `task-295` + `task-300` | 165 → 177 |

**做法**：合并稿由 `witness` 出（脚本拼接 + 每页 `merged.includes(旧页正文)` 断言，22 个旧页全 `ok`），我落盘并 `git rm` 旧页。每页顶上第一行是 `> 本页并入旧页 X、Y（旧名保留，供检索）。` —— `internal` 不被 `check-doc-links` 扫（`RECORD_DIRS` 只含 `internal`/`docs/reviews` 的判定是“记录不扫”），真正的风险是 `backlog.md`/`work/*/history.md`/`item.toml` 里 19 处冻结引用，靠顶上那行兜住。

**两处过期的 `README.md` 行一并改了**（不并页也早该改）：`questions/README.md` 已不在树上（目录里只剩 `collection-slot-presence.md`）；`reviews/` 这层已经不在树上，旧长页并进 `archive/`。

**计数口径又一次咬人**：`witness` 上一张表的行数是 `Measure-Object -Line`（**不计空行**），合并稿里是总行数（含空行）—— 同一页 `reading-discipline.md` 会读到 236 与 166 两个数。合页的对照表必须写明“总行数还是非空行数”。
## 合页第二轮：又 16 页并进 5 页（`internal` 282 → 271）

决策者 `D-1207-694` 点的组，与第一轮同一套做法（脚本拼接 + 逐页 `includes(旧页正文)` 断言）。这一轮并掉的 16 页：`principles-traces`→`audit.cn.md`、`handoff-coordinator`→`weeks.cn.md`、`standing-rulings`→`collab/rules.md`（**去重后**：三处与铁律第 4/5 条同义的只在追加段删、第 4/5 条一字未动）、`12-05`+`12-07`→`plans/release-0-3-0-plan.cn.md`（**活排期在前、收尾清理作背景节**）、`pre-merge-trace-scan`→`merge-seat.md`、`feat-opt-four-reds-delivered`→`pure-and-footprint-two-bits.md`、`value-repr` 四页→`value-repr.cn.md`、`core-operator-uri`+`core-status-survey`→`core.cn.md`、`streams-s2-handover`+`s2-locus`→`streams-s2.cn.md`（**`streams-core-spec` 是活规格、不并**）、`open-questions`+`related-work`→`graph-editing-design/design.cn.md`。

两处值得记的：
1. **`value-repr` 从“三页”→实际四页**：批一那张分配计数页原计划并进读数页，而读数页自己也被并了 ⇒ 四页一起进新页，省下仍是 3。**合并的正确形状取决于“谁并谁”，不是取决于当初列表怎么写。**
2. **`feat-opt-four-reds-delivered` 找不到“对应事项页”**：全树搜那几个符号只在它自己与 `pure-and-footprint-two-bits.md` 里；最贴题的 `work/core-edges` 只有只追加的 `history.md`（不改 history 的规矩）⇒ 并进 `pure-and-footprint-two-bits.md`（同一机制：`pure` 位、事实存储、`nodeIsFreelyArrangable`）。

**一次自己造成的覆盖**：合并稿的 `README.md` 是从“未改过期两行”的版本拼的，我把稿拷进来**把上一轮修好的那两行又盖回去了**（`git` 里看不出，因为稿是整文件覆盖）。发现后重改。⇒ 口径：**整文件覆盖前先核“上一轮在这份文件里改过什么”**，`git log -1 -- <path>` 不够，要看 `git diff HEAD@{1} -- <path>` 或干脆以稿为基再重做差异。
## 合页我自己核了一遍：3340 行正文、5 行不在，其中 1 行是真丢

车道自报“逐页 `includes(旧页正文)` 断言全 ok”，我按“完成只认验收读数”自己又量了一遍，口径更硬：**38 个被并页的非空正文行，逐行在新页里找**（不是整段包含，整段包含会被页头/空行的差异放过）。

```
audit-structure 116 / audit-principles 88 / principles-traces 167 / week1 133 / week2 36 / handoff-coordinator 66
daily-review 24+41+35+25 / by-ten 247 / freeze-acceptance 91 / 12-05 53 / 12-07 57 / standing-rulings 128
pre-merge-trace-scan 73 / feat-opt-four-reds 70 / reading-discipline-ten 78 / six-rules 31 / number-scope 40
baseline-74 39 / dead-tree-criteria 78 / audit-by-content 28 / value-repr spec 336 + sized 67 + readings 39 + allocation 50
core-operator-uri 41 + core-status-survey 88 / streams handover 56 + locus 72 / open-questions 226 + related-work 390
prl-each 25+50 / retention-cleanup 32 / task-295 35 / task-300 89
合计 3340 行，缺 5 行
```

- **4 行是决策者批准的去重**（`standing-rulings` 与铁律第 4/5 条同义的三处，合并稿里只留指向、不重复搬）。我逐条核了“那句子还在不在 `rules.md` 里”：`批量 6–8 条…管资源与闸门的工具修复排在最前` 在正文第 97 行原样、`认领只认卡表…晋级工具与插件都只读卡表` 在第 105 行原样、`两个合并位并行，各走各的批` 与 `新增崩溃（signal）不能发布/红只要认领了就可以带着发/不按名字撤销` 在第 5 条原样；第 4 条那句的“上下文到底原地换活、先写交接页再换活”也在（`交接页` 2 处、`原地换活` 1 处）。**去重成立，不是丢。**
- **1 行是真丢**：`handoff-coordinator` 里 721 字的 `task-784` 那条（`① 已合 cc3a8695e6`、`③ 不是“没做”，是被设计否掉`、`② 等 task-783`）。合并稿里那条位置上是**另一条更短的 `task-784` 行**，长的那条没进去。已按原位置插回 `weeks.cn.md` 第四节，并核过 `git diff` 只多这一行。

**两个坑**：① 我第一遍用“整段 body 包含”判，3 个 MISS 里有 2 个是假警报（页头差异、以及第一轮并出来的中间页自己带页头），**整段包含判“没丢”太松、判“丢了”太严**，逐行判才对。② `Set-Location` 之后 `[IO.File]::ReadAllLines('相对路径')` 仍然解析到**进程 cwd（主检出）**而不是 PowerShell 的 location —— 铁律 37 那一条又咬了一次（这次是先抛错、没写到主检出；靠“先看返回值”才发现）。**写文件一律用绝对路径拼。**