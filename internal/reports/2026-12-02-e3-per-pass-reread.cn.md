# E3「一个遍的行」怎么切：方法定死，并在当尖 `a7dfddbdc9` 上照它数

- **归档仓绝对路径**：`H:\Projects\Camel-Archive`
  - 结果原件：`H:\Projects\Camel-Archive\CC2027\eval\results\29ea0a011\summary.md`（`:11-13` 逐遍行数、`:23-27` 函数级 iso）
  - 方法原件：`H:\Projects\Camel-Archive\CC2027\eval\scripts\e3_loc.py`（216 行；`summary.md:7` 自己写着 "Counter: non-blank, non-comment lines (scripts/e3_loc.py)"）
  - `DELTA.md:30`：`| fold | 44 / 479；3 / 36 | 47 / 423（含 foldFromTypes）；3 / 36 |`
- **当尖**：`a7dfddbdc9`（`git fetch` 后 `git rev-parse a7dfddbdc9` = `a7dfddbdc9ce`）
- 本页是**只读复核**：仓库 `status --porcelain -uall` **0 行**，`git diff --stat` **空**（未建枝、未提交）

---

## 一、方法三步（每步一句，附原句行号）

### 第 1 步 · 取行（什么算一行）
`e3_loc.py:6-8` 原句：
> "Lines: ONE counter for both languages (`code_lines`): a line counts when, after removing comments (`//` to end of line, `/* ... */`) and the contents of string literals, it still holds a non-blank character. Blank lines and comment-only lines do not count."

实现 `e3_loc.py:48-76`（`code_lines`，Camel 与 C++ 共用同一个计数器）。**空行、纯注释行不算；注释里和字符串里的字符不算。**

### 第 2 步 · 归遍（一行属于哪个遍）
**Camel 侧——靠 `// ---- <段名> ----` 段注释，段头到下一段头前一行**（`e3_loc.py:141-153`）：
> `:141-145` 四个段名的原文是 `"// ---- common subexpressions ----"`、`"// ---- dead values ----"`、`"// ---- constant folding ----"`、`"// ---- saturation ----"`；`:146-153` 把它们按 `order = ["cse", "dce", "fold", "saturate"]` 排好，`bounds[s] = (marks[s], marks[下一个] - 1)`，最后一段到文件末行。

**原生（C++）侧——靠硬编码行区间 + 锚点文本校验**（`e3_loc.py:32-39`、规则在 `:18-19`）：
> ":18-19 Stage ranges are anchored: the first line of each range is checked against an anchor text, so a later pin whose file moved fails loudly instead of counting the wrong lines."
> `:33` `("fold", "value folding (isFoldable, replaceFoldResult, static access/fill/cast, foldDraft)", 81, 253, "fold")`、`:37` `("cse", "cseDraft", 1252, 1370, "cse")`、`:38` `("dce", "gateInputsSurvive, dceDraft", 1371, 1468, "dce")`、`:36` `("fold-branch-pruning", ... , 254, 948, ...)`。

### 第 3 步 · 求和（怎么写成一个数）
`e3_loc.py:79-80`：`count_range(code, a, b) = sum(1 for l in lines_with_code if a <= l <= b)`（不是 b-a+1，**只数真正有代码的行**）。
一个遍的合计 = 它所有区间之和，**再加它的 pass 壳**（`CPP_WRAPPERS`，`:40-44`：`fold` 加 `ConstantFoldPass::apply` 1520-1534、`cse` 加 `CommonSubexpressionPass::apply` 1579-1589、`dce` 加 `DeadCodePass::apply` 1591-1604）；`:186-188` 是"区间 + 壳"的求和处。
`saturate` 特殊：原生侧只是壳，`:195-207` 说明 "std::opt::saturate is a wrapper that runs the Camel pass opt::saturate … there is no separate native implementation of the rules"，所以只数 `OptimizeSaturatePass::apply`。

### `foldFromTypes` 为什么算进 `fold`（423 这个数的来源）
1. 它是 `fold` 的一个**显式 part**，不是顺便带进去的：`e3_loc.py:35`
   > `("fold", "foldFromTypes (type folder shared with foldTypedOperators; new after adb67e081)", 1474, 1519, "foldFromTypes")`
   —— 注释原文就说它 "new after adb67e081"（即在 adb67e081 之后新增、并被归到 fold 这一个遍里）。
