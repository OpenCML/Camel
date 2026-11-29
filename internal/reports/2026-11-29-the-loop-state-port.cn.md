# 循环的状态端口：`no-state-port` 是遍自己的账错，改一行；但 6 条红换了一堵更深的墙

> 车道 `lane/rq1-repro`（工作树 `D:\Projects\Camel-wt\timeit-iter`）。
> 读数全部在主机跑（`internal/tools/camel-remote.ps1`，`-Tier fast`，`-QueueOnTreeLock`），run id 逐条写在第 2 节。
> 这一页记三件事：`no-state-port` 的触发点与证明、改一行之后的实测（**6 条没转绿，只是换了墙**）、以及两处要作废的旧判词。

## 1. 三句结论

1. `TRANSPOSE … no-state-port` 只有一处（`src/stdlib/transforms/transpose/walk.cpp:3330`），它比的是**两个不同口径的量**：状态数取 `regionPorts.size()`（`:2922`，与 `runtime/loop.cpp` 的 `LoopView::stateCount_`、`jvp.cpp:3392` 的 `stateStart` 同口径），端口下标却仍从机器槽位之后起算（`:3324` 的 `(iterates ? 1 : 2)`）。
2. 前端把 `for i in a..b` 降成 **`While` + 机器 `[stream, done, states…]`**（`builder_control.cpp` 的 `buildStreamLoop`），所以机器环的端口是 `2+k`，而基址 2 让下标跑过列表尾，**恰在 `i = k` 越界**：k=1 的四条读 `state=1`，k=2 的两条读 `state=2`，6/6 与算术吻合。
3. 把基址改成 `(iterates ? 1 : 0)`（一行）之后：`no-state-port` **在全部读数里 0 次**，但 6 条仍然红——它们现在停在更深处：体的余切没有交回（`walk.cpp:3658` 的 `armsOk` / `bodyCotangent`），即 plan 断言的那件事（`carried=… captures=…`）。**这一行不是那 6 条的解药，是它的前置。**

## 2. 读数（原文）

### 2.1 改前 / 改后，同一个 plan

plan `test/plans/feat/compile/transforms.plan.toml`。

| | tip | run id | `[SUMMARY]`（原文） |
|---|---|---|---|
| 改前 | `5319bb219f` | `20261129-111452-606409` | `[SUMMARY] total: 229, pass: 220, fail: 8, known failures: 1` |
| 改后 | `7a8c0fdd86` | `20261129-112348-898852` | `[SUMMARY] total: 229, pass: 220, fail: 8, known failures: 1` |

`[tier] fast: 1 plan file(s), 229 declared test entries, 229 started` 两次相同；`[provenance] tip …d48c28f9… | jobs 8` 为改后一次。
逐名差：**8 = 8，名字集合相同**（`transpose_runs_a_loop_rounds_backwards.nvm`、`transpose_loop_escape.{names_the_value_one_read, one_value_read_twice_is_one_capture, two_states_before_the_escape, second_state_of_the_same_loop, two_values_of_two_kinds, int_is_a_zero_tangent_space}.nvm`、`cml_var_holding_a_lambda`）。

**变了的是拒绝行**（改前，6 行）：

```
[stderr] TRANSPOSE function=thrice node=32 state=1 no-state-port
[stderr] TRANSPOSE function=read_one node=33 state=1 no-state-port
[stderr] TRANSPOSE function=read_twice node=34 state=1 no-state-port
[stderr] TRANSPOSE function=read_outer node=35 state=1 no-state-port
[stderr] TRANSPOSE function=carried node=36 state=2 no-state-port
[stderr] TRANSPOSE function=carried_p node=36 state=2 no-state-port
```

改后，同样六个函数，**同一批 node id**：

```
[stderr] TRANSPOSE function=thrice skip=state node=32 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] TRANSPOSE function=read_one skip=state node=33 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] TRANSPOSE function=read_twice skip=state node=34 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] TRANSPOSE function=read_outer skip=state node=35 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] TRANSPOSE function=carried skip=state node=36 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] TRANSPOSE function=carried_p skip=state node=36 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
```

`no-state-port` 命中次数：改前 plan 6 / 改后 plan **0** / 改后 `feat/compile` 全族 **0** / 改前全族 6。

### 2.2 全族 `feat/compile`，改前改后各一次（判"新增红 0"用）

| | tip | run id | `[SUMMARY]`（原文） |
|---|---|---|---|
| 改后 | `7a8c0fdd86` | `20261129-112442-931974` | `[SUMMARY] total: 2764, pass: 2745, fail: 13, known failures: 6` |
| 改前 | `5319bb219f` | `20261129-112619-1080776` | `[SUMMARY] total: 2764, pass: 2745, fail: 13, known failures: 6` |

`[tier] fast: 116 plan file(s), 2764 declared test entries, 2764 started` 两次相同。逐名差：13 个名字**完全一致**（唯一的 diff 是 `stream.interval_loop_not_materialised` 的耗时字符串 `6.45 s` 对 `6.17 s`，我第一版正则只剥 `… ms` 才把它当成差异）。**新增红 0，转绿 0。**

