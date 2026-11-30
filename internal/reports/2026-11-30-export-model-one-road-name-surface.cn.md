# `export_model` 的删除面：四类清点与逐类可行性

> 状态：取证页。**本轮不删代码、不动 goldens、不打 `known_fail`**；本轮唯一改动就是本页（与它带来的索引行）。

> 读数的基：`origin/integration@40e92c4e0f`（换底时的尖端；该 ref 每十几分钟被推一次，写本页时已到 `c3a7165bd6`）。
> 读数树：`lane/export-model-one-road` 的 10 笔原样换底到该基上（`5df79b2090`），`range-diff` 10/10 为 `=`，无 `<`、无 `!`；
> 构建 `binary built 2026-11-30T11:43:19+08:00`，`-Jobs 8`，快层 = `smoke` 的 fast 层 + `feat` 全层。

## 1. 换底后的快层读数

```
[SUMMARY] total: 5067, pass: 4939, fail: 107, skip: 20, known failures: 1
[TREE] clean: the run left nothing under the checkout (git status --porcelain -u normal: 0 before, 0 after)
RUN_EXIT=1
```

107 条红里 **105 条是同一个原因**：

```
(as_always_fails)/test/cases/modules/onnx/refusals/as_always_fails.cml:17:5: [Error]:
Reference 'export_model' is declared as imported but is not exported by its module.
```

> 这份读数取自换底前的旧尖（`5df79b2090`，即该枝原先的 10 笔原样重排）。该枝此后又换了底，支上的读数已由新的尖取代，
> 本页只把这份旧尖读数留作对照：它要说明的是「库侧删了、调用侧没跟上」这一次的形状，不是这条枝的现状。

—— 尖上删掉了函数形式的算子注册，用例仍 `import { export_model } from onnx`；这是**迁移没跟上**，不是新缺陷。
逐计划红数：`modules.onnx` 67、`opt.screens` 25、`modules.onnx_loop_collect` 7、`compile.diag_json` 2、`opt.inline` 2、
`transforms` 2、`feat.modules.onnx_c7_in_program` 1、`trans.macro` 1。

另 2 条与删除无关，改前即红：`transpose_loop_escape.int_is_a_zero_tangent_space.nvm` 与
`transpose_loop_escape.two_values_of_two_kinds.nvm`（`transpose`/`split` 的拒绝）。

## 2. 四类清点（`git grep -n 'export_model'`，基 `40e92c4e0f`）

全树 **1121 行 / 317 文件**，其中**遍名 `onnx::export_model` 占 428 行**。

| 类 | 行 | 文件 | 其中函数调用形 | 其中遍名 |
|---|---:|---:|---:|---:|
| ① `src/stdlib`（库声明与内核） | 99 | 15 | 10 | 40 |
| ② `src/**` 其余（框架注释） | 7 | 7 | 1 | 3 |
| ③a `test/cases` | 292 | 113 | 132 | 45 |
| ③b `test/plans` | 219 | 15 | 2 | 178 |
| ③c `test/tools` + `test/plan-selection.json` | 5 | 5 | 1 | 3 |
| ③d `benchmarks`（程序） | 94 | 40 | 41 | 0 |
| ③e `examples`（程序） | 5 | 3 | 1 | 0 |
| ④a `docs` | 125 | 31 | 12 | 79 |
| ④b `internal` | 269 | 83 | 57 | 78 |
| ④c `scripts` | 4 | 4 | 1 | 1 |
| ④d `CHANGELOG.md` | 2 | 1 | 0 | 1 |
| **合计** | **1121** | **317** | | **428** |

③ 组（测试与程序）合计 615 行 / 176 文件；④ 组合计 400 行 / 119 文件。
`internal` 那一行再拆：`reports` 89 行/45 文件、`backlog.md` 60/1、`collab` 41/12、`reviews` 28/8、`archive` 18/7、
`plans` 17/3、**`exemplars` 15/6（是程序，不是页）**、`ROADMAP.md` 1/1。

### 代表行（原文）

① 库声明与遍名常量：

```
src/stdlib/onnx.cml:48:#op('onnx:export_model')
src/stdlib/onnx.cml:50:export func export_model::<F, E>(fn: F, example: E) => void! when is_function::<F>()
src/stdlib/onnx/passes/export.cpp:55:constexpr const char *kPassName   = "onnx::export_model";
```

② 框架里全是注释，没有一处真调用：

```
src/parse/src/pass_declarations.cpp:148:            // an operator that wants a function (`export_model(f, example)`), and is not a pass.
src/kernel/execute/pass_declarations.h:27:    /// The name inside its module: `opt::inline`, `export_model`.
```

③a 用例：调用形状 132 处、`import` 91 条：

