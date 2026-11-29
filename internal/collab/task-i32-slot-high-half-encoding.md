# 卡：`i32` 结果写进槽时,高 32 位是"保留符号扩展"还是"清零"——两种编码都出现过,今天只有整字比较看得见

**发现者**：`lane-backend-speed`（修 nvm `==` 整字比较时顺带测出来），2026-11-28 07:5x。

## 事实（读数，不是推断）

同一份程序：`let a: i32 = -3; let z: i32 = 0;`
在 `__builtin__eq__` 的定义处打 gate（`ops.cpp:575`），`a` 与 `a + z` 两个 `i32` 落进 64 位槽后：

```
[CMP-GATE] eq type0=0 type1=0 lhs=0xfffffffffffffffd rhs=0x00000000fffffffd
```

- 两侧 `TypeCode` 都是 `Int32`（`type0/type1 = 0`），**值是同一个 `-3`**；
- 但**槽的高 32 位一个保留符号扩展、一个留零** ⇒ 同一份数值有两种编码。

## 这条编码差异今天在哪里可见

| 路径 | 读法 | 结果（修复后） |
|---|---|---|
| `==`（`comparePair` 的 `Int32`） | 已改为 `fromSlot<Int32>` 比那 32 位 | 一致 |
| `<` / `>` | 走 `norm.get<Int32>` 按 32 位读 | 一直一致 |
| 集合键（`Set<i32>` / `Map<i32,int>`）| `compareKeys` / `Table::equals` | **一致**：`[m, m + z] as Set<i32>` ⇒ `len = 1`；`[(m,1),(m+z,2)] as Map<i32,int>` ⇒ `len = 1`、`t[m] = 2`，三后端相同 |
| 任何"整字当值"的地方 | 读整 64 位 | **只有这里会被骗** |

⇒ **已经修好的那一处（整字比较）是唯一被证实的受害面**；集合键被实测排除了。

## 要问的是"规范",不是"再修一处"

`toSlot` 对小于槽宽的类型是"低字节保留、其余清零"（`rtdata/base.h:149-152`）；但 `i32` 结果从**更宽的路径**（算术、宽化再窄化）落回槽里时，会出现保留符号扩展的那种编码。两种都自洽，问题只在**有没有一条规范说"槽里小类型的无效位必须是什么"**：

1. 若有规范（比如"无效位一律清零"），那符号扩展那种编码就是**缺陷**，需要一处修（写槽时统一走 `toSlot`），并获得"三条整字读法都安全"的保证；
2. 若没有规范，则应**写进设计文档**："小类型在槽里的无效位不参与值，任何整字读法都是错的" —— 这样以后谁写整字比较都能查到。

## 边界

- 本卡**不是**紧急修复卡：比较已修、集合键已验、三后端已一致；
- **不许**为了"让编码统一"去改 `toSlot`/宽化路径而没有规范依据（那会动到每条算术路径）；
- 若决定改，必须给：`i32`/`bool` 的写槽读数（两种路径各一次）+ 三条整字读法（比较、集合键、哈希若存在）的三后端读数 + `feat/compile`/`feat/modules`/`feat/trans` 甲 0。

## 归一落地（2026-11-30，`lane/nullable-not-implicit`）

### 一、先纠一个前提：两种编码在现基上已经只剩一种

`4fc11f0d37`（2026-11-28，`lane-oper-shape-guard` 的第一笔）**是孤提交**：没有任何 ref 含它（`git branch -a --contains` 空），`git log --all -S'narrowSlotByType'` 零命中，`git apply --check` 三个文件全不适用 ⇒ "nvm/fvm 已在它里面归一"这个前提在现基上不成立。

真正把两种编码消掉的是 **`672fa435aa`**（已在 integration、在 `lane/nullable-not-implicit` 树上）：`src/kernel/core/rtdata/conv.cpp:65` 的 `makeSlotFromPrimitiveData` 里 `case TypeCode::Int32` 由 `static_cast<slot_t>(intData->data())` 改成 `toSlot<int32_t>(...)`，那句注释写的正是"否则同一个 `-3` 会有两种编码，一种来自常量、一种来自 `i32` 算术"。常量的写方归一后，之后任何"整字拷贝"都不再制造第二份真相。