## 3. 为什么是"遍自己的账错"——`no-state-port` 的那一行

`src/stdlib/transforms/transpose/walk.cpp`（下文行号均指改前 `5319bb219f`）：

- `:2895` `regionPorts = function->regionPorts(bodyRegionOld)`；
- `:2906` `iterates = loopHasIterable(loopKindOf(ref))`；
- `:2922` `stateCount = iterates ? regionPorts.size() - 1 : regionPorts.size()`；
- `:3324` `portIndex = (iterates ? 1 : 2) + i`；
- `:3325-3327` 注释原文：*"A state port this loop does not have is a count that disagrees with the region's ports -- **the walk's own defect, not the program's** -- so it refuses rather than reading a space off nothing."*；
- `:3314-3318` 注释原文（说明机器槽位**本来就要被走过、按类型跳过**）：*"a state with no cotangent space (**the lowered iterator `int..`, the done flag `bool`**) takes no place in the reverse loop, exactly as `jvp` leaves it unpaired"*。

而前端的形状是（`src/compile/src/gir/builder_control.cpp`）：

- `:3501-3504` 注释原文：*"`for i in a..b` … the library's `Range`, which turns into a stream through its own `__iter__` … **There is no loop form of an interval**"*；引入它的提交是 `e49bdeae88`（2026-11-23 21:25:52，`range-ri: a..b 的值是 Range，for 走它的迭代器`，23 个文件里没有 transpose 一行）；
- `:3517-3526` 分派；`:4259-4261` `machineTypes{stream, Type::Bool()}` 再拼状态；`:4321` `machineInitial{sequence, false}` + 状态；`:4559` `addRegionLoopNode(LoopKind::While, machineType)`；`:4570` `attachVisibleLoopState(..., 2, ...)`。

⇒ 机器环的 Norm 输入与体区域端口都是 `2+k`，`LoopView::stateCount_`（`src/kernel/runtime/loop.cpp:93`）也数 `2+k`；所以 `stateCount` 没错，**错的是基址**：`(iterates ? 1 : 2)` 与 `jvp.cpp:3392` 的 `stateStart = loopHasIterable(kind) ? 1 : 0` 不一致。`i` 走到 `k` 时 `portIndex = k+2 = size`，于是 k=1 读 `state=1`、k=2 读 `state=2`——**6/6 算术吻合**。

改法：`walk.cpp:3324` 的 `(iterates ? 1 : 2)` → `(iterates ? 1 : 0)`，一行；提交 `7a8c0fdd86`，`git show --stat` 只有 `src/stdlib/transforms/transpose/walk.cpp | 2 +-`。

## 4. 改完之后 6 条停在哪一堵墙

`walk.cpp:3658`：`if (!armsOk || bodyCotangent == rt::kInvalidNodeRef) { refuse(State); … }`——**体的走法没有交回余切**。旁证：改后的读数里连一条 `ESCAPE …` 也没有（改前 `read_twice` 那一条会打 `arm-join-entry …`），说明流程没走到逃逸/捕获那一段，是被体先挡下的。

而那行还顺手加了个 `why=` 注解（`:3674`）：

```cpp
if (camel::core::loopHasCondition(rt::loopBodyOf(*function, ref).kind)) {
    os << " why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose";
}
```

`loopHasCondition(kind) = kind != For`（`src/kernel/include/camel/core/loop_kind.h:35`），而前端降出来的机器环**就是 `While`** ⇒ 这句注解对机器环恒真。`:3661-3673` 的注释讲的是"**自己决定轮数**的循环不是线性的"——对 `Range` 上的机器环不成立（轮数是固定的）。所以这句 `why=` 与 `state` 这个词一样：**它是一个猜测，不是这次拒绝的真实原因**（真实原因是 `bodyCotangent == kInvalid`）。

**所以 6 条红现在要的不是端口算术，而是 plan 断言的那件事**：`TRANSPOSE function=<f> carried=<n> node=<> origin=0 captures=<n> answer=…`——体里读的那个线性值要被当成捕获/残差交回去。这与 `internal/reports/2026-11-29-red-triage-26959749c4.cn.md:48-50` 指的 `signature.cpp:298/314` 是同一片。

## 5. 两处更正（本轮实测要求作废旧判词）

1. **"一因七条"拆成 6 + 1。** 第 7 条 `transpose_loop_escape.int_is_a_zero_tangent_space.nvm` **不是**同一个墙：它 exit 1、stdout 已打出 `10.0`，stderr 是
   `READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}` +
   `transforms: jvp has no forward transform for this function`（`test/cases/compile/transforms/transpose_loop_escape_int.cml:59:28`）。它在 **jvp 侧**。
2. **`internal/reports/2026-11-29-red-triage-26959749c4.cn.md:23` 的"已知缺口"定性作废。** 那条引的是 `walk.cpp:3333-3336` 的注释"a rule that needs the round's own state still refuses"——但触发那 6 条的**不是**这一支，而是 `:3328-3332` 的计数/基址错配（其自带注释已说这是遍自身的缺陷）。按第 3、4 节的读数，这 6 条属"该有而没建"，不是"设计内拒绝"。措辞该改的地方在 `transpose_operator.cpp:205-206`：`"a loop carries its state out of itself, and that shape has no transpose"` 把一次账错写成了语言限制。