2. 求和时它按 stage 名归并：`:183-188` 用 `parts = [(p,a,b) for s,p,a,b,_ in CPP_RANGES if s == stage]` 取该 stage 的**所有** part 再求和 ⇒ 1474-1519 落进 `fold`。
3. 归档的两个数正是这一改动的两侧：`DELTA.md:30` 记 `adb67e081: 44 / 479` → `29ea0a011: 47 / 423（含 foldFromTypes）`；`summary.md:13` 是 `| fold | 47 | 423 | ...`，`e3_loc.json` 的 `stages.fold.native.lines = 423`。

---

## 二、照这个方法在当尖 `a7dfddbdc9` 上数

### 取的命令
```powershell
git -C D:\Temp\ssa-arm archive a7dfddbdc9 src/stdlib/std/cxx/opt src/stdlib/opt.cml | tar -x -C %TEMP%\tip-opt
python D:\Temp\e3_recount.py `
  "$env:TEMP\tip-opt\src\stdlib\opt.cml" `
  "$env:TEMP\tip-opt\src\stdlib\std\cxx\opt\generic\generic.cpp" `
  "$env:TEMP\tip-opt\src\stdlib\std\cxx\opt\opt\opt.cpp"
```
`D:\Temp\e3_recount.py` 是**同一个计数器**（`code_lines` 逐字移植）**同一段头规则**（段注释文本 + `header → 下一段头-1`）的实现；原生侧的行区间在当尖失效（见 §四），改为**按同一个 `e3_loc.py` 点名的函数名**取 `[首行, 末行]` 再 `count_range`。
（`opt.cml` 实为 729 行、`generic.cpp` 实为 2304 行；脚本按 `split("\n")` 计成 730/2305，多出的尾部空行不落进任何有代码的行，不影响任何数。）

### Camel：`src/stdlib/opt.cml`（段头规则，逐遍）
| 段 | 行区间（1-based） | **代码行** |
|---|---|---:|
| shared（imports / `op_text` / `type_text` / `all_nodes`） | 1–56 | 20 |
| **cse** ← `// ---- common subexpressions ----` | 57–307 | **131** |
| **dce** ← `// ---- dead values ----` | 308–379 | **28** |
| **fold** ← `// ---- constant folding ----` | 380–499 | **52** |
| algebraic simplification ← `// ---- algebraic simplification ----`（**当尖新段**） | 500–512 | 4 |
| **saturate** ← `// ---- saturation ----` | 513–524 | **4** |
| inline ← `// ---- inlining ----` | 525–730 | 87 |

段头行号（`src/stdlib/opt.cml` 当尖）：`37`(reading a node as the key，属 shared 尾)、`57`、`308`、`380`、`500`、`513`、`525`。

### 原生：`src/stdlib/std/cxx/opt/**`（按 `e3_loc.py` 点名的函数，逐遍）
**fold / cse / dce 的实现在同一个文件**：`std/cxx/opt/generic/generic.cpp`（2305 行、其中代码行 1706）。

| 遍 | 归入的函数（首-末行，代码行） | 合计 |
|---|---|---:|
| **fold** | `isFoldable` 234-242(9)、`replaceFoldResult` 274-300(21)、`foldStaticAccess` 1210-1258(41)、`foldDraft` 1468-1682(166)、`foldFromTypes` 1930-1971(39)、`foldTypedOperators` 1990-2031(34)、壳 `ConstantFoldPass::apply` 1976-1988(13) | **323** |
| **cse** | `cseDraft` 1686-1823(110)、壳 `CommonSubexpressionPass::apply` 2034-2043(10) | **120** |
| **dce** | `gateInputsSurvive` 1835-1862(28)、`dceDraft` 1866-1920(39)、壳 `DeadCodePass::apply` 2046-2057(12) | **79** |
| fold 的分支剪枝（无 Camel 对应） | `keepBranchForEffects` 71-80(10)、`holdsNoValue` 132-135(4)、`fitsConstantBudget` 149-151(3)、`staticValueOf` 157-204(47)、`isSyncWaitingGate` 227-230(4)、`staticArmOf` 321-346(25)、`joinBlockFragments` 397-525(122)、`pruneBranch` 527-1207(503)、`placeLostStatements` 1401-1467(51) | **769** |
| 共享（cse 用） | `armRegions` 89-107 | 19 |
| **saturate** | `std/cxx/opt/opt/opt.cpp`：`OptimizeSaturatePass::apply` 22-34(10) | **10** |

