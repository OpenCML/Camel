# A3（n queens）带 `std::opt`：五个后端，W1 修后**仍然被拒**，原文一字未变

**性质**：读数，不改语义、不改断言。判据 ① 不成立——这就是交回的那一条。枝 `lane/a3-opt-order @ 5dd4c6de1f`（基点 = `lane/opt-order-footprint` 的尖，含 W1 修 `84a48f3295`），读数在两次构建上取：修前 `2026-11-29T23:41:41+08:00`、修后 `23:43:35+08:00`。

一句话：**A3 在 W1 修之后仍然被 `std::opt` 拒，五后端都是同一个拒绝、同一对节点、同一句话；修前修后的原文逐字符相同**。拒绝发生在 `std::opt` 自己的 commit，五个后端都没拿到图，所以"五个后端各有自己的效应检查"这件事在这里没有发生。而**不带 `std::opt`** 时五个后端都跑出 `4`（`--arg n=6`），逐字节相同——程序和后端都没问题，拒的是前置的那一遍。

## 1. 复现（一条用例，四个读数）

用例是新增的 `test/cases/opt/queens_effect_order.cml`（A3 原文，见 §6）；读数脚本 `test/cases/probe/a3_opt_backends.py`，计划 `test/plans/probe/a3_opt_backends.plan.toml`。

```
camel test/cases/opt/queens_effect_order.cml std::opt <backend>          # 0.04–0.14 s
camel test/cases/opt/queens_effect_order.cml std::opt <backend> --arg n=6
camel test/cases/opt/queens_effect_order.cml <backend> --arg n=6         # 不带 std::opt
camel test/cases/opt/inline/var_array_loop_then_write.cml std::opt std::nvm   # 阳性对照
```

`std::cpp` 那一格特殊：它发射源码而不是跑程序，所以读数取 `std::opt std::cpp std::nop` 的源码，再用 `test/tools/cppexec/run.py` 那套 include 根编译、运行（`iostream` 那条路径与 `run.py:88-121` 一致）。**`--arg` 只在 §4 的读数里给**；§2 的拒绝读数一律不带参数，理由见 §7。

## 2. 判据 ①（不成立）：五后端各一份原文

**修后**（W1 修在树上，binary `23:43:35`）——五个后端，exit 全 1，`stdout` 全 0 字节：

```
[refuse std::nvm] exit 1, 0.05 s, stdout 0 bytes
[refuse std::fvm] exit 1, 0.06 s, stdout 0 bytes
[refuse std::jit] exit 1, 0.06 s, stdout 0 bytes
[refuse std::prl] exit 1, 0.10 s, stdout 0 bytes
[refuse std::cpp] exit 1, 0.08 s, stdout 0 bytes, main lines 0
[refuse] refused 5/5: std::nvm std::fvm std::jit std::prl std::cpp
```

五条 stderr 是同一行（逐字符相同，除后端名不在其中）：

```
(queens_effect_order)…test/cases/opt/queens_effect_order.cml:28:27: [Error]: 'std::opt' committed a
graph whose conflicting effects are not ordered: node 41 of graph 'place$spec3' (:var/get), in one
region of graph 'place$spec3', has no order against node 49 of graph 'place$spec3' (:op/assn), and at
least one of the two writes (read variable / write variable): no data edge, no sync edge, no order
edge and no region's GATE input makes one wait for the other, so the commit would …
```

**修前**（同一脚本、同一用例、`builder_resources.cpp` 退回 `84a48f3295^`，binary `23:41:41`）：exit 全 1、stdout 全 0 字节、五条 stderr 与上面**同一句话、同一对节点、同一行号**（`queens_effect_order.cml:28:27`、`node 41` `:var/get` ↔ `node 49` `:op/assn`，`place$spec3`）——两次读数逐字符相同（更早一次修后读数在给用例加注释之前，行号是 `27:27`，那是我改注释造成的位移，不是引擎的差别）。

⇒ **W1 的修对 A3 一格都没动**。判据 ① 不成立，按判词不动语义，原文交回。

## 3. 为什么 W1 够不着 A3（不是"修得不对"，是那个条件不含这一类）

W1 修的那一块（`src/compile/src/gir/builder_resources.cpp:850-872`）只给**"这个 body 自己造的 `var` 格子"**记排序键：

```
const node_handle_t cell = draft.ref(inputs[at]);
const bool localCell     = nodeGraphOf(cell) == graph && isVariable(cell) &&
                           walk.ports.find(inputs[at]) == walk.ports.end() &&
                           !walk.captured.contains(inputs[at]);
if (localCell) { … walk.valueKeys.push_back(…); continue; }
```

A3 的三个数组是 `place` 的 **`var` 参数**（`func place(c: int, n: int, var rows: int[], var up: int[], var down: int[])`），格子是**调用者的 box**，不是 `place` 的 body 造的。于是第三条 `walk.ports.find(inputs[at]) == walk.ports.end()` 为假（它是参数），`localCell` 为假，访问落到下面两支之一：捕获支（`:873` `placeCapturedUse`）或端口支（`:879-883` `addParamUse`）——**两支都往"足迹/签名"里记，没有一支往 `walk.valueKeys` 里记键**。没有键 ⇒ 同一资源上的两次访问不构成一对 ⇒ 没有排序边 ⇒ commit 拒。

