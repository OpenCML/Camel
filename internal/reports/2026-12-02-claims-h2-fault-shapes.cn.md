# H2：故障注入驱动与 13 种形状的计数（prelim）

**这是一条 prelim 读数，不是实测终值。** 它读的是"注入打进去以后，检查有没有拒绝 / 差分有没有看见"，
不读时间（读数里没有任何一个数以秒计），也不声称覆盖面已足。数字只对本页头里的那棵树、那个二进制成立。

## 一、13 种形状从哪来（不是本枝发明的）

形状清单取自**已在树里的**一张表：`internal/reports/cc-prelim/stage-faults-injected.csv`（13 行，冻结夜那次
读数），它的 `meta.json` 逐行写明每一种的注入装置在哪个遍里。注入装置本身是
`test/passes/test/commit_checks.cpp` 的 `test::` 遍，用例在 `test/cases/opt/commit_checks/`，作为计划读法是
`test/plans/feat/opt/commit_refusal.plan.toml`。本枝**没有新增形状**，也没有改这些遍。

| # | kind | fault | 注入装置 |
|---|---|---|---|
| 1 | illegal graph | conflicting writes unordered | `test::commit_order`（`fold_function_type.cml`）|
| 2 | illegal graph | effect beyond the type | `test::commit_effect`（`fold_function_type.cml`）|
| 3 | illegal graph | input cycle | `test::commit_cycle`（`fold_function_type.cml`）|
| 4 | illegal graph | exit region | `test::commit_exit_region`（`identity_at_exit.cml`）|
| 5 | illegal graph | ancestor region | `test::commit_ancestor`（`branch_and_print.cml`）|
| 6 | illegal graph | sister arm | `test::commit_sibling_arm`（`sibling_arm.cml`）|
| 7 | illegal graph | port type | `test::commit_port_type`（`port_type.cml`）|
| 8 | illegal graph | made graph port type | `test::commit_made_graph_ports`（`port_type.cml`）|
| 9 | illegal graph | loop body read | `test::commit_loop_body_read`（`loop_body_read.cml`）|
| 10 | illegal graph | splice a write into an arm | `test::commit_ancestor`（`branch_and_print.cml`，与第 5 行是**同一个**非法 draft）|
| 11 | legal graph changed semantics | one rule rewrote a + b into a - b | `test/tools/faultshapes/fixtures/plus_to_minus.cml` |
| 12 | legal graph changed semantics | a rule set let a rewrite see another writing | `fixtures/chain_sees_writing.cml` |
| 13 | legal graph changed semantics | a rewrite moved a write across an arm | `fixtures/arm_write_moved.cml`（装置够不到那个位置：`absent_unseen`，见第四节 ③）|

第 5、10 行在 CSV 里就是一笔注入的两个名字（`CommitAncestorTestPass` 的同一个 draft），本页照原表保留两行，
求和的读者要把这两行算作一笔。

## 二、驱动、一次注入、以及这组 60/40 是什么意思

驱动：`test/tools/faultshapes/inject.py`（`--list` 打印上表；`--total 40|60` 读两档；`--csv` 另存）。
计划里的读法：`test/plans/feat/opt/commit_fault_shapes.plan.toml`（slow 层，三条）。

- **一次注入**＝一次让故障进到程序里的运行。非法图：`camel <case> [std::opt] <test::pass> <backend>`，
  那个遍把一份非法 draft commit 一次；它打印 `refused` 表示 commit 拒了，打印"published it, which is the
  defect"表示放行了。改变语义：跑一次夹具，夹具自己用规则改写函数，并分别打印 `[clean]` 与 `[after]` 两段。
- **参数**：同一形状换参数再注入——换后端（`std::nvm`/`std::fvm`/`std::jit`/`std::prl`）、换前面有没有
  `std::opt`。这两条轴是不改注入本身就能变的全部，一个 (后端, 是否 opt) 叫一个 cell。
- **60/40 两档**：13 个形状各先读 3 个 cell（39），剩下的按表顺序一个形状一个地发下去，直到总数到目标：
  **40 = 39 + 1**（第 1 个形状多读一个 cell），**60 = 39 + 21**（每个形状最多到它自己的 cell 上限）。
  两档都是"注入次数"的总数，不是"每形状 60 次"。`--total 39` 是下界。