## 6. 判据逐条（授权方给的 a–e）

- **a) `transforms.plan.toml`**：`229/220/8/known 1` → 改后仍是 `229/220/8/known 1`，**不是预期的 `8 → 2`**。逐名差见 2.1；变的是拒绝行（`no-state-port` → `why=a-condition-or-body-…`）。
- **b) `feat/compile` 全族**：`2764/2745/13/known 6` 改前改后**逐名相同**，**新增红 0**，也无转绿。
- **c) 手写 `while` 那一路**：**无覆盖**。`test/cases/compile/transforms/` 里没有一条 plan 转置过手写的 `loop … while`（该目录里 `while` 只出现在正文注释里）；手写 while 的用例在 `test/cases/compile/literals/context_loop_state.cml:18` 这类地方，走的是普通路径。另：改前基址 2 对手写 while（端口 = 状态，`builder_expr.cpp:1570-1572` 的 `loop … while` ⇒ `While`；`builder_control.cpp:4799/4851/5052` 的 `portAt = index + (iterable ? 1 : 0)`）本来就读不到，且 `:2923` 的守卫（`size < 3` ⇒ `why=the-loop-carries-no-state`）先把它拦下，所以**这一行改不到它，也测不到它**。
- **d) `git show --stat`**：`7a8c0fdd86` → `src/stdlib/transforms/transpose/walk.cpp | 2 +-`，**一个文件**。
- **e) 树干净**：`git status --porcelain` 0 行；`git rev-list --left-right --count origin/integration...HEAD` = `0 4`（改后为 `0 5`，见第 7 节提交）。

## 7. 边界与未做

- 除 `:3324` 一行外没有改任何文件；`:2923` 的守卫**只看不改**（它拦的是"端口太少"，属于另一件事，记在这里）。
- 没有加 case、没有改 plan、没有动 `known_fail`、没有动 `baseline.json`。
- 手写 while 的转置**无覆盖**（见 6c），所以"没被改坏"是算术上成立、测试上没证据。
- `state` 这个词在 `walk.cpp` 至少三处含义不同：`:2898`（没有体区域/端口）、`:2924`（端口太少，`why=the-loop-carries-no-state`）、`:3328`（本轮修的账错）、`:3674`（体没交回余切，附一句条件注解）。**按词判读会把人领错**——这一轮两次实测（`skip=condition` 与 `skip=state … why=…`）都是被这个词领到错的地方。

## 8. 三个编号空间：一个常数 `2` 在四处被当成同一个意思

上一节把墙从 `no-state-port` 推到了 `:3658`（`!armsOk || bodyCotangent == kInvalid`）。这一节是那一堵墙的只读诊断：**体没有拒，`kInvalid` 是算术上必然的**。

### 8.1 六条读数（完整 stderr，按顺序）

口径：runner 每次只打**最后 12 行**，被截会打一行 `[name] omitted N line(s) above`（`test/tools/run-tests.mjs:1931-1967`）。六个块里都没有那行 ⇒ 下面就是全文。run `20261129-112348-898852`，tip `7a8c0fdd86`。

```
### transpose_runs_a_loop_rounds_backwards.nvm   (stdout: (empty))
[stderr] LAW_APPLIED {"transform":"transpose","function":"thrice","law":"mul_t","uri":":op/mul_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"thrice","law":"mul_t","uri":":op/mul_d"}
[stderr] TRANSPOSE function=thrice skip=state node=32 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] (transpose_loop)/…/test/cases/compile/transforms/transpose_loop.cml:24:22: [Error]: … a loop carries its state out of itself, and…

### transpose_loop_escape.names_the_value_one_read.nvm   (stdout: (empty))
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_one","law":"add_t","uri":":op/add_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_one","law":"mul_t","uri":":op/mul_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_one","law":"add_t","uri":":op/add_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_one","law":"mul_t","uri":":op/mul_d"}
[stderr] TRANSPOSE function=read_one skip=state node=33 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] (transpose_loop_escape_reads_one)/…/transpose_loop_escape_reads_one.cml:20:16: [Error]: … a loop ca…

### transpose_loop_escape.one_value_read_twice_is_one_capture.nvm   (stdout: (empty))
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_twice","law":"add_t","uri":":op/add_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_twice","law":"mul_t","uri":":op/mul_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_twice","law":"add_t","uri":":op/add_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_twice","law":"mul_t","uri":":op/mul_d"}
[stderr] TRANSPOSE function=read_twice skip=state node=34 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] (transpose_loop_escape_reads_twice)/…/transpose_loop_escape_reads_twice.cml:18:16: [Error]: … a loo…

### transpose_loop_escape.two_values_of_two_kinds.nvm   (stdout: (empty))
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"add_t","uri":":op/add_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"mul_t","uri":":op/mul_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"add_t","uri":":op/add_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"read_outer","law":"mul_t","uri":":op/mul_d"}
[stderr] TRANSPOSE function=read_outer skip=state node=35 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] (transpose_loop_escape_reads_outer)/…/transpose_loop_escape_reads_outer.cml:24:16: [Error]: … a loo…

### transpose_loop_escape.two_states_before_the_escape.nvm   (stdout: 10.0 / 10.0 / 7.0)
[stderr] TRANSPOSE function=carried skip=state node=36 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] (transpose_loop_escape_two_states)/…/transpose_loop_escape_two_states.cml:47:16: [Error]: … a loop …

### transpose_loop_escape.second_state_of_the_same_loop.nvm   (stdout: 7.0)
[stderr] LAW_APPLIED {"transform":"transpose","function":"carried_p","law":"add_t","uri":":op/add_d"}
[stderr] LAW_APPLIED {"transform":"transpose","function":"carried_p","law":"add_t","uri":":op/add_d"}
[stderr] TRANSPOSE function=carried_p skip=state node=36 origin=0 why=a-condition-or-body-that-reads-a-linear-value-leaves-no-transpose
[stderr] (transpose_loop_state_second)/…/transpose_loop_state_second.cml:42:16: [Error]: … a loop carries it…
```