```
test/cases/modules/onnx/export_dynamic.cml:22:    return match export_model<out: get_env('ONNX_OUT') ?? '', dynamic_axes: [0]>(func (t: f32[...]) => f32[...] {
test/cases/modules/onnx/cc/save_matches_export.cml:11:import { export_model, model, save } from onnx
```

③b 计划：178 行是遍名，72 行在 `args` 里、53 行在 `desc` 里：

```
test/plans/feat/compile/collections.plan.toml:748:args = ["${case}", 'onnx::export_model out="${test_tmp}/m.onnx"', ...]
```

③d 程序：迁移的写法是「两个调用」，不是改名（池树里进行中的迁移原文）：

```
-import { export_model } from onnx
+import { model, save } from onnx
-    let r = export_model<out: path>(forward, x)
+    let r = model(forward, x)->save<out: path>
```

④a 文档：遍参数表与「一个遍只有一个名字，没有短别名」：

```
docs/cli.cn.md:183:| `onnx::export_model` | `out: string = ""`（模型文件；见下），`trace: bool = false` …
docs/cli.cn.md:191:…一个遍只有一个名字，没有短别名：名字就是它那条声明写的名字，解析按写下的名字来。…
```

④b 历史页：撤销补丁里引用的旧用例文本（历史记录，不是现行文档）：

```
internal/archive/artifacts/2026-11-15-stale-citation/stale-citation-fixed.patch:326:-desc = "A refused export must not read as a successful one. `export_model` answers `v…
```

## 3. 逐类可行性

**① `src/stdlib`：函数符号删得掉，遍名删不掉（除非改名）。**
尖上已经删掉 `(fn, example)` 那个重载与它的 `#op`、内核注册（`module.cpp` 的 `kExportOperator` 已不在），
剩下的 34 行是**遍名**与它的注释；等价入口有两条：命令行上的遍 `… onnx::export_model out=m.onnx`，
程序里的 `model(f, example)->save<out: …>`。所以「函数形式」的删除**不需要留别名**；
**遍名**要不要跟着改是另一个决定——改名 = 全树 428 行文本（79 行 `docs`、178 行计划、78 行历史页），不改名 = 函数名与遍名继续同名，
用户仍会在命令行与帮助里看到 `export_model`。

**② `src/**` 其余：重命名即可。** 7 行全在注释里（`src/parse`、`src/kernel` 的四处头/源），0 处真调用，改词不改行为。

**③ 测试与程序：删不掉，只能逐文件迁移。** 132 处调用 + 91 条 `import` 分布在 113 个用例文件；
新入口是**两个调用**（`model(...)->save<out: …>`），且 `model` 返回 `Model<F>` 值 ⇒ **没有改名捷径**，
`export_model<out: x>(fn, ex)` 这一行要变成 `model(fn, ex)->save<out: x>`（返回值、`match` 的臂、`with` 参数一起改）。
计划 219 行里 178 行是遍名（遍名不动则原样），其余是 `args`/`desc` 文本。`benchmarks` 40 文件、`examples` 3 文件同属这一族。

**④ 文档与生成页：现行文档要改，历史页不动。** `docs` 125 行（79 行遍名）随决定改；`scripts` 4 行是注释；
`CHANGELOG` 2 行是已发布的记录；
`internal` 里 **15 行 / 6 文件是程序**（`internal/exemplars/**/program.cml`，跟用例同一迁移），
**其余 254 行 / 77 文件是报告、账页、评审、归档与计划页**——它们是按日期记下的读数，**删不掉也不该删**，这次只能新增本页。

## 4. 两条副产品

- **枝自己的提交有一处句子痕迹**：`src/stdlib/onnx/passes/export.h:12` 的注释带工作表号（`D-1129-071`），
  `node scripts/check-process-traces.mjs --root <树> --range <基>..HEAD` 因此 rc=1（1 条，7 文件/100 注释行），
  即这 10 笔今天**推不出去**。收尾要改这一行：把「谁派的、哪一天」留在提交信息里。
- **迁移的另一半不在枝上**：池树 `export-model-one-road` 里有一份未提交的迁移（120 文件：`test` 89、`benchmarks` 25、
  `internal` 4、`examples` 1、`src` 1），这份改动让快层的 105 条红有解；它不在 `lane/export-model-one-road` 的提交里，
  所以「尖上现在是什么」与「迁移之后是什么」要分开读。

## 5. 结论

路 B 的删除面 1121 行里，**没有等价入口、只能不动的**是 `internal` 那 254 行历史页；
**真正的工作量**是 132 处调用 + 91 条 `import` 的逐文件迁移（无改名捷径）；
**函数符号本身**已经删干净（尖上只剩一条阶段形声明），
**遍名 428 行**是一个独立决定：改名则全树文本改，不改名则这个旧名字继续出现在命令行与 `docs` 里。