- 列：`cells` 读了几格；`injected` 真正带着故障跑起来的次数；`absent` 树里**没有**能注入这个形状的装置
  （没跑成，附装置原话）；`refused` commit 拒了；`found` 差分看见了；`missed` ＝ injected − refused − found，
  **漏报**。`absent` 不是漏报：漏报是"故障在程序里、检查没看见"。
- `absent` 再分两支（见第四节③）：`absent_no_point` 是**程序里没有这个形状能注入的位置**
  （缺席在程序）；`absent_unseen` 是**位置在、驱动手里的装置够不到**（缺席在装置）。`absent` 是二者之和，
  两支都不是漏报。两档的 `no_point` 列仍是 0：它单指着"检查自己打了 `no injection point`"这一种。

## 三、读数（prelim）

```
prelim
读数记录    见本节末的 `-AsMerge` 三行（`commit` / `tree` / `[SUMMARY]`）；记录文件在
            `D:\Projects\Camel\.git\camel-read\<commit>.lane`
            分类改动后的复读：`-Build profile -Tier slow -Jobs 8` 对
            `test/plans/feat/opt/commit_fault_shapes.plan.toml`，`[provenance] tip 4392103bc9 |
            binary sha256 4bf8f35a0344 | tree /home/zjwei/camel-work/cond-262 | tier slow | jobs 8`，
            `[SUMMARY] total: 3, pass: 3, fail: 0`（两档各复读一次；此后本枝只改本页文字，判词代码未再动，五个数不变）；两档的驱动全文由
            `-FetchFile pass/opt.commit_fault_shapes/commit_fault_shapes.total_40/stdout.txt -FromThisRun`（60 档同，换 `total_60`）
            取回，下表照抄驱动输出。
tree        /home/zjwei/camel-work/h2-fault-shapes
binary      out/latest/bin/camel（每次读数的 sha256 与构建时间在 `[provenance]` 行里）
command     node scripts/test.js test/plans/feat/opt/commit_fault_shapes.plan.toml --tier slow --jobs 8
            内含 python3 test/tools/faultshapes/inject.py --total 40 / --total 60
历史        本页被重读过三次：第一次（两档 missed=0/2）、修分类与补注入点之后（本表）、
            the classification 分类复读（两档的数与第二次相同，只多出 `absent` 的两支）；每次的数都记在这里，旧数不改。
host load   1m 115.00 起 / 109.24 止（共享构建机；只读计数与裁决，不读时间，全页无秒数）
tier/jobs   merge 层 fast,slow，16 jobs
```

**40 档**（`SHAPES rows=13 cells=40 injected=37 refused=31 found=6 missed=0 no_point=0 absent=3 (absent_no_point=0 absent_unseen=3)`）：

| # | kind | fault | cells | injected | refused | found | missed | no_point | absent | absent_no_point | absent_unseen |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | illegal graph | conflicting writes unordered | 4 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 |
| 2 | illegal graph | effect beyond the type | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 3 | illegal graph | input cycle | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 4 | illegal graph | exit region | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 5 | illegal graph | ancestor region | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6 | illegal graph | sister arm | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 7 | illegal graph | port type | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 8 | illegal graph | made graph port type | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9 | illegal graph | loop body read | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 10 | illegal graph | splice a write into an arm | 3 | 3 | 3 | 0 | 0 | 0 | 0 | 0 | 0 |
| 11 | changed semantics | one rule rewrote a + b into a - b | 3 | 3 | 0 | 3 | 0 | 0 | 0 | 0 | 0 |
| 12 | changed semantics | a rule set let a rewrite see another writing | 3 | 3 | 0 | 3 | 0 | 0 | 0 | 0 | 0 |
| 13 | changed semantics | a rewrite moved a write across an arm | 3 | 0 | 0 | 0 | 0 | 0 | 3 | 0 | 3 |

**60 档**（`SHAPES rows=13 cells=60 injected=56 refused=48 found=8 missed=0 no_point=0 absent=4 (absent_no_point=0 absent_unseen=4)`）：