两个观察：① 五条**体的法则跑过了**（`LAW_APPLIED` 1–4 条）⇒ 体的走法在工作；② 只有两状态的 `carried` 一条 `LAW_APPLIED` 都没有（它的 seed 大概为空，`:3503-3515` 的 `seededTheStates` 分支），这是另一个观察，不改变下面的判定。

### 8.2 `kInvalid` 不是体传出来的，是 `walk.cpp:3571-3574` 自己算的

```cpp
3517   std::vector<gc_node_ref_t> statePorts(
3518       regionPorts.begin() + (iterates ? 1 : 2),
3519       regionPorts.end());
3526   std::vector<gc_node_ref_t> back(statePorts.size(), rt::kInvalidNodeRef);
...
3571   const gc_node_ref_t bodyCotangent =
3572       carriedStates.empty() || carriedStates.front() >= back.size()
3573           ? rt::kInvalidNodeRef
3574           : back[carriedStates.front()];
3658   if (!armsOk || bodyCotangent == rt::kInvalidNodeRef) {
3659       refuse(TransposeRefusalCause::State);
```

体那一侧只有三条出口，**六条读数里一条都没出现**：`:3558-3560` 的 `arm-stop … why=no-addition-for-a-stop`（配 `:3561 armsOk = false`）、`:3353` 的 `allowEscapes`、`runSeeded`（`:1071` 定义、`:3546` 调用）返回的 `answer[i]` 为 `kInvalid` 时 `:3551` 的 `continue`（只把 `back[i]` 留空）。⇒ **`armsOk` 没被置假，体没拒；拒的是 `bodyCotangent`。**

为什么它必然 `kInvalid`：机器环的 `regionPorts.size() = 2 + k`（`[stream, done, states…]`），于是

- `statePorts` / `back` 长度 = `2 + k − 2 = k`，编号是"**机器槽位之后**"（0..k−1）；
- `carriedStates` 装的是 `i`，而 `:3324` 现在是 `(iterates ? 1 : 0) + i` ⇒ 对机器环它是**整张端口表**的编号（从 2 起，`carriedStates.front() = 2`）；
- 于是 `carriedStates.front() = 2 >= back.size() = k`：k=1 时 `2 ≥ 1`、k=2 时 `2 ≥ 2` ⇒ **恒 `kInvalid`**，与体答得对不对无关。

同一处还有第二个消费者：`:3698` `const gc_node_ref_t part = i < back.size() ? back[i] : kInvalid;` —— 机器环的 `i` 是端口号（≥2）、`back.size() = k` ⇒ 恒走 `:3700-3701` 的 `zeroOf(regionPorts[(iterates ? 1 : 2) + i])` 分支，即每个被携带的状态只拿回零。

`carriedStates` / `stateComponent` 的生成处（上一节改过基址的那段，`:3344-3345`）：`stateComponent[i] = carriedStates.size(); carriedStates.push_back(i);` ⇒ `stateComponent[i]` 是**分量**编号（跳过无余切空间的槽位），`carriedStates` 是**端口**编号，`back` 用第三种（端口号减 2）。**三个编号空间，一个常数 `2` 在四处被当成同一个意思**：`regionPorts`（2+k 项）、`oldNorm`（2+k 项，`:3588` 的 base 2 因此是对的）、`statePorts`/`back`（k 项）、`carriedStates`（端口号）。

### 8.3 那六条 plan 断言要的东西，各自的生成处

