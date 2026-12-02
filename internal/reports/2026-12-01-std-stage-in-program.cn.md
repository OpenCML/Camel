# 程序里能不能像调用函数一样调用 `std::` 的各个阶段

一句话：**能编译、能求值的只有变换遍**（`std::macro`、`std::opt`、`std::defunctionalize`、`std::gir`、`std::jgir`，以及不含执行遍的串）；
**三个执行遍 `std::nvm` / `std::fvm` / `std::run` 在程序里一调用就把自己的进程打爆**（`MaxRecursionDepthExceeded`，栈满），
以 `std::run` 收尾的整串 `std::macro->std::opt->std::run` 因此是同一个死法，而 `std::macro->std::opt` 是好的。
十条形状**全部编过**：没有一条停在编译/检查阶段（唯一编不过是本文自己的两处写法，原文见 §2 末）。

## 0. provenance（读数属于哪棵树、哪台机器、哪个二进制）

| 项 | 值 |
| --- | --- |
| 树 sha（本机 `D:\Projects\Camel`，分支 `develop`） | `10c6195f4ff075aa99ef5ce6a8f82f4f08fa76a7`（`records: promotion 109 of the whole fast layer on cdc6e22ad50e`，2026-12-01 14:58:25 +0800） |
| 实际跑读数的二进制 | `D:\Projects\Camel-wt\jgir-accesses\out\latest\bin\camel.exe`，文件时刻 2026-12-01 15:34 |
| 该二进制的 `out/latest/build-info.json` | `revision=7b059ae1c01dc3c87435871a2d94e15887daffd1`、`dirty=False`、`built=12/01/2026 07:35:05`（记录里是 UTC，等于本机 15:35） |
| 该 revision 与 develop 尖端的关系 | 同一条线上、**比尖端多 37 笔**（`git merge-base 7b059ae1c0 HEAD` = `10c6195f4f`） |
| 该 revision 的 `src/` 与尖端不同的文件数 | **7**（`git diff --name-only 10c6195f4f 7b059ae1c0 -- src/`）：`src/compile/src/gir/builder.h`、`src/compile/src/gir/builder_control.cpp`、`src/kernel/core/error/diagnostics/messages/semantic.cpp`、`src/kernel/diagnostics/{examples,registry}.tsv`、`src/kernel/include/camel/core/error/diagnostics/messages/semantic.h`、`src/stdlib/random/operators.cpp` |
| 与本次问题直接相关的源文件 | `src/stdlib/std.cml`、`src/stdlib/std/exec/pass_call_operator.cpp`、`src/stdlib/std/exec/include/camel/execute/pass_call.h`、`src/stdlib/std/builtin/executors/std_pass_call.{h,cpp}`、`src/tools/camel-cli/main.cpp`、`src/stdlib/std/builtin/executors/builtin.cpp` —— `git diff --stat 10c6195f4f 7b059ae1c0 -- <这些>` **为空**（逐字节相同） |
| 机器 | `KOGLER-WORKSTAT`，Windows 10.0.26340，28 个逻辑核 |

**没有做构建，也没有在本机建。** 本机 `out/latest` 的 `camel.exe` 建于 2026-11-27 17:10（比尖端旧四天），不能用；
`internal/tools/camel-remote.ps1` 的参数里**没有"在宿主上跑任意程序"这一条**（只有 `-Plan`/`-Changed`/`-AsMerge`/`-Check`/`-FetchFile`，
都要求目标是树里的计划或检查器），而探针被要求放在 `D:\Temp\stage-call-probe\`、不进仓库，
所以这一页的读数是**另一条车道已经建好的产物**（上面那行二进制），不是这次新编的。
"今天的编译器怎么回答"只对上面那个 revision 成立；它与尖端在**本次问题所碰的源文件上逐字节相同**（见上表末行）。

## 1. 探针（全在 `D:\Temp\stage-call-probe\`，不进仓库）

模块 `m.cml`（被 `import` 的那个带 `main` 的模块）：

```
func twice(x: int) => int {
    return x + x
}

export func main() sync {
    let a = twice(21)
    println(a)
}
```

每个形状一个独立程序，正文只有那一行不同：

```
import std
import m

