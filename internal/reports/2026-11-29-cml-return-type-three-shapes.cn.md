# 一台打印机在三种形状里找人：谁写了返回类型，打印机就替谁愁

**类型**：只读普查 + 一次性探针（`src/`、`plan`、`test/cases`、`cml.cpp` 零改动；探针产物只在树外
`D:\Temp\ret-wall\`）。**对象**：`std::cml` 的 `the return type` 拒绝族
（`SemanticDiag::CmlUnsupportedConstruct`，`:881-891` 的 `checkSignatureType` 触发）。
**背景读数**（`lane-editview-commit`）：这一族 241 例 = `is a tagged or a cell tuple` 145 +
`has the type '<name>'` 90 + `is the named type` 6。

## 0 一句话

这一族**不是一种墙，是三种**：**31/216（14%）是打印机替"没写返回类型的人"发愁**（伪墙）；
**137/216（63%）是作者自己写了 `=> <type>` 而打印机写不出来**（其中 **98 例是 `T!`**，另一条车道正在吃）；
**48/216（22%）拒绝的图在文件里根本没有声明**（综合图、prelude、库图），没有"谁写了什么"可言。
⇒ **把 145/241 当成"用户写了打不出的类型"，那张优先级表有两处会错**：98 例是 `T!`（已有人在修），
31 例是**本来就不该写出来**的东西。

## ① 216 vs 241：两把尺子的口径差

我这台量具（逐字）：

```
树      D:\Projects\Camel（HEAD ff9271069d = origin/integration tip，主检出，git status 空）
binary  D:\Projects\Camel\out\latest\bin\camel.exe
        Camel v0.2.47 (Build e7e45be96e32_archive/..._g1bd68a04c0)
        与 tip 的 src/stdlib/std/cml/cml.cpp 差 21 增 1 删：EACH region 两条 case、
        fail<'K'> 改 fail('K', msg)、kernel 名 std:cml / std::cml 的拼写 —— 都不触 return type 三条路径