| 断言 | 生成处 |
|---|---|
| `TRANSPOSE function=<f> carried=<n> node=… captures=<n> answer=summed\|per-target` | **`walk.cpp:3620-3624`**（一处打印）；`captures` = `caught.size()`（逃逸集，`:3578-3580` 排序），`answer` = `answerSummed`（`:3606-3607`） |
| `ESCAPE target=… from=… kindOfFrom/kindOfTarget/typeOfTarget/norm/with` | `walk.cpp:3632-3653` |
| `TRANSPOSE function=<f> graph=…`（`thrice`/`quad`/`carried_p` 那几条） | `walk.cpp:4846`（整个 member 建完之后） |

三处**全在一个闸门后面**：`:3608` `if (armsOk && bodyCotangent != rt::kInvalidNodeRef && !caught.empty())`。`bodyCotangent` 恒 `kInvalid` ⇒ 打印、`ESCAPE`、`carried=` 都到不了，`:4846` 的 `graph=` 更到不了。

plan 侧逐条（`test/plans/feat/compile/transforms.plan.toml`）：`:971-981` `transpose_runs_a_loop_rounds_backwards`（`TRANSPOSE function=thrice graph=`、`nodes=11 arms=0 rhs=mul_t`、`8.0`、`16.0`）；`:1021` + `pin` `:1053`（`carried=1 … captures=1 answer=summed`）；`:1065` + `:1090`（同形）；`:1124` + `:1151`（`carried=2 … captures=2 answer=per-target`）；`:1192-1202`（行为数 `7.0/10.0/20.0`）；`:1205-1215`（`carried_p graph=`、`7.0`、`14.0`）。A/B 的出处：`src/stdlib/transforms/transpose/signature.cpp:294-298`（"the same case, the same line, `skip=state` instead of `carried=1`"）。

### 8.4 判定

**"别的原因"** —— 既不是"体里的线性值捕获没实现"（捕获的累加器、`ESCAPE` 行、`carried=`/`answer=` 全在 `:3595-3730` 写好了），也不是被 `condition` 那条恒真判据挡（`:3674` 的 `why=` 只在 `:3658` **决定之后**加一句注解，不参与判定）；挡它的是 **`:3571-3574` 拿 `carriedStates`（端口编号，机器环从 2 起）去索引 `back`（长度 k、按端口减 2 编号）**。

一句话的连续性：上一节修的是"状态数"与"读端口的基址"不一致，这一处是"读端口的基址"与"装余切的向量长度"不一致——**同一个常数 `2`，四种含义**。所以它不是一行能收的；下一件事是只读确认 `runSeeded` 的 `answer` 是 per seed 还是 per 状态（`:1071` 定义、`:3546` 调用、`:3551` 的 `continue`、`answer[i]` 的 `i` 从哪来），那一件事决定"把 `back`/`statePorts` 也按整张端口表编号"和"把 `:3574`/`:3698` 换成分量号"哪一个对。

**`k=3` 时不拒，而是静默取错状态的余切**——这是最危险的一格，今天的用例只覆盖 `k=1`/`k=2`。

## 9. 修法 A 落地后的读数（`0adc379265`）

A 是"把同一个规则写成同一个式子"：`statePorts`（`:3518`）、`oldNorm` 的读（`:3588`）、反向体的两处 `regionPorts` 读（`:3700-3701`）都从 `(iterates ? 1 : 2)` 改成 `(iterates ? 1 : 0)`，`stateCount` 一个端口一个号、机器槽位按类型跳过。改的是 `walk.cpp` 一个文件、三处、四行。

**现状一句**：A 落地后 `:3658` 打通、member 建出来，但**比 plan 形状多 25 个节点且反向跑不回来（5 条 40 s 超时）**。

读数（`test/plans/feat/compile/transforms.plan.toml`，tip `0adc379265`）：

- **`:3658` 那堵墙消失了**：`skip=state` 0 行、`no-state-port` 0 行；`read_one`/`read_twice`/`carried_p`/`read_outer` 都打印出了 plan 钉的 `TRANSPOSE … carried=<n> … captures=<n> answer=<summed|per-target>` 与 `ESCAPE …`（`norm=[…]`/`with=[…]` 三段齐全）。
- **但没有转绿**：6 条里 5 条 40 s 超时（各跑两次都超时），第 6 条 `read_outer` 走到**另一堵**墙——`skip=law-reads-a-value uri=:op/mul_d position=0 operand-types=float,float reason=the rule's right side reads a value the caller does not carry`，在环外，与本节无关。
- 已建成的 member 与 plan 的**节点数**不一致：`TRANSPOSE function=thrice graph=323 type=(float) => (float,) nodes=36 arms=0 rhs=mul_t`（plan 钉 `nodes=11`），`read_one` `nodes=37`（钉 12）、`read_twice` `38`、`carried_p` `46`——每一条都多 25 个节点；`arms=0` 与 `rhs=` 一致，签名 `type=(float) => (float,)` 也一致。
- 其它 plan 的异动：`feat/transforms` 里 `floatgate.f32_loop_state_cotangent_port` 超时、四条 `compositions.*` 红（本会话没有改动前的同 plan 读数，不能判定新旧）；`feat/linear/loops` 里 `loops.grad_loop_collect` 第 4 行 `1` → `1000`（前三个数 `6.0/3.0/1998.0` 正确）、`loops.open_rank_round_iterate_round` 的诊断行列 `:12:` → `:10:43:`（没有 `TRANSPOSE` 行，与本改动无涉）。

