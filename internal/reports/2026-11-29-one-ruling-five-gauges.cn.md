# 一条裁定，五把量具：`main` 的返回值开始被写出来之后，读整份 stdout 的那一类全歪了

**类型**：只读普查（`src/`、`test/`、计划零改动；本页不含修复）。**对象**：§9.8 裁定落地（`402be4b390`）
之后，测试代码里把**整份 stdout 当一个值读**的那一类量具。**读数时刻**：2026-11-29 晚（Asia/Shanghai），
树尖 `ec35f41d8e`（`origin/integration`）。**页里没有一条"已修好"的读数**：修复已派、未跑过计划。

## 0 一句话（三句判词）

① **它坏的不是一个测试，是一类量具**——凡是"现写一段 `.cml`、再把它的整份 stdout 当作那个值来比"的
助手，从这一笔起读到的都比它以为的多一行。
② **红得毫无规律不是巧合**：受害者正好是**生成程序的那一类**（在 `.mjs`／`.py` 里现写源文本、再读输出），
而 `test/cases` 里被迁移过的 `.cml` 文件一个都不红——迁移改的是**文件**，没管**测试代码里现写的程序**。
③ **最坏的一处不是那三处红，而是不红的那一处**：`test/tools/have-cuda-device.mjs` 的探针**永远 exit 1**，
于是 4 个计划里的 **12 条** `skip_unless` 在有卡的机器上也永远 skip——**那个面根本没有读数，而 skip 的
理由还写错了**（它说"没有卡"，实际是"探针读错了行"）。

## ① 裁定与实现

- **裁定**：`docs/design-principles.cn.md:710`（§9.8，负责人 2026-11-26 裁定）。
- **落地提交**：`402be4b390`（2026-11-28 08:03，"main: a declared return type is the ask to write the
  value, whatever the type"）。
- **实现**：`src/kernel/execute/entry_args.cpp:598-609` 的注释写着这条裁定的意思——"the value of `main`
  is the value of an ordinary function, not a result of the program: a declared return type is the
  declaration asking for it to be written out … an `int` is written as the number it is … and gives no
  exit code (only `process::exit(code)` does)"；`:624-635` 是它做的事：`main` 的值**不是 `void`** 时，
  往 stdout **再写一行**（`printSlot` + `'\n'`，"not held back as a status"）。
- **一句话后果**：`func main() => int { … return 0 }` 这样的程序，**stdout 末尾多一行 `0`**，退出码仍是 0。
  量具读整份 stdout，就正好多读到这一行。

## ② 迁移改的是文件，不是测试代码里现写的程序

本页自量（命令照抄可直接复现）：

```
git grep -o -E 'func main[^;]*=>' 402be4b390^ -- test/cases   # 3989 处
git grep -o -E 'func main[^;]*=>' 402be4b390  -- test/cases   # 3988 处（这一笔自己还没迁）
git grep -o -E 'func main[^;]*=>' ec35f41d8e  -- test/cases   #  318 处
```

⇒ 迁移**确实落地了**（3988 → 318），但**不在 `402be4b390` 这一笔里**——与该笔提交信息"3891 个 `main`
返回 `int` 的程序迁移到另一提交"一致。

**没迁到的地方是测试代码**（非 `.cml`）：

```
git grep -o -E 'func main[^;)]*\)[[:space:]]*=>' ec35f41d8e -- test ':(exclude)*.cml'
   test/cases 70  +  test/tools 14  =  84 处
```

另一条车道按它自己的口径记 **83 处 / 42 文件**（`test/cases` 69、`test/tools` 14）。**两个数都对**，
差的 1 处在 pattern：是否把 `export func main` 与注释里的样本算进去。**本页用 84，并记下两种口径**——
这正是"一个口径一个数"的常规差，不是谁错。

**为什么会有这些残留**：这些用例不读仓库里的 `.cml`，而是**在测试代码里现写程序文本**（`.mjs` 的
字符串、`.py` 的三引号、有的还用模板拼），迁移只改文件、字符串里的源不动。

## ③ 扫描口径：38 处里 5 处受影响

"整份 stdout 当值读"的判据全树 **38 处**（`lane/gauge-entry-value` 的普查口径）；**受影响 5 处**、
不受影响 **33 处**。不受影响的五类理由：

1. `main` 已迁移（不声明返回类型）⇒ 不多那一行；
2. 只取首行或某个索引，不比整份；
3. 先按行过滤再比（空行、日志行被滤掉）；
4. 翻译遍没跑（不执行程序，只比文本）；
5. 比的不是 camel 的输出（比的是文件、其它进程、或自家打印）。

## ④ 五处逐条（`file:line` 均为本页在 `ec35f41d8e` 上核到的行）