自洽核对：`fold+cse+dce+pruning+shared = 323+120+79+769+19 = 1310`，`generic.cpp` 代码行 1706 ⇒ 其余 **396** 行是未归入任何遍的辅助函数（`staticValueOf` 之外的 helper 等），可在页里对齐。

### 三个数（逐遍，两种语言）
| 遍 | 归档 `29ea0a011`（summary.md:11-13） | **当尖 `a7dfddbdc9`** | 差 |
|---|---|---|---:|
| cse | 57 / 102 | **131 / 120** | +74 / +18 |
| dce | 26 / 81 | **28 / 79** | +2 / −2 |
| fold | 47 / 423（含 foldFromTypes） | **52 / 323**（含 foldFromTypes 39 行） | +5 / −100 |
| saturate | 4 / 11 | **4 / 10** | 0 / −1 |
| fold 的分支剪枝 | – / 553 | – / **769** | +216 |
| algebraic simplification | 无此段 | **4 / –** | 新段 |
| inline | 归档表无此行 | **87 / –** | 新（当尖 opt.cml 有 inlining 段） |

**cse 从 57→131** 是当尖 `opt.cml` 里 cse 段本身变大（57-307 共 251 行、131 行代码），**不是计数器或段头规则变了**——段头文本与切法逐字沿用归档脚本。

---

## 三、当尖能不能"按逐遍数"？（这题的正面回答）
**Camel 侧：能，且是归档脚本的原规则**——`// ---- <段名> ----` 段头 + `header → 下一段头-1`，一处不差；唯一新增是当尖多出 `// ---- algebraic simplification ----`（500-512），本页把它单列，**没有塞进 fold**；若按归档的四段 order 硬套，这 4 行会并进 fold（fold 记 56），页里两种都写了、不混用。
**原生侧：能到"逐遍"，但区间是重定的**（**不是退到文件组**）：归档脚本的硬编码区间绑在旧路径 `src/passes/opt/generic/generic.cpp`；当尖该实现在 `src/stdlib/std/cxx/opt/generic/generic.cpp`（2304 行、函数被重排），旧区间一对就错。本页改按**同一个脚本点名的函数名**取函数体区间再数——同一计数器、同一次求和，**可复现**（函数名与行号都写在表里）。若决策者要"与归档 423 逐字节可比"，那需要把 `generic.cpp` 重排后的区间重新锚定一次（`e3_loc.py` 的 `:18-19` 正是为此设计的失败方式：**位置动了就要重新锚，不许沿用**）。

## 四、判据自查
- 方法三步每条都有原句行号：§一 的 `:6-8`、`:141-153`、`:32-39/18-19`、`:79-80`、`:40-44`、`:186-188`、`:195-207`、`:35`。第二个人照 §二 的两条命令可重做。
- 当尖读数有命令与原文：§二 的 `git archive` + `python e3_recount.py`，每个数背后的行区间与函数行号都在表里。
- `node scripts/check-doc-links.mjs --citations` → **exit 0**（`1301 of 1301 symbol citation(s) verified, 2868 path citation(s)`）。
- 仓库未改：`status --porcelain -uall` 0 行、`git diff --stat` 空。

## 五、判词
**当尖能按"逐遍"数。** Camel 侧是归档原规则（段注释切分）直接可数：**cse 131 / dce 28 / fold 52 / saturate 4**（另：algebraic 4、inline 87、shared 20）；原生侧在同一文件内按归档点名的函数重定区间后可数：**cse 120 / dce 79 / fold 323**（另：分支剪枝 769、共享 19、saturate 10）。与归档的三个差（+74/+18、+2/−2、+5/−100）来自当尖树自身的变化，不是方法变化——**`fold` 的 323 与归档 423 不可直接相减**，因为归档区间在当尖已失效、需重新锚定后才可比。