结论：A 把墙推到了"建成的 member 不对"（节点数 +25、跑不完）与"环外的法则墙"两处，**没有把 6 条转绿**，因此 A 这一笔现在不能进队列；上面每一条都是下一张卡的入口。

**待补用例（留给决策者/后续卡；plan 是元层，本页不写 plan）**：`k=3`（三状态环）的转置今天**没有覆盖**。A 之前那是 `back[2]` 会取到第三个状态、静默错的一格；A 之后算术上闭合，但仍没有任何 plan 跑 `k=3`，`nodes=` 的形状也没有 pin。该补的是一条三状态环（`loop s = x, p = x, r = x for i in 0..3 do …`）的 `TRANSPOSE … carried=3` 行，加一个能分清"第 1 个状态"与"第 3 个状态"余切的数。

## 10. 那 25 个节点与"跑不回来"是同一台机器：重数轮数的那只环

### 10.1 36 个节点是什么（`nodes=36` vs plan 的 `nodes=11`）

**没有 dump 可交，理由先写明**：`thrice` 的 member 只在 `camel … --trace transforms` 里存在，case 的 args 由 plan 固定（`test/plans/feat/compile/transforms.plan.toml:975`），本轮不改 plan ⇒ 插不进 `std::gir`；host 侧也没有任意命令入口（`internal/tools/camel-remote.ps1` 的 29 个参数里没有跑命令的一项，`-Entry` 只在 `-UpdateGolden` 下生效）。所以下面这份是**按建点逐个数出来的**，不是 dump，并且用六条用例的 `nodes=` 差分交叉验证。

| 来历 | 建点 | 约几个 |
|---|---|---|
| 反向体的轮号端口、状态余切端口、`s*2.0` 的 `mul_t`、答案的读 | `:3276-3278`、`:3347`、兜底与答案 `:3872-3938` | 6 |
| 反向环的 round 分量（`previous = sub_l`、`roundSlot`、双分量 tuple） | `:3732-3742`、`:3864-3865`、`:3743-3750` | 4 |
| 反向环自己的条件区（端口 ×2、`0`、`ge_l`） | `:3771-3784`、`pullback.cpp:5633-5645` | 4 |
| **重数轮数那只环**：两个区、6 个端口、`pull`、`tag_is_null`、`add_l`、两个分支臂各一个 tuple、`tag_unwrap`、`accs`、join、`countLoop`、`countRound`、`counted`、两个 `sub_l` 与常量 | `:3113-3262` | **~21** |

差分读数与这份清单一致：`thrice` 36、`read_one` 37（+1 逃逸累加器）、`read_twice` 38（同一个和再加一个 product）、`carried_p` 46（第二个状态与 per-target 答案各加一点），而 plan 钉的 11/12 正是**迭代形状**（没有 round 分量、没有条件区、轮数就是序列的长度）；`arms=0`、`rhs=`、`type=` 全部一致。

⇒ **那 25 个不是"多出来的坏东西"，是机器环（front end 建的环）的转置必须付的代价**：`walk.cpp:3006-3014` 的注释说得明白——"a loop the front end built is the machine's … a transpose has no tape to read -- so the control is run again, in a loop of its own: pull the same stream, count the pulls"。迭代环的轮数是数组长度（`:2983-2988`），机器环的轮数只能**把控制重跑一遍数出来**。plan 的 `nodes=11` 钉的是改动前的迭代形状，对机器环已经过期（元层，不在本轮改）。

### 10.2 `with`/状态表**没有**把两个机器槽位当状态（这一条把我的首选猜法否掉了）

逐个贴原文：

- 反向体的状态分量：`walk.cpp:3689-3694` `for (size_t i = 0; i < stateCount; ++i) { if (stateComponent[i] == kNoComponent) { continue; }` —— 机器槽位没有余切空间，`stateComponent` 是 `kNoComponent`，**在进入 `regionParts` 之前就被跳过**（`:3344-3345` 只在有余切空间时才 `stateComponent[i] = carriedStates.size()`）。
- 反向环的种子：`:3804-3812` 同样 `if (stateComponent[i] == kNoComponent) { continue; }`，只给有分量的状态加 `loopNorm`。
- 反向体的端口：`newPorts` 里只有 `ctPorts`（`:3347`）与逃逸累加器（`:3717-3719`），机器槽位没有端口。
- round 分量插在最前：`:3732` `const size_t roundComponent = iterates ? 0 : 1;` + `:3740-3741` `regionParts.insert(regionParts.begin(), previous); componentTypes.insert(..., Type::Int64());`
- 消费点：`:3893` `component(roundComponent + stateComponent[i])`、`:3898` `component(roundComponent + carriedCount + i)`、`:3924-3926` `singleState = carriedStates.front(); initial = stateInitials[singleState]` —— 都是**分量号**，没有第二套号。
- 而且 `portBase = 2` 在代码里**不存在**：GIR 侧唯一的端口基址规则是 `builder_control.cpp:5052`（同 `:4799`、`:4894`）`const size_t portAt = index + (camel::core::loopHasIterable(loop->loopKind()) ? 1 : 0);`，取值 0 或 1；`:4570` 的 `attachVisibleLoopState(loopNode, declaredTypes, 2, gct)` 里的 2 是可见状态的起始偏移，不是端口的基址。
- 读数佐证：`read_one` 的 `norm=[5,6,0,]`（3 项 = 轮数 + 1 个种子 + 1 个逃逸零）、两状态那条 `norm=[7,8,0,0,]`（4 项 = 轮数 + 2 个种子 + 1 个零），`with=[…]` 恒 3 项（`regionResult`、`condResult`、`roundSlot`，`:3866-3869`）——**机器槽位一项都没进 `norm`/`with`/状态表**。

