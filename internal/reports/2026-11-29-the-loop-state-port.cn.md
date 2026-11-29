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