func main() sync {
    let g = m::main-><形状>
    let r = match g {
        case error e => -1
        case h => h()
    }
    if r < 0 then {
        println("PROBE-ERROR-BRANCH")
    }
}
```

`<形状>` 依次是 `std::macro`、`std::opt`、`std::defunctionalize`、`std::gir`、`std::nvm`、`std::fvm`、`std::run`、
`std::macro->std::opt->std::run`、`std::jgir`、`std::macro->std::opt`。

命令（每条都在 `D:\Temp\stage-call-probe` 下，环境对所有条相同）：

```powershell
$ch='D:\Projects\Camel-wt\jgir-accesses\out\latest'
$env:CAMEL_HOME=$ch; $env:PATH="$ch\bin;$env:PATH"; $env:CAMEL_PACKAGES='D:\Temp\stage-call-probe'
& "$ch\bin\camel.exe" s01_macro.cml          # 其余各条只换文件名
```

`CAMEL_PACKAGES` 是必需的：`import m` 只在二进制旁、`CAMEL_HOME` 与 `stdlib` 下找，不找**导入方所在的目录**，
缺它时第一条诊断就是 `SemanticDiag::ModuleNotFound`（原文见 §5 末）。

## 2. 每条的三个读数

`-` 表示该条没有输出（进程没走到打印）。

| 程序 | 命令原文（相对上面那三行环境） | a. 编不编得过 | b. 跑起来的 stdout | c. `m::main-><形状>` 的类型 |
| --- | --- | --- | --- | --- |
| s01 | `camel.exe s01_macro.cml` | 过 | `42\n`，3 B，sha256-16 `084c799cd551dd1d` | `(() => int uses var console)!` |
| s02 | `camel.exe s02_opt.cml` | 过 | `42\n`，3 B，sha256-16 `084c799cd551dd1d` | 同上 |
| s03 | `camel.exe s03_defunctionalize.cml` | 过 | `DEFUNCTIONALIZE types=0 values=0 calls=0 refused=1` + `DEFUNCTIONALIZE refused='() => int uses var console' reason='a value is not a plain reference to a function'` + `42\n`，163 B，sha256-16 `1fe03baa09c6b127`；stderr 一条 `warning[RuntimeDiag::DefunctionalizationIncomplete]` | 同上 |
| s04 | `camel.exe s04_gir.cml` | 过 | 整个程序的 GIR DOT（4 个 cluster：`main`、`m::main`、`m::twice`）+ `42\n`，5297 B，sha256-16 `a3b7c28eda9d16ad` | 同上 |
| s05 | `camel.exe s05_nvm.cml` | 过（编译过） | **跑不起来**：exit 1，stdout 0 B，诊断见 §3 | 同上 |
| s06 | `camel.exe s06_fvm.cml` | 过（编译过） | **跑不起来**：exit 1，stdout 0 B，诊断见 §3（与 s05 只差第 8 行的遍名） | 同上 |
| s07 | `camel.exe s07_run.cml` | 过（编译过） | **跑不起来**：exit 1，stdout 0 B，诊断见 §3 | 同上 |
| s08 | `camel.exe s08_chain.cml` | 过（编译过） | **跑不起来**：exit 1，stdout 0 B，诊断见 §3（这一条没有位置行） | 同上 |
| s09 | `camel.exe s09_jgir.cml` | 过 | 整个程序的 jgir（`"version": 3`，4 张图：`__root__`、`main`、`m::main`、`m::twice`）+ `42\n`，19326 B，sha256-16 `9597dc0c1086f475` | 同上 |
| s10 | `camel.exe s10_chain_noRun.cml` | 过 | `42\n`，3 B，sha256-16 `084c799cd551dd1d` | 同上 |

两条形状上的事实，各自单列（它们不是"遍坏了"，是"写法不对"）：

1. **`g()` 直接调用不编过**。返回值是**可失败的** `T!`，直接当函数调会被拒 —— 十条形状的诊断逐字相同，只有位置不同：

   ```
   error[SemanticDiag::CalledFallibleValue]: This value has type '(() => int uses var console)!' and it is fallible: calling it as a function leaves the error it may hold nowhere to be read.
     --> s02_opt.cml:7:5
      |
    7 |     g()
      |     ^^^
   help: A 'T!' is a value that reports a failure instead of giving a result, so a call of it has nothing to run: take it apart first ('!!', '->' or 'match'), return it from a function that declares a 'T!', or drop it on purpose with 'let _ = ...', and then call the function it gives.
   ```

   本文各条用的是 `match`（`case error e => -1` / `case h => h()`）；`!!` **不能**写成后缀（`(f->std::opt)!!` 被读成前缀双重否定，
   报 `SyntaxDiag::UnexpectedToken: Unexpected 'let'; expected an expression.`）。
2. **类型读法**：把值绑到要求 `int` 的地方，诊断逐字给出类型（十条形状同样是同一个类型）：

   ```
   error[SemanticDiag::DeclaredTypeMismatch]: This value has type '(() => int uses var console)!', which is not the declared type 'int'.
     --> t02_opt.cml:7:5
   ```

   `() => int uses var console` 就是 `m::main` 自己的类型（`sync` 函数的值取体内最后一个表达式，这里是 `println`，返回 `int`），
   所以每个阶段都是 **`F => F!`**：进去什么函数值，出来同一个函数值的可失败形式。类型不因阶段而变，**包括以 `std::run` 收尾的那条串**。

## 3. 执行遍的诊断原文（s05 / s06 / s07 / s08）

`std::nvm`、`std::fvm`、`std::run` 三条的 stderr 逐字相同（只差 `camel.exe` 参数名与第 8 行里那个遍名）：

```
error[RuntimeDiag::MaxRecursionDepthExceeded]: Maximum recursion depth (0 open calls: the native stack of the thread, 32768 KiB, is full) exceeded when evaluating graph '__root__'.
   --> s05_nvm.cml:7:1
    |
  7 | func main() sync {
    | ^^^^^^^^^^^^^^^^^^
  8 |     let g = m::main->std::nvm
    |     ^^^^^^^^^^^^^^^^^^^^^^^^^
    ...
 16 | }
    | ^