读数（tip `3500ee9691`，探针 `CAMEL_PROBE_NARROW`，打完即撤、patch 存 `D:\Temp\t417-narrow-probe.patch` 1817 字节）：间接调用的参数写入点，两条路线**来值已经是同一种编码**，`narrowSlotByType` 一个字节都没改：

```
site=indirect.norm graph=take i=0 code=0 raw=0x00000000fffffffd narrowed=0x00000000fffffffd   // 变量路线 m
site=indirect.norm graph=take i=0 code=0 raw=0x00000000fffffffd narrowed=0x00000000fffffffd   // 算术路线 m + z
```

⇒ "jit 上仍有两种编码"这句话，在 `672fa435aa` 之后**需要一个新读数才成立**；`i32_compares_by_number` 这条用例今天三后端输出逐行相同（`fvm`/`nvm`/`jit` 全 `true true true / … / false false false false`）。

### 二、"参数写入没有声明类型"的完整地图（剩下的洞）

| 后端 | 写点 | 声明类型在手？ |
|---|---|---|
| nvm | `nodevm.cpp:122`（normArgs）、`:134`（withArgs） | 无 |
| nvm | `nodevm.cpp:147`（closure） | **有（`narrowSlotByType` 已用上）** |
| nvm | `nodevm.cpp:181`、`:187`（`bindDirectCallFrameSlots`）、`:258`（tail） | 无（布局只有 `calleePortSlots`） |
| nvm | `nodevm.cpp:1012`、`:1019`、`:1029`（`callGraph`） | 无 |
| fvm 解释器 | `gotovm.cpp:632`（一元快路）、`:634`、`:759`（入口 tail）、`:786/:816/:865/:890`（tail） | 无（只有 `dstSlots`） |
| fvm（jit 退出） | `fastvm.cpp:1403 → :406 populateDirectCallFrame`、`:1426 → :437 populateDirectCallFrameFromValues` | 无 |
| jit | `jit/runtime/trampoline.cpp:93`（JIT→JIT） | 无 |
| jit | `x64_backend.cpp:1448-1467`（原生直调，`params->args[].dstDisp`）、`:1489+`（自尾调用重写参数槽） | codegen 侧能从 `runtimeDataType()` 取，但**机器码里没有窄化** |

⇒ **"jit 腿"不是一处而是三处**：trampoline（JIT→JIT）、exit→fvm 直调（两个 `populateDirectCallFrame*`）、原生直调（x64 codegen）。判据"三后端十六进制相同"必须点名这三条，只验 trampoline 不算。

### 三、nvm 直调的类型缺口在 `ExecPlan`

`calleePortSlots` 只有槽号（`src/kernel/include/camel/runtime/exec_plan.h:249`，填在 `src/stdlib/std/exec/exec_plan.cpp:2311-2316`）。要按"一处算好"的写法，得加一条平行的 `calleePortTypes` —— 这两个文件不在本车道的写权里（写权只有 `rtdata/base.h`、`stdlib/std/fvm`、`stdlib/std/nvm`）。

## 状态

- 2026-11-28 07:5x：卡建立。**未派车道**（`lane/*` 未合 20 条，闸顶；且这是"规范问题"不是"吞吐阻塞"）。
- 待决策者的那句：**"槽里小类型的无效位，有没有规范"** —— 有规范就按第 1 条修，没有就按第 2 条写文档。
- 2026-11-30 05:5x：`lane/nullable-not-implicit` 落了归一的**笔 1**（`rtdata/base.h` 的 `narrowSlotByType` + fvm 三处 + nvm 一处，`3500ee9691`）。读数（`-Plan test/plans/feat/compile/equality,test/plans/feat/compile -Tier fast`，118 计划/1917 项）`total 1917, pass 1914, fail 3`，三个红名与 promotion-92 红表逐一相同（`stated_mean_axis_answered_by_the_engine.nvm`、`transpose_loop_escape.int_is_a_zero_tangent_space.nvm`、`transpose_loop_escape.two_values_of_two_kinds.nvm`；表里第四条 `probe.editview/editview.sec2_log` 在 `test/plans/probe/` 下，本层没选到），失败正文是 transpose 族的 `float[...]`/`float` 形状错，与 `i32` 编码无关。**本笔是规则落地，不是修一个还看得见的缺陷**（见上节读数）。
- 笔 2（jit 腿）待裁：三处写点、nvm 侧要扩写权到 `exec_plan.h`/`exec_plan.cpp`。