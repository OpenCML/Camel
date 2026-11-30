# 读不到元素类型时，语言把栈上的数当成了它：静默的成功比报错更坏

读数在 `a7e128e2af`（旧尖，缺陷活着）与 `0285997cc4`（`lane/tensor-dtype-guard` 的尖，检查落下之后；
`-AsMerge` 那次的 `base=3f0e2bd2f4`）。二进制出处写在每节读数的旁边，都是 host `88zjwei` 上
`out/latest` 的产物，`[provenance]` 行里的 sha256 一并抄在下面：

```
旧尖探针：build-info a7e128e2af（未打检查）
检查枝：  [provenance] tip 0285997cc422d85b4eeb4d2e1a54bf87390196e6 | binary built 2026-12-01T05:05:54+08:00 | artefact camel mtime 2026-12-01T05:05:54+08:00 sha256 311edfbea38a | tier fast | jobs 16
```

这条是给决策者的**记账**，不是用例：**不钉期望**。理由在第 1 节，一句话是"那张脸读到什么数由栈决定，
钉哪个数都是把缺陷写成标准"。

## 1. 同一个洞的两张脸

### 1.1 报错那张（引用）

决策者交来的原文是：

```
the language has no tensor element of type 'unknown'
```

读到的栈字是 `0x3CAA5373` / `0x2DCB29D0`（`isOther=0`，flags `0x30000000`）。这组数**我没有在当尖上复现出来**
（第 1.2 节四次后端、六次重跑都没撞到），所以这半张脸按引用写在这里，不当成本页的读数。

### 1.2 静默那张（我在旧尖上自己读到的）

程序：一个声明成 `T[] => T` 的算子 `#op(':tangent/last_arr')`，它的 lowering 在旧尖上用 `ctx.result()`
交回一个"元素类型和秩都没写"的值，再让 `tensor:sum` 去读它：

```cml
import { get_env } from env
import { export_model } from onnx
import { sum } from tensor

#op(':tangent/last_arr')
func pick_of::<T>(dy: T[]) => T[] panic

func model(x: f32[?]) => f32 {
    return sum(pick_of(x))
}

func main() => string! sync {
    let x = [1.0, 2.0, 3.0] as f32[?]
    return match export_model<out: get_env('ONNX_OUT') ?? ''>(func (x: f32[?]) => f32 { model(x) }, x) {
        case error e => e
        case v => 'exported'
    }
}
```

旧尖 `a7e128e2af`（`ASSERT` 在 Release 里被编掉的那个二进制），`std::nvm` 六次连跑、同一个文件、同一个二进制：

```
run1  rc=0  stdout=[exported]  stderr 0 字节
run2  rc=0  stdout=[exported]  stderr 0 字节
run3  rc=0  stdout=[exported]  stderr 0 字节
run4  rc=0  stdout=[exported]  stderr 0 字节
run5  rc=0  stdout=[exported]  stderr 0 字节
run6  rc=0  stdout=[exported]  stderr 0 字节
```

`std::nvm` / `std::run` / `std::jit` / `std::prl` 各一次也都是 `rc=0 out=[exported]`、stderr 0 字节。

**没有任何诊断，退出码 0，程序说它导出成功了。**

### 1.3 同一棵树、同一个程序，检查在的时候

同一个 `a7e128e2af` 的树上把检查加进去（`lane/tensor-dtype-guard` 的三份改动），同一个程序，四个后端逐字相同：

```
error[RuntimeDiag::UnhandledError]: An error value reached the exit of 'main' without being handled: ExportUnsupported: 'tensor:sum' at node #4: the facts of a tensor state no element type, so there is no tensor element to name.
  --> /home/zjwei/tguard-3vw5ca/b.cml:9:12
   |
 9 |     return sum(pick_of(x))
   |            ^
```

这条同时说明第 1.2 节的 `exported` 不是"这个值本来就有类型"：同一条调用在同一个二进制里的另一个读法是
"没人给它写过元素类型"。两个读数的差别只在栈上那四个字节。

### 1.4 一条活着的用例，绿的原因就是栈上的数

`test/plans/feat/modules/onnx.plan.toml` 的 `export_tangent_last_arr`（`expect_exit = 0`、
`expect_stdout_contains = ["exported"]`，还带 `verify_script` 钉 `Slice` 的 `-1`、`3`、`0`、`-1`）走的是
同一个形状：`picked(w) = if last_of(w) > 0.0 then … `，`>` 的左边就是 `:tangent/last_arr` 交回的那个
facts 空的值，`gt_d` 的 lowering 去要它的元素类型。三个读数排在一起：

```
旧尖、未打检查（同一棵 host checkout 上的一次跑）：   [PASS] export_tangent_last_arr   124.74 ms
旧尖 + 检查：                                     ExportUnsupported: ':op/gt_d' at node #5: the facts of a tensor state no element type, so there is no tensor element to name. (name=RuntimeDiag::UnhandledError, code=0x04000051)  ⇒ rc=1，计划红
产出侧自己写 facts 的那笔落地之后（当尖 + 检查）：   [PASS] export_tangent_last_arr   170.91 ms
```