| # | 位置 | 它怎么读 | 后果 |
|---|---|---|---|
| 1 | `test/cases/compile/type_identity/identity.mjs:142` | `result.out.trim() === 'true'` | 红：`type_identity.corpus` |
| 2 | `test/tools/collfuzz/collfuzz.py:744`（PRELUDE 常量 `:248` 里现写 `func main() => int`） | `got != expected`，整份比 | 红：`collfuzz.quick`（**128 格一起红**） |
| 3 | `test/cases/linear/byref/var_pipelines.py:296-297`（模板 `:237`、`:268`） | `got = [非空行]`，再 `got != expected` | 红：`var_pipelines` |
| 4 | **`test/tools/have-cuda-device.mjs:46` + 探针 `:28`** | 探针 `func main() => int sync { println(available()); return 0 }`；判据 `(proc.stdout \|\| '').trim() !== 'true'` | **不红，但最坏**：新语义下 stdout 是 `"true\n0"` ⇒ 恒 exit 1 ⇒ "not available" ⇒ **12 条 `skip_unless` 永远 skip**（`feat/modules/tiles.plan.toml` 6、`feat/showcase_i2.plan.toml` 1、`gpu/reading.plan.toml` 1、`gpu/tiles.plan.toml` 4） |
| 5 | `test/tools/learnability/run.mjs:332` | `normalize(compiled.stdout) !== expected` | 潜伏（该工具不在任何计划里） |

第 4 处为什么"不红"：量具自己把"读不到 true"解释成"没有设备"，**exit 1 是它表达 'no' 的方式**，
于是失败被当成了否定回答——**它没有任何读数会变红**，只有把 skip 数拉长。

## ⑤ 计划层已经量清：没有遗留

`verify_script` 里"整份比较"**53 处**，其中只有 **10 处**挂在"`main` 仍声明返回类型"的用例上，
全在 `consistency/entry`、`faults`——**正是那一笔自己改过期望、或走错误路径不写值的那几条**。
⇒ 计划层**没有未处理的遗留**；剩下的全在**测试代码**里（④ 的五处）。

## ⑥ 判词

1. **坏的不是一个测试，是一类量具**：裁定的语义变了（值被写出来、不再变退出码），读"整份输出"的
   量具就都多了同一行；它红得分散，是因为量具分散。
2. **红得毫无规律是"生成程序的那一类"的签名**：迁移只动仓库里的 `.cml`，不动字符串里的源。
3. **最坏的是不红的那一处**：`have-cuda-device` 那个面**根本没有读数**，而且它的 skip 理由
   （"没有卡"）是错的——**一条永远 skip 的用例比一条红更贵**：红会有人看，skip 不会。

## ⑦ 修复状态：已派，未验证

- **4 处已派** `lane/gauge-entry-value`：只改**探针程序的返回类型声明**（`func main() => int` 去掉
  `=> int`），**不改期望、不改比较逻辑、不加 `known_fail`**。
- **`learnability/run.mjs:332` 未动**（不在任何计划里，动它没有门）。
- `trans.cpp` 的 `program_emitter.cpp:526-533` 是同一题目的**源码侧**（打印器给 `main` 补返回类型），
  按 §9.8 另有一张卡在改——**两处不要合成一笔**。
- **本页没有任何"已修好"的读数**：修复分支尚未跑过计划，`lane/gauge-entry-value` 的结果要等它自己的
  交回；在那之前，⑤ 的"没有遗留"只针对**计划层**，不覆盖 ④ 的五处。

## ⑧ 本页没做的事

- 没跑修复分支的任何计划（故无 `[provenance]`／`[TREE]` 可报）。
- 没在无卡／有卡机器上实测 `have-cuda-device`（本机无 CUDA 构建）：第 4 处的判定来自**源码行 + 实现
  注释**（`entry_args.cpp:624-635` 的"再写一行"），不是一次探针运行。
- **补测：机制那一半已经实测**（同一棵树 `edfffbe018`，run `20261129_164522_53824_7as7`，遍 `std::nvm`，
  两个临时探针跑完即删）：`func main() => int sync { println(true); return 0 }` 的 **stdout 是两行，
  `true` 换行 `0`**；把同一程序的 `=> int` 去掉（`func main() sync { println(true) }`），**stdout 只有一行
  `true`**。⇒ "读整份 stdout 就是会多一行"在这里是**实测**；**`available()` 那一半仍然没有实测**（无有卡
  机器，见上一条），所以第 4 处"12 条 `skip_unless` 永远 skip"仍是**由这两件合成**的结论：多一行（实测）
  + 判据只认 `'true'`（源码行）。
- 没改任何用例、计划、`src/`；没加 `known_fail`。