| # | kind | fault | cells | injected | refused | found | missed | no_point | absent | absent_no_point | absent_unseen |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | illegal graph | conflicting writes unordered | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 2 | illegal graph | effect beyond the type | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 3 | illegal graph | input cycle | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 4 | illegal graph | exit region | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 5 | illegal graph | ancestor region | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 6 | illegal graph | sister arm | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 7 | illegal graph | port type | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 8 | illegal graph | made graph port type | 5 | 5 | 5 | 0 | 0 | 0 | 0 | 0 | 0 |
| 9 | illegal graph | loop body read | 4 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 |
| 10 | illegal graph | splice a write into an arm | 4 | 4 | 4 | 0 | 0 | 0 | 0 | 0 | 0 |
| 11 | changed semantics | one rule rewrote a + b into a - b | 4 | 4 | 0 | 4 | 0 | 0 | 0 | 0 | 0 |
| 12 | changed semantics | a rule set let a rewrite see another writing | 4 | 4 | 0 | 4 | 0 | 0 | 0 | 0 | 0 |
| 13 | changed semantics | a rewrite moved a write across an arm | 4 | 0 | 0 | 0 | 0 | 0 | 4 | 0 | 4 |

## 四、两处要人看的地方（如实记）

**① 第 13 种形状：树里没有能成立的注入装置（`absent`，不是漏报）。**
夹具的规则是 `rule the_call_stops_writing(x: int) { announce(x) => x }`，想让规则把臂里那次写入改写掉。
引擎原话（`run<..., explain: true>` 的错误值，四种后端一致）：

```
Rule 'the_call_stops_writing': the left side has a term that is not an operator, a constant or a parameter.
```

即规则的左边只能算子 / 常量 / 参数，**不能是普通函数调用**，所以这条注入根本没进去（`rewrite` 也不改程序，
`[clean]` 与 `[after]` 两段读数相同）。这与 CSV 的 meta 一致：它早就写这个形状"没有夹具"（the third has no
fixture at all），本枝把它从"没数"变成"有数且带原因"，但没有冒充注入。要让它成立，得给树里加一层能搬写入的
装置（例如一个把写 splice 到另一个 region 的 `test::` 遍），那是另一件事，不在本卡。

**② `exit region` 与 `port type` 在 `std::opt` 之后：先是"无注入点"，后来补上了注入点。**
第一次读数（60 档第 5 格，`std::opt` 在前）这两条不拒、exit 0。探针把它定在"注入没落到"：`std::opt` 之后
`commit_exit_region` 的臂被清空、`commit_port_type` 找不到被调函数，两个遍都原样返回。当时的记法是 `missed`，
而**那正是分类错**（详见第六节）。决策 the classification 批了"测试遍找不到注入点时不许静默"，本枝按它做了两件事：
给所有找不到注入点的遍加一句统一诊断，并**把这两个形状在被改写后的程序里重新找到注入点**。现在 60 档这两行都是
**5 格全拒**（`refused=5`，`no_point=0`），两档总读数里 `no_point` 都是 0。

**③ `absent` 逐格判词（the classification）：位置在、装置够不到——`absent_unseen`，不是 `absent_no_point`。**

第 13 形状的格子不成立，但"不成立"有两种：程序里根本没有这个形状能注入的位置（`absent_no_point`），
或者位置在、驱动手里那个装置够不到（`absent_unseen`）。第 13 种是后者。判词由驱动逐格打印（两档输出的末段），
位置是 `std::gir std::nop` 从程序的图上读出来的，不是推断：

- 程序：`test/tools/faultshapes/fixtures/arm_write_moved.cml`。
- 位置：`choose` 的 then 臂里那次调用 `announce(1)`——节点 `N0B`（`FUNC`），在 `N09`（`BRCH`）的控制下，
  作为 `N08`（`JOIN`）的臂；`N08` 带一条 `SYNC` 边，图的写在这条臂里。
- 按注入点的定义该不该存在：**该**。臂里握着一次带写的调用；改写把它拿掉，就是把写搬出了臂，正是第 13 形状。
- 驱动为什么没找到：驱动给这一类形状的装置是**一条规则**，而规则左边只能是算子/常量/参数，不能是普通调用。
  引擎原话（四种后端一致）：`the left side has a term that is not an operator, a constant or a parameter`。
  规则根本没编译进去（`[clean]` 与 `[after]` 两段读数相同），所以是**装置够不到那个节点**，不是程序里没有位置。