help: Check for infinite recursion. A call in tail position takes no frame, so write a deep recursion as a tail call; or raise the limit with --max-recursion-depth <n>.
```

整串那条（`std::macro->std::opt->std::run`）没有位置行：

```
error[RuntimeDiag::MaxRecursionDepthExceeded]: Maximum recursion depth (0 open calls: the native stack of the thread, 32768 KiB, is full) exceeded when evaluating graph '__root__'.
help: Check for infinite recursion. A call in tail position takes no frame, so write a deep recursion as a tail call; or raise the limit with --max-recursion-depth <n>.
```

**定位到哪一步**：换一种写法 —— 值绑住、`match` 里**永不调用**它（`case h => 0`）—— 三条照样在 exit 1 上死，诊断一字不差
（`nc_nvm` / `nc_fvm` / `nc_run`，各 0 B stdout）。所以坏的不是"再调用一次"，是**应用这一遍本身**：
执行遍拿到的是"这个函数值所属的整个程序"，它把正在跑的那个程序再跑一遍，于是对自己的调用无限递归。

## 4. 命令行 vs 程序内：比对方式与结果

比对方式：**两边各自把 stdout 全量落盘，比字节**（`Get-FileHash -Algorithm SHA256`；字节数也一起记）。
命令行一侧的参照流水线是题面点的那条：

```powershell
& "$ch\bin\camel.exe" m.cml std::macro std::opt std::run
```

它输出 3 B（`42\n`），sha256-16 `084c799cd551dd1d`。

| 程序 | 与参照流水线逐字节 | 差在哪（读到的原文） |
| --- | --- | --- |
| s01 `std::macro` | **相同** | — |
| s02 `std::opt` | **相同** | — |
| s10 `std::macro->std::opt` | **相同** | — |
| s03 `std::defunctionalize` | 不同（163 B vs 3 B） | 程序内多出两行 `DEFUNCTIONALIZE …`，且 `refused=1`；命令行跑 `camel m.cml std::defunctionalize std::run` 是 `DEFUNCTIONALIZE types=0 values=0 calls=0 refused=0` + `42`（54 B，sha256-16 `f49a810eccc3d1a5`）、无 warning。即：**同一个遍、同一个模块的图，流水线里它不肯拒绝任何东西，程序内它拒绝这个 `() => int` 家族** |
| s04 `std::gir` | 不同（5297 B vs 3 B） | 程序内多出整份 GIR DOT（遍自己的输出，落在 stdout，与流水线同一条流），末尾仍是 `42` |
| s09 `std::jgir` | 不同（19326 B vs 3 B） | 程序内多出整份 jgir 文档（`"version": 3`），末尾仍是 `42` |
| s05 / s06 / s07 | 不同（0 B） | 没跑到打印就死了（§3） |
| s08 整串 | 不同（0 B） | 同上 |

`std::opt` 那一条不只是"输出一样"，**图也一样**：程序内出去以后导出的 `m::main` 图与命令行 `std::opt` 之后的同一张图，
节点数、节点种类、算子、边都相同（3 节点：`42` → `:io/println` → `GATE`；3 边；`m::twice` 两侧都折成 `x * 2`）——
逐项读数见 §5 末。

## 5. W8 的 `jgir canonical` 口径：**没有现成工具**

先按题面的搜法找过，结论是**仓库里没有能判同构的现成脚本**：

- `git grep -n 'canonical' -- internal/tools benchmarks` → 只有 `benchmarks/e14dyn/*`、`benchmarks/pipeline/classify.py`、`corpus.py`
  里关于"规范顺序"的注释与 effect trace 分类，**没有一处读 jgir、没有一处比两张图**；
- `git grep -ln 'jgir' -- internal scripts` → 命中全在 `internal/*.md`（backlog、collab、reports）与 `internal/collab/skills/`，无脚本。

所以**不做同构判定**，只交两次导出的原值：

| 导出 | 命令原文 | 字节 | 行 | sha256-16 | 文档形态 |
| --- | --- | --- | --- | --- | --- |
| 程序内 | `camel.exe j04_prog.cml`（driver 里 `m::main->std::opt` 之后 `h->std::jgir<canonical: true>`） | 32690（stdout 全量 32695，末尾是程序自己的两行 `42`） | 1401 | `e1dae60e5d459f31` | `"version": 3`，**无 `"canonical"` 键**，带 `name`/`srcfile` 位置 |
| 命令行 | `camel.exe m.cml std::opt std::jgir canonical=true std::nop` | 3646 | 198 | `4d06b3f188c78ec7` | `"version": 2`，`"canonical": true`，`types` 表、无名字 |

两份文档**形态不同**（3 vs 2、有没有 `canonical` 键），逐字节必然不同，也就不构成"同构/不同构"的读数。
两份的长度差还来自一件结构上的事实：程序内那份**必然包含 driver 自己的图**（`__root__`、`main`，以及那个 `std:opt` 调用节点）。

**为什么程序内拿不到 canonical 形态 —— 这是 A/B 量出来的，不是推的。** 取 s09 的正文，只把 `m::main->std::jgir` 换成
`m::main->std::jgir<canonical: true>`（文件行数、注释一字不动，`s09_jgir.cml` / `s09c_jgir_param.cml`）：

- 两份 stdout **不同**（19326 B / 19373 B，sha256-16 `9597dc0c1086f475` / `b08271d709728ead`），`Compare-Object -SyncWindow 0` 报 **88 行不同**（各 44 行）；
- 差异落在参数值本身上：默认那份的 `canonical` 值是 `"label": "false"`、来源 `stdlib\std.cml:70`；
  带参数那份是 `"label": "true"`、来源就是**调用点** ⇒ **调用点写的 `with` 参数确实进去了**；
- 但两份都是 `"version": 3`、都没有 `"canonical"` 键 ⇒ **参数进去了，遍仍按显示形态打印**。
  命令行 `std::jgir canonical=true` 给的是 `"version": 2` + `"canonical": true`（§5 上表）。

⇒ 程序内**拿不到** W8 要求的那份 canonical 文档。这一条是"未测到同构结论"的直接原因，不是我没比。

**能给的最接近的读数（显示形态，两侧都能出）**：
程序内 `camel.exe j06_prog_display.cml`（`m::main->std::opt` 之后 `h->std::jgir`，31993 B，sha256-16 `b4e2e2d8e29ae781`）
对 命令行 `camel.exe m.cml std::opt std::jgir std::nop`（6176 B，sha256-16 `18446426c2dff945`）。按图名取同一张图比较：

| 图 | 程序内（`m::main` / `m::twice`） | 命令行（`main` / `twice`） |
| --- | --- | --- |
| `main` | 3 节点 `[DATA=1,GATE=1,OPER=1]`、算子 `:io/println`、3 边 `[normal=2,sync=1]`、`sig=() => int uses var console` | 逐项相同 |
| `twice` | 3 节点 `[DATA=1,OPER=1,PORT=1]`、算子 `:op/mul_l`、2 边 `[normal=2]`、`sig=(x: int) => int pure` | 逐项相同 |

这是**逐项相同**，不是"同构"判定：没有工具能替它下这句话，这里只给六个字段的原值。

## 6. 未测到 / 限制（照实写）

- **`std::macro` 有没有真的展开宏**：`m.cml` 里没有 `grad`/`with_grad`/`vjp` 这类宏算子，程序内那条只测到"调用能跑、跑出来的字节与流水线相同"，
  **没测到展开结果**（未测到）。
- **`std::opt` 在程序内是否与流水线同样完整**：只按"同一张 `m::main`/`m::twice` 图的六个字段相同"读，**没有**比 canonical 文档（§5）。
- **`std::nvm`/`std::fvm`/`std::run` 有没有"能跑"的写法**：没找到；值绑住不调用也是同一个栈溢出，**未测到**任何可用形状。
- 读数属于 §0 那个二进制（比 develop 尖端多 37 笔、相关源文件逐字节相同）；**尖端本身没有新编**，见 §0 末段。

## 7. 给 N3 的一句

**部分能。** 程序内可以直接用 `std::opt`（以及 `std::macro`、`std::defunctionalize`、`std::gir`、`std::jgir`，及不含执行遍的串）：
编译过、真跑、`m::main` 的图与命令行 `std::opt` 之后的同一张图逐项相同。
**不能用的是 `std::nvm`、`std::fvm`、`std::run` 这三条**（以及任何以 `std::run` 收尾的整串 `macro->opt->run`）：一调用就
`MaxRecursionDepthExceeded`、stdout 全空。另外两条限制：返回值是可失败值，必须先 `match`/`!!`（后缀写法不成立）再调用；
调用点写的 `with` 参数进去了，但 `std::jgir` 在程序内**仍出显示形态**，W8 的 canonical 口径在程序内拿不到。