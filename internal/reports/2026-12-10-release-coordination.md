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