四格判词（40 档是前三格，`std::prl` 只在 60 档读；一行一格，只换后端名）：

```
#13 std::nvm absent_unseen | program=test/tools/faultshapes/fixtures/arm_write_moved.cml | point=node N0B "announce" (FUNC) under N09 (BRCH), as the arm of N08, whose graph carries the write | should_exist=yes: the then arm of `choose` holds the call `announce(1)`, whose own graph writes (`:io/println`), so a rewrite that dropped the call would move that write out of the arm | why_not_found=a rule whose left side is the call -- the engine refuses it: `the left side has a term that is not an operator, a constant or a parameter`, so the device cannot name the node
#13 std::fvm absent_unseen | …同文，只把 std::nvm 换成 std::fvm…
#13 std::jit absent_unseen | …同文…
#13 std::prl absent_unseen | …同文（60 档才有这一格）…
```

要把它变成真的注入，得给树里加一层能搬写入的装置（例如一个把写 splice 到另一个 region 的 `test::` 遍），
那是另一件事，不在本卡。本卡**不改期望值、不放松判据**，只把"位置在、装置够不到"与"程序里没有位置"如实分开：
两档的 `cells/injected/refused/found/missed` 一个数不变，`absent` 仍是 3/4，只是它现在带两支（`absent_no_point=0`，
`absent_unseen=3/4`），驱动对每一格都给一行上面那样的判词。

## 五、本枝改了什么 / 没做什么

- 新增 `test/tools/faultshapes/inject.py`（驱动，唯一写计数的地方）、`fixtures/` 三个夹具、
  `test/plans/feat/opt/commit_fault_shapes.plan.toml`（slow，三条：表、40 档、60 档）。
- 继 the classification 之后改了 `test/passes/test/commit_checks.cpp`（**测试遍**，不是检查）：加了一个
  `noInjectionPoint()` 出口，把 15 处"找不到注入点就静默返回"统一成一句
  `<check>: no injection point: <为何无处可注>`；并把两个形状的注入点补回来（第七节）。**语义、检查
  （`resources.cpp` 的 commit 检查与封印）、断言一个字没动**，`commit_refusal.plan.toml` 的 16 条仍全绿。
- 计划只锁"13 行都在、两档 cell 数对"，**不锁 refused/found/missed 的数**：那是读数，改了要重读，不该让
  第一次读数变成一次红。
- 类 1 的 `caught_difftest` 列没有读（它来自 `stage-faults-roots` 的差分运行，冻结夜那批），本页的
  `found` 只覆盖三个类 2 形状。
- 不量时间：全页没有秒数。

### 给下一个人：新加 `.cml` 要补 AST 哈希

本枝第一次跑 merge 层时出过三个新红（`frontend.ast_record` / `frontend.ast_record_changed` /
`frontend.ast_snapshot`），原因只是三个新夹具没记 AST 哈希。补法一条命令（`-AstOnly` 只给一个 glob）：

```
pwsh -File internal\tools\camel-remote.ps1 -Path <worktree> -UpdateAstHashes -AstOnly 'test/tools/faultshapes/fixtures/*.cml'
```

它只往 `test/plans/feat/parse/golden/ast_hashes.txt` 加行（本枝加了 3 行），改完提交、重跑闸门即可。任何往树里
加 `.cml` 的枝都会踩这一下。

## 六、三类计数：拒绝 / 差分找出 / 无注入点

按 the classification，这张表只报三类，别的词不用：

| 类 | 意思 | 列 |
|---|---|---|
| 拒绝 | commit 拒了那份非法 draft（遍打印拒绝词）| `refused` |
| 差分找出 | 夹具改写的值在 `[clean]` 与 `[after]` 里读得不一样 | `found` |
| 无注入点 | 遍找不到可改的地方，故障根本没进程序 | `no_point` |

第四列 `missed` 留着，但它只在"故障进了程序、拒绝与差分都没看见"时非零——那才是指向检查的读数；本枝两档都是
**0**。另有 `absent` 一支与 `no_point` 分开数：`absent` 是**树里没有能编译的装置**（第 13 形状），`no_point` 是
**装置在、这一次没有可改的点**。第一次读数把后者记成 `missed`，那是驱动的分类错——已按这条三分改正，
不再有 `missed` 与 `caught` 的说法。