同一条 commit 的说明里写的就是这个口径（"The access is now keyed by the box the operand names… the ordering is the only reader of `valueKeys`"），它修的是 `var v = …` 写在**这个 body 里**那一类；`var` 参数这一类在它之外。A3 的两次访问（读 `rows[r]`、写 `rows[r]`）都在 `place$spec3` 的同一个 region 里，所以诊断指的就是它们。

## 4. 判据 ② 的替代读数：不带 `std::opt` 时五后端逐字节相同

带 `std::opt` 时五个后端都到不了运行，值无从比较（`[values] distinct non-empty outputs: 0 []`，`all five equal: False`）。把前置那一遍拿掉，同一个程序、同一参数：

```
[plain std::nvm] exit 0, 0.04 s, stdout '4'
[plain std::fvm] exit 0, 0.04 s, stdout '4'
[plain std::jit] exit 0, 0.06 s, stdout '4'
[plain std::prl] exit 0, 0.08 s, stdout '4'
[plain std::cpp] emits exit 0, 0.04 s, 30083 bytes
[plain std::cpp] build exit 0, 2.71 s
[plain std::cpp] run exit 0, 0.01 s, stdout '4'
[plain] distinct non-empty outputs: 1 ['4']
[plain] all five equal: True
```

（n=6 的皇后解数是 4。）⇒ **程序本身、五个后端、发射的 C++，四处都一致**；分歧只在 `std::opt` 的 commit 那一步。这条同时也说明"五后端"这个维度在这里帮不上忙：拒在它们之前。

## 5. 阳性对照：这个二进制确实装着 W1 的修

同一份读数脚本跑 W1 自己的样例 `test/cases/opt/inline/var_array_loop_then_write.cml`：

```
修后（binary 23:43:35）[control std::nvm] exit 0, stdout '8\n8'
                      [control std::fvm] exit 0, stdout '8\n8'
修前（binary 23:41:41）[control std::nvm] exit 1, stdout ''
                      stderr | (var_array_loop_then_write)…cml:27:18: [Error]: 'std::opt' committed a graph whose
                               conflicting effects are not ordered: node 29 of graph 'main' (a node), in one region …
                      [control std::fvm] 同上
```

⇒ 修前拒、修后跑出 8，**同一套脚本、同一棵树、两次构建**。所以"我的构建没装 W1"这个解释被排除；A3 是 W1 之外的另一类（§3）。

## 6. 判据 ③：`test/plans/feat/opt` 逐名 0 新红

`-Tier fast -Jobs 4`，binary `23:43:35`（修后）：

```
[SUMMARY] total: 1502, pass: 1502, fail: 0
```

本枝**没有**往 `feat/opt` 加条目（A3 仍然被拒，不能把"不拒"写成断言），只带了 W1 自己那条翻绿的计划。用例本体在：

- `test/cases/opt/queens_effect_order.cml` —— 新增，A3 原文 + 出处（`4fc6bef7f7` 的 `benchmarks/rq1/matrix/a3_queens.cml`）；
- `test/plans/probe/a3_opt_backends.plan.toml` —— 四个读数条目（`refuse`/`values`/`control`/`plain`），`tier = "debug"`，是读数不是闸门；
- 等这条缺陷修好，`refuse` 那条读数应成为 `feat/opt` 里的闸门（`e9` 或 `commit_refusal` 均可），断言"exit 0 + 无该诊断"。

## 7. 判据 ④：拒绝的路径

**拒绝发生在 `std::opt` 的 commit，不在任何后端**：五条 exit 1 的 stderr 都是 `'std::opt' committed a graph whose conflicting effects are not ordered`，`stdout` 0 字节，`std::cpp` 连源码都没发射（`main lines 0`）。路径唯一：`std::opt` → 提交（`PassEffectOrder`）→ 在把图交给 `<backend>` 之前就停了。`std::prl` / `std::cpp` 自己的效应检查**没有参与**，因为它们没拿到图——把这条拒绝算到某一个后端头上是错的。

**为什么要单独确认**：`std::prl` 与 `std::cpp` 各有自己的效应相关检查（并行调度与发射都会问顺序），所以"五后端都拒"有两种可能——同一条前置拒绝，或五个各自独立的拒绝。这里是前者，逐字符相同可证。

## 8. 别的口径

- `--arg` 只在 §4 用：`--arg n=<k>` 让 `std::opt` 有常量尺寸可折，A3 在 n=6 上折叠整段搜索的代价未知但明显不是必须付的（另一条读数里 12 个矩阵程序 2.66 s → 881 s 就是这么来的，见枝 `lane/cpp-after-opt` 那页 §6.2）。§2 的拒绝读数不带参数，拒绝与参数无关（修前修后都不带、都一样）。
- `[load]` 本轮 34–64（1m），每次都带 `WARNING: 1m load > 8`；只有 pass/fail 与相对差异可用，没有一条"快/慢"的判断。
- 本枝不 push、不 merge；`coverage-table` 在提交里重算。

## 9. 交回

判据 ① 不成立，按判词不动语义。等决定：回 `lane/opt-order-footprint` 继续修（方向是把 `var` **参数**上的 `Variable` 访问也记进 `walk.valueKeys`，一个 box 一个键，与 `localCell` 同一口径），还是另开一条。§3 的代码位置与两支分流是下一手要看的入口；§5 的对照说明这条活只需要改一处、不需要怀疑构建。