### 10.3 不终止在哪：重数轮数那只环的旗子永远不变

- 超时那条 `thrice` 的**最后一次打印**：stdout 只有 `8.0`（case 第 25 行 `println(thrice(1.0))`），stderr 最后一行是 `TRANSPOSE function=thrice graph=323 … nodes=36 …` 与 `TRANSPOSE op signature=… same=yes`。后者由 `transpose_operator.cpp:551-555` 打印，在 `buildTransposeGraph` **返回之后** ⇒ member 已经建完，卡住的是 `println(three_back(1.0))`（case 第 26 行），不是编译。没有 `-v` 行级日志可得（args 固定），但代码把那只环的唯一可能位置定死了：机器环转置在运行时**先跑重数轮数那只环**（`:3113-3262`），它的值是反向环的 `firstRound`。
- 那只环的接线：`notOver` 是**false 常量**（`:3115-3118` `materializeStaticValue(toSlot<bool>(false), Type::Bool(), …)`）；条件是"还在跑"：`:3129-3135` `eq_b(countPorts[1], notOver)` ⇒ `flag == false` 时继续；初值 `countNorm = {streamValue, notOver, 0}`（`:3234-3238`）⇒ 初始 `flag = false` ✓。
- 但**"流已结束"那一臂把旗子写成 `notOver`（false）**：`:3207-3213`
  `// The round the stream is over: nothing more to read, so the stream stays as it is and the flag says the stream is finished.` 下面 `const gc_node_ref_t keptStream = tupleOf({countBodyPorts[0], notOver, nextCount}, machineTypes).first;`
  —— 臂自己的注释说"the flag says the stream is finished"，代码写的是"还没结束"的那个常量；同一区里现成的正确值是 `:3192-3194` 的 `over = tag_is_null(pull)`。
- 于是：pull 答 null ⇒ 进"已结束"臂 ⇒ 旗子仍是 false ⇒ 条件仍真 ⇒ 流原样保留再 pull ⇒ 又是 null ⇒ …… **无限循环**，而且每轮不打印任何东西。这与"40 s 一点新输出都没有、两次尝试都超时"完全一致。

### 10.4 判定

**是同一个原因**：那 25 个节点就是这只重数轮数的环（机器环独有的代价，本身是设计），而"跑不回来"就是它的旗子写错——两者同一处、同一台机器。**修它不在 `portBase`，也不在 `roundComponent`**：在 `walk.cpp:3207-3213` 的那一臂（把 `notOver` 换成 `over`，或换成一个 `true` 常量，并让条件/初值跟着那套编码对齐）。修好之后 `nodes=` 应当仍是 36（plan 的 11 是迭代形状的旧钉，要不要 repin 是元层的决定）。

顺带两条读数，与本卡的四样分开记：手写 `while` 的转置**有覆盖**（`transpose_loop_condition_reads_state` 改后仍 PASS，它是 `iterates == false` 的另一支）；迭代环与 tape 环全部 PASS（`vjp_loop.rounds_are_undone_in_reverse`、`vjp_loop_gradient.*`、`vjp_loop_state_unread_answers_zero.*`）——**悬住的只有机器环这一支**，正好落在 10.3 那只环上。

## 11. 那只环的旗子改对之后（`1e2a75ee49`）

一处一个词：`walk.cpp:3212`「流已结束」那一臂的 `notOver` → `over`（`over` 就是 `:3192-3194` 的 `tag_is_null(pull)`，与 `notOver` 同一套 bool 编码；条件 `:3129-3135` 与初值 `:3236` 都没动）。`git show --stat` 只有 `walk.cpp`，1+/1−。

### 11.1 六条用例的结局（`transforms.plan.toml`，tip `1e2a75ee49`，run `20261129_115745_34896_j0qt`）

`[SUMMARY] total: 229, pass: 222, fail: 6, known failures: 1`（改前 `220/8/1` 且 **timed out: 5**）；`[TREE] clean … 0 before, 0 after, 981 directories watched`。