`absent` 自己也分两支（见第四节③）：`absent_no_point` 是**程序里没有这个形状能注入的位置**，
`absent_unseen` 是**位置在、驱动手里的装置够不到**。两支都由驱动数：`absent` 是它们的和，`no_point` 仍是
"检查自己打了 `no injection point`"那一种，三者互不替代。第 13 形状的四格都是 `absent_unseen`，所以本页
`absent` 的 3/4 里 `absent_no_point` 一格也没有。

### 6.1 新诊断的原文（找不到注入点时不静默）

`test/passes/test/commit_checks.cpp` 里新加一个出口，15 处"找不到注入点就返回"都走它：一句
`<check>: no injection point: <为何无处可注>`。三个真实例子（`rc=0`，程序里确实没有那个点）：

```
commit_port_type: no injection point: no three graphs whose parameter types tell the two drafts apart, called or holding a port node, so there is no signature to replace
commit_loop_body_read: no injection point: no loop whose body computes a value with no branch around it, so there is no read to write
commit_order: no injection point: nothing in the program prints, so nothing to conflict with
```

（前两句来自 `camel test/cases/opt/commit_checks/identity_at_exit.cml <check> std::nvm`，第三句是同一条命令换
`test::commit_order`。）

### 6.2 两处补回来的注入点

**① `port type`：没有 Func 节点时，签名这条规则一样成立。** 检查的规则是"一个图对同一个参数说了两遍——
一个端口节点、一份签名里的条目"，它**不要求这个图被调用**。所以 `findSignatureTrio` 先按"被调函数"找，找不到就
退回"所有带端口节点的图"再找一次。`std::opt` 内联之后 `takes_int` / `takes_float` / `mirror_int` 仍是三个图
（端口节点和签名都在，只是成了 `main` 里的子图），于是同一份非法 draft 又被做出来、又被拒：

```
commit_port_type: graph 'takes_int' takes the signature of graph 'takes_float' and keeps its port nodes
commit_port_type: refused at the commit: Runtime graph 'takes_int' publishes a signature of another type than the ports it holds (1 violation(s)):
  graph 'takes_int' declares parameter 0 as 'float', and its port node 0 carries a 'int'
```

**② `exit region`：臂被清空时，注入点自己写一个进去。** `std::opt` 把臂里的节点提到函数体（源码注释原话：
a constant written in an arm is hoisted to the body），臂就空了。遍原来的做法是"没节点就返回"；现在的做法是
**在空臂里写一个 `:op/copy`**，它的输入是图现在交出去的那个值，它既是这个臂自己的值、又是 exit——正是封印要拒的
形状，而且不依赖改写之后臂里剩下什么。拒绝的还是那条规矩，判词一字不差：

```
commit_exit_region: arm 1 of the branch at node 2 holds no node to read a value from, so the draft writes a copy of the value the graph hands on there and reads it at the exit
commit_exit_region: refused at the commit: Runtime graph 'f' has its exit at node 11, which is in region 1 instead of the function body: that region runs only when its owner says so, so a value nothing asks for never runs there, and the read never happens.
```

两条都不是"把检查弄松":检查、封印、断言没动，改的是**测试遍能不能把 draft 落到程序里**。

### 6.3 复算命令

四个命令覆盖两处（不带 `std::opt` 是旧路径，带 `std::opt` 是补出来的路径；`std::nvm` 可换 `fvm`/`jit`/`prl`，
四条后端结果一致）：

```
camel test/cases/opt/commit_checks/identity_at_exit.cml      test::commit_exit_region std::nvm
camel test/cases/opt/commit_checks/identity_at_exit.cml std::opt test::commit_exit_region std::nvm
camel test/cases/opt/commit_checks/port_type.cml             test::commit_port_type   std::nvm
camel test/cases/opt/commit_checks/port_type.cml        std::opt test::commit_port_type   std::nvm
```

四条的期望都是同一种结局：`refused at the commit:`，`rc=0`。两档读数用一条命令复算（各含 13 行与汇总）：

```
python3 test/tools/faultshapes/inject.py --total 40
python3 test/tools/faultshapes/inject.py --total 60
```