一句读法：这条用例在旧尖上是**绿**的，绿的原因不是它问到了类型，而是栈上那四个字节恰好是 double 的
`TypeCode`——而 `sum`/`>` 本来就要 double，所以这层谎话连输出都看不出来。

## 2. 静默那张为什么更坏（方法：怎么看出来）

### 2.1 机制

- `src/stdlib/tensor/ops/support.cpp` 的 `tensorOf` 把"元素类型在 facts 里"当前置条件，旧尖用
  `ASSERT(facts.dtype.has_value(), …)` 守它，下一行就 `*facts.dtype` 解引用。
- Release 构建定义了 `NDEBUG`，`ASSERT` 整句被编掉；于是"前置条件不成立"这个事实在 Release 里**不存在**，
  解引用读到的是一个空 `std::optional` 里的那片字节——**栈上恰好放着的那个数**。
- 那个数如果落在受支持的码上，`isSupportedTensorScalar` 判真、`type::Type::create` 造出一个**真的**类型，
  导出照常完成；如果不在，才落到 `noTensorElement(…)` 的 `… 'unknown'`（第 1.1 节那张脸）。
- 空 facts 从哪来：`applyOper` 里 `TensorFacts facts;` 先声明空，只有 `def->infer`（tensor 算子表）或换算路径
  才会填；`:tangent/*` 是 Camel 标准库的内建图算子，`src/stdlib/tensor/ops/catalog.cpp` 里 `:tangent` 命中 0 次，
  所以 `find(uri)` 为空、没有 `infer`、facts 保持空；lowering 用 `ctx.result()` 就地造值
  （`LowerContext::result()` → `Value::symbolic(name, result_.dtype, result_.shape)`），交回的就是两个 facts 全空的值。

### 2.2 怎么看出来（照做即可）

1. **同一程序、两棵树**：同一个 `.cml`，在"缺陷活着"的树和"检查在"的树上各跑一次。前者 `rc=0 exported`、
   后者具名拒绝 ⇒ 差别只能是那个没被检查的前提，不是程序。
2. **解剖导出模型**。`readOnnxModel`（`test/cases/modules/onnx/onnx_ops.mjs`）不读 `elem_type`，所以用 protobuf
   字段直接走：`ModelProto.field 7`（graph）→ `field 11`（input）/`field 12`（output）→ `ValueInfoProto.field 2`
   （type）→ `TypeProto.field 1`（tensor_type）→ `field 1`（`elem_type`，varint）。ONNX 的 `FLOAT = 1`、`DOUBLE = 11`。
   同一个程序、同一个二进制，读出来：

   ```
   出洞的程序：      input  'input' elem_type=1 (FLOAT)     output 'output' elem_type=11 (DOUBLE)
   正常对照（不碰 :tangent/last_arr 的 sum(x)）：  input  'input' elem_type=1 (FLOAT)     output 'output' elem_type=11 (DOUBLE)
   ```

   **两者逐字相同**——模型层面看不出谁是从栈上借来的类型。这一步是"静默"两个字的证据：连下游能看见的东西都没有。
3. **`strings` 查那条诊断在不在产物里**：新诊断的串 `the facts of a tensor state no element type` 在
   `out/latest/stdlib/tensor.cmo` 里 `count=1`（同一份产物里；`libs/libcamel.so` 是 0 次，因为抛点在 `tensor`
   模块、格式化在 `onnx` 模块，两处都是 `.cmo`）——"证据在产物里"不等于"必须在主库"。

## 3. 两棵树并排

| 读数 | 旧尖 `a7e128e2af`（未打检查） | 当尖（产出侧 facts 语句 `3f0e2bd2f4` + 检查 `0285997cc4`） |
|---|---|---|
| 第 1.2 节的最小程序 | `rc=0`、`exported`、stderr 空（六次连跑）；或 1.1 那张 `… 'unknown'` | `rc=0`、`exported`（四后端），**不再走到**具名错误 |
| `export_tangent_last_arr` | `[PASS]`（`124.74 ms`，靠栈上的数） | `[PASS]`（`170.91 ms`，facts 有了） |
| 五个计划、四后端（onnx/tensor/nn/tensor_int_division/autodiff） | 带检查时 `total: 519, pass: 518, fail: 1`（那一条红就是 1.4 的用例） | `total: 519, pass: 519, fail: 0` |
| `-AsMerge` 整层 | — | `total: 786, pass: 627, fail: 0, skip: 159`，`.lane` 记 `mode=merge base=3f0e2bd2f4… dirty=0` |

读法：检查落下之后，**当尖上已经没有一条合法路径走到它**（519/519、最小程序 `rc=0`）——它现在是网，
不是活路径；"触发"的读数只能在旧尖上拿（第 1.4 节那条红，以及第 1.3 节的具名错误）。

## 4. 判词

`ASSERT` 在 Release 里被编掉 ⇒ 检查等于不存在。**"读不到"必须落成一个名字，不许落成一个看起来合法的值。**

一句补记：这条活的代价不在报错文案上，而在**没人会知道**——同一个洞，栈字恰好落在受支持码上时，
程序退出码 0、stdout 说 `exported`、模型也看不出错。