| 用例 | 改前 | 改后 |
|---|---|---|
| `thrice`（`transpose_runs_a_loop_rounds_backwards`） | 40 s 超时 ×2 | **跑完**：stdout `8.0` / `(8.0)` / `(16.0)` / `16.0` / `(16.0)`（case `:25-30` 五行，正反两个函数都答对）；只剩 `nodes=` 钉过期 |
| `read_one`（`names_the_value_one_read`） | 40 s 超时 ×2 | **跑完**：`(15.0)`（plan 钉 `15.0` ✓）；只剩 `nodes=` 与 `ESCAPE` 两条钉过期 |
| `read_twice`（`one_value_read_twice_is_one_capture`） | 40 s 超时 ×2 | **跑完**：`(22.0)`（plan 钉 `22`✓）；同样只剩那两条钉 |
| `two_states_before_the_escape` | 40 s 超时 ×2 | **PASS** |
| `second_state_of_the_same_loop` | 40 s 超时 ×2 | **PASS** |
| `two_values_of_two_kinds` | 明确红（环外的 law 墙） | 仍明确红，同一句 law 墙 |

**没有一条仍超时** ⇒ `notOver` 只在这一处被当成"结束"用（§11.3）。

### 11.2 剩下的三条红钉的是**迭代形状**

- `nodes=`：`thrice` 36（钉 11）、`read_one` 37（钉 12）、`read_twice` 38（钉 12 位）；`quad` 也是 36。
- `ESCAPE` 那行：`norm=[<>,<>,] with=[<>,<>,]`（钉 **2+2**），实际是 `norm=[5,6,0,] with=[32,12,35,]`（**3+3**）——迭代环没有条件区，`with` 只有 `{regionResult, roundValue}`；机器环多一个 `condResult` 与 `roundSlot`（`:3866-3869`），`norm` 多一项转置后的轮数。
三处都是同一件事：**钉的是迭代形状，而机器环的形状不一样**。按授权**本轮不 repin**，另起一笔；repin 的判词要写清"钉的是机器环形状"。

### 11.3 `:3113-3262` 里写 `notOver` 的四处（对称检查）

| 行 | 位置 | 意思 | 对不对 |
|---|---|---|---|
| `:3115` | `const gc_node_ref_t notOver = materializeStaticValue(false)` | 常量：false = "还没结束" | ✓（命名即值） |
| `:3129` | `stillRunning{countPorts[1], notOver}` → `eq_b(flag, false)` | 条件：还在跑 | ✓ |
| `:3236` | `countNorm = {streamValue, notOver, 0}` | 初始化：旗子从"还没结束"开始 | ✓ |
| `:3225` | 继续臂 `tupleOf({restOfStream, notOver, nextCount})` | 继续：流还没完 | ✓ |
| `:3212` | 结束臂 `tupleOf({countBodyPorts[0], over, nextCount})` | 结束：流已完 | **改的就是这一处**（原为 `notOver`） |

### 11.4 两族的读数与耗时

- `feat/compile`（116 plans / 2764）：`[SUMMARY] total: 2764, pass: 2747, fail: 11, known failures: 6`；改前 `2745/13/6`。**新增红 0**（11 个名字是改前 13 个的子集，转绿 2 = `two_states_before_the_escape`、`second_state_of_the_same_loop`）。
- 耗时（墙钟，含构建）：`transforms.plan.toml` **41.4 s**（A 时 278.4 s，A 之前 54.6 s）；`feat/compile` 全族 **119.6 s**（A 时 280.4 s，A 之前 89.6 s）⇒ 回到原量级（差 30 s 是构建与那四条更重的失败用例）。

### 11.5 `ESCAPE` 行新增 `inside=`（`9795aecc44` → `c5284fb175`）

`ESCAPE` 原来只列 `norm=` 与 `with=`（都是 ref），而机器形状的体区结果是一个 tuple `{stream, flag, state}`：交出去的积在 `with[0]` **里面**、不等于它，行里没有地方说这件事。所以加一格 `inside=[…]`——`with[0]` 所在 region **及其内部各 region** 的节点，升序、上限 24、截断时打 `...`（任何钉的数字列表都匹配不上 `...`，宁可红也不说谎）。

第一次跑就给了反证：`inside=[14,15,16,17,18,31,32]`，而积是 **27** —— 机器环把状态建在**读流的分支臂**里，臂是体区**里面**的 region，不是体区自身；`c5284fb175` 用 `isAncestorOf` 把它改成"体区及其内部"，钉原样通过。

断言没有放宽：`prefix()` 匹配到 `with=` 为止，**arity 用数字断**（`norm` 3 项、`with` 3 项），`norm` 含 `target`，**`inside` 含 `from`**；"等于"那条恒等留给"体区结果就是状态本身"的形状。`:1190-1191` 那两条 2+2 一个字未动。

读数（tip `c5284fb175`，run `20261129_121349_...`）：`[SUMMARY] total: 229, pass: 225, fail: 3, known failures: 1`，`[TREE] clean … 0 before, 0 after`；只剩三条：`two_values_of_two_kinds`（环外的 law 墙，且它的 `ESCAPE` 钉仍是 2+2 而实体是 4+3，下一笔的依据）、`int_is_a_zero_tangent_space`、`cml_var_holding_a_lambda`。