语料    test/cases/**：4246 个文件（参考读数那一次是 4255）
读数    SCAN files=4246 printed=894 refused=2156 frontend=1196 timeout=0   家族 61
```

| | 参考读数（`lane-editview-commit`） | 本页 | 差 |
|---|---|---|---|
| `the return type` 总数 | **241** | **216** | −25 |
| tagged or cell | 145 | 132 | −13 |
| has the type | 90 | 78 | −12 |
| named type | **6** | **6** | **0** |
| 其中图名是 `main` | 118（占 241 的 **49.0%**） | 108（占 216 的 **50.0%**） | 比例对得上 |

⇒ **同一形状、不同尺子**：两头差在 binary（我的是 `g1bd68a04c0`，比 tip 老，且不含
`lane/editview-block` 那 18/3 行）与语料（少 9 个文件）。**下面的分类是在我这把尺子上量的，比例与另一把一致**，
所以结论可以照用，绝对值要按上面这张表换算。

## ② 三种形状（判据写在表前）

**判据一（这条拒绝在说谁）**：取诊断首行 `std::cml cannot print <graph>: …` 里的 `<graph>`。
`fail()` 把图名放在最前，且这一句没有被 `cml-sweep` 的掩码吃掉（掩码只换引号里的名字）。

**判据二（"声明里写了 `=>` 没有"）**：**函数级**，不是文件级 —— 在**同一个文件**里找 `func <graph>`
的声明头：从 `func <name>` 走到打开函数体的那个 `{`（沿途跟踪 `()`/`[]`/`<>` 嵌套与引号），
**这个头里没有 `=>`** ⇒ 返回类型是正文末句推出来的。用文件级会误判：这 31 个文件里多数另有带 `=>`
的辅助函数（例：`test/cases/compile/collections/generics.cml` 的 `main` 是 `func main() sync`，
但文件里另有 `=> Map<string, int>` 的函数）。

| 形状 | 例数 | 判据（怎么认出来） | 该谁修 |
|---|---|---|---|
| **伪墙**：声明没写 `=>` | **31**（main 30 + `fill` 1） | 判据二成立 | 打印机：省略箭头（见 ④ 的规则） |
| **真墙·作者写了 tagged** | **98** | 头里是 `=> T!`（`int!`、`Json!`…） | 打印机：`T!` 是有源码拼写的类型（另一条车道已在放行 tagged、只留 cell） |
| **真墙·作者写了其它类型** | **35** has-the-type + **4** named-type | 头里写了 `=> <name>`，而 `checkType` 的 `default:` 拒绝它（`Set<…>`、`Map<…>`、`Shape`、`bf16`、`f16`、`Node`…） | 打印机 / 语言：这些类型今天没有打印面 |
| **无声明**：拒绝的图没人写过 | **48** | 文件里找不到这个图的声明 | 打印机：不该给"没人写的签名"找类型 |

`48` 条细分：`__g_NN__` 这类综合图 **23**、`prelude::operator for` **17**（类型 `int..`）、
库里的 `Rule` **6**、库泛型声明 **2**（`Pair<int>`、`Geo::P`）。
`31` 条细分（按推断出来的类型）：tagged/cell **10**、`never` **6**、`bf16` **4**、`f16` **2**、
`Map<string, int>` / `Set<i32>` / `Set<int>` / `Set<string>` / `Set<Value>` / `Shape` / `Node` /
`NodeKind` 各 **1**。`never` 的六条是 `consistency/entry/exit_after_fault.cml`、`…/exit_code.cml`、
`consistency/fail_never/exit_is_never.cml`、`modules/rules/quant_int8.cml`、
`…/quant_int8_without_change_precision.cml`、`opt/never_exit/exit_last.cml`。

**一条支撑读数（为什么"补箭头"本身不是错）**：`printed` 的 **894** 个程序里，**753** 个的 `main`
也是 `func main() sync`（没写 `=>`）却打成功了 ⇒ **"打印机自己补 `=>`"是常态**，
784 = 753 + 31 里 **96% 能打，4% 才是伪墙**。墙不在"补"，在"补上去的类型恰好写不出来"。

## ③ `hasExitType()` 是**时间**事实，不是**声明**事实

打印机这一侧（`src/stdlib/std/cml/cml.cpp`）：`:801` 取 `graph->funcType()`；`:881-891`
`checkSignatureType()` 里 `if (type->hasExitType()) checkType(type->exitType(), "the return type")`
就是这条拒绝；`:4867-4873` 写签名时同样是 `if (type->hasExitType()) signature += " => " + …`。

它问的那个位的原文（三处）：

1. `src/kernel/include/camel/core/type/composite/func.h:280-283`：
   ```
   /// The result type; void when none is known (see hasExitType).
   Type *exitType() const;
   /// False while the body of an open signature has not decided the result type.
   bool hasExitType() const { return exitType_ != nullptr; }
   ```
   ⇒ 它只说"正文还没决定"，**不说"声明写了没有"**。
2. `src/compile/include/camel/compile/gir/draft_graph_builder.h:112-118`：
   "Completes the signature with **the result type its body decided**" —— 正文一建完就把它填上。
3. `src/compile/src/gir/builder_helpers.h:181-199` `setGraphReturnFromResult()`：正文末句的值就是
   图交出的节点；`if (!graph->funcType()->hasExitType()) graph->setExitType(resultType/Type::Void())`。
   填完以后，**写了 `=>` 的和推出来的，在类型上一模一样**。

**编译期确实知道过**：`src/compile/src/gir/builder_control.cpp:901-915` `declaredExitTypeHere()` 的注释原文
—— *"An undeclared return type is set from the first value returned (see `checkDeclaredReturn`):
**before that, a type that is present was declared**."* —— 但它的条件是"图的 exit 还没设"，
**正文建完这个区分就消失了**，类型和图上都不留一位。

搜法（照 `camel-lane` 的要求留痕）：`git grep -n 'wroteExitType\|declaredExitType\|exitTypeWritten\|hasWrittenExit\|wroteResult\|exitTypeIsWritten\|declaredResult' -- src`
⇒ 只命中 `builder.h:4419` 与 `builder_control.cpp:901,944,948`（编译期这一族），**类型上没有任何"声明写过"的位**。

⇒ **打印机只能从类型反推**。

## ④ 探针：省略箭头是安全的，但"能省"不等于"能转绿"

**做法**（只读；原件未动，副本在 `D:\Temp\ret-wall\probe\`）：取两个"`main` 没写 `=>`、但打印成功"的用例，
用 `std::cml` 打到 `D:\Temp`，**手工删掉打印头里的 `=> <type>` 那一段**，再各编译一次，
比 `std::jgir canonical=true` 的全文。**正对照**是"原样打印件再编译"——它必须与原件等价，
否则量具本身有问题。

```
test/cases/compile/array_shape/binding.cml
  source header   func main() sync
  printed header  func main() => f32 sync        ← 删掉 "=> f32"
  original  jgir status=0 bytes=6355
  control   jgir status=0 bytes=6355 same=true
  no-arrow  jgir status=0 bytes=6355 same=true   ← 逐字节相同

test/cases/compile/array_shape/linear.cml
  source header   func main() sync
  printed header  func main() => int sync        ← 删掉 "=> int"
  original  jgir status=0 bytes=5418
  control   jgir status=0 bytes=5418 same=true
  no-arrow  jgir status=0 bytes=5418 same=true   ← 逐字节相同
```

**反推规则**（按可靠性排；打印机自己就能判）：
1. **`Void` ⇒ 省略**：函数不交值，写不写一样（`checkType` 认 `Void`，所以今天会写成 `=> void`，这一格本来就不该写）。
2. **"图的出口就是正文最后打印的那句语句的值" ⇒ 省略**：`setGraphReturnFromResult`（`:195`）保证
   return 节点是正文那个值节点，打印出来的正文末句也就是它，前端会重新推出**同一个**类型（④ 实测逐字节相同）。
3. **其余必须写**：出口不是正文末句的值（分支汇合、`return`、块的值），或类型本就该由声明固定 ——
   省掉会把程序变成另一个类型。

**一句必须写在旁边的**：**能省 ≠ 能转绿**。拒绝发生在 `checkSignatureType`（签名检查，正文之前），
越不过它就到不了正文 ⇒ **这 31 条除它以外还有没有第二道墙，这次读不出来**；
那要"改一行 `cml.cpp` 再跑"才有的读数（`cml.cpp` 是 `lane-editview-commit` 的文件）。
所以这次能给的是两个界：**上限 31 全部**；**下限 6**（`never` 那 6 条，`TypeCode::Never`
是源码可写的类型 —— 语料 `test/cases/consistency/fail_never/fail_no_message.cml:7` 就有 `func boom() => never`，
`src/kernel/include/camel/core/type/base.h:106` 有 `Never` —— 在 `checkType` 的 switch 里加一句
`case TypeCode::Never: return;` 就清，与省略箭头无关）。

## ⑤ 怎么重跑，产物在哪

```
D:\Temp\ret-wall\scan.mjs      扫描：cml-sweep 的第一段，但保留未掩码的 reason 与图名
D:\Temp\ret-wall\classify.mjs  按"声明头有没有 =>"分类（判据二）
D:\Temp\ret-wall\probe.mjs     ④ 的探针
D:\Temp\ret-wall\camel-tip.tsv 4246 行 verdict/rel/graph/family/reason（2156 条被拒全在里面）
D:\Temp\ret-wall\returntype-classified.tsv  216 行 bucket/typeFromMessage/wroteArrow/header
```

复现：`node D:\Temp\ret-wall\scan.mjs --tree D:\Projects\Camel --jobs 8 --out <tsv>`（108 s，8 并发）。
这些都在树外；`returntype-classified.tsv` 里那 31 行是下一张卡的清单，**先别删**。

**这一页改了什么**：只这一页（`internal/reports/` 与它的索引行）。`src/`、plan、`test/cases`、`cml.cpp` 零改动。