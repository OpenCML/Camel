# 三个各自都会答话的读数：一台 8 卡机器怎么读成「没有 GPU」

**类型**：只读诊断（**不改 `src/`、`test/tools`、计划、`--devices`、`known_fail`**）。枝 `lane/slow-layer-records @ 72ccde7d92`，
构建与实跑都在宿主，命令与 run id 见各节。探针是 3 个 untracked 用例 + 1 个 untracked 计划，**逐个文件删**；
本页唯一一次 `dirty: 4 files` 的读数就是它们，**那是探针读数，不是干净读数**。

**结论（一句）**：**卡没坏、驱动没坏、构建也没坏——坏的是三个各自都会答话的读数**：探针把「有卡」读成「没有」、
`available()` 把「被占」压成「没有」、诊断把「别人的进程占着卡」说成「编译器缺陷」。**三句都合理，合起来是一句谎。**

## 0 现象：8 张卡，122 条从来不跑

宿主 `nvidia-smi -L` ⇒ **`CARDS=8`（8×RTX 3090）**（别人的读数，本页不重做）。同一次 gpu 层的 `[SUMMARY]`：
**`total=146 pass=22 fail=0 skip=124`**，并有一句
`gpu-plans: recorded but skipped in this run, so not shown to pass and kept: outlined_execution.fvm, …`
（`internal/tools/camel-remote.ps1:4702`）。`test/tools/have-cuda-device.mjs` 的探针答 `false`。

一个「8 张 3090 摆在机器里却不跑」的读数，通常会被读成三种事故之一：**(a) 运行期 NVRTC/driver 装载失败**、
**(b) `--devices` 的默认值/选择规则看不见卡**、**(c) 构建没把 CUDA 运行库带进 `out/…/libs`**。
本页的判词是：**(a) 与 (c) 都不成立，(b) 成立但那是文档化的设计**，真正的缺陷在**观测面**，分三层。

## 1 三层各错在哪

### 1.1 第一层：探针永远答不出来（**已修，本页是它的第三实例证据**）

`test/tools/have-cuda-device.mjs` 写出的探针程序是（`:26-29`）：

```
import { available } from tiles
func main() => int sync {
    println(available())
    return 0
}
```

而它读整份 stdout（`:46`）：`if ((proc.stdout || '').trim() !== 'true')` ⇒ 从 `402be4b390`
（2026-11-28，"一个声明的返回类型就是要写出那个值"）起，`main` 声明的 `int` 会**真的**写进 stdout，
于是 `trim()` 拿到的是 `"true\n0"` 或 `"false\n0"`，**永远不等于 `'true'`**。

本页的实测（§4）正是这条的第三实例：与它逐字同形的程序在本宿主上打印 **`false` 然后 `0`**。
这一处**已由另一条车道修掉**（`lane/gauge-entry-value @ 973f3e5be8`，四处同族：`have-cuda-device.mjs:28`、
`identity.mjs:131`、`collfuzz.py:248`、`var_pipelines.py:237/268`；判据是
`probe.fixed_probe_program_is_one_line` = `expect_stdout_exact "false\n"` 与
`probe.old_probe_program_is_two_lines` = `"false\n0\n"`——**这两个名字不在本枝里**，`973f3e5be8` 自己的文件表只有
4 个探针文件、没有 plan）。**所以本页这一层写的是"证据"，不是"新缺陷"**；它在本宿主上今天**看不出差别**，
因为 `available()` 本身也为假（§1.2）——**两处都为假，读数才看起来像一处真**。

`973f3e5be8` 的提交说明里有一句括注：*「`tiles:available()` reports driver/NVRTC initialization and that fails
there」*。**这一句在本宿主上不成立**：驱动与 NVRTC 都装载成功（见 §2.1、§2.2），失败的是**上下文申请**。

> **`973f3e5be8` 的提交说明括注「`tiles:available()` reports driver/NVRTC initialization and that fails there」
> 在本宿主上不成立，事实见 `cuda_backend.cpp:257-267`；该括注前半句（探针形状是本笔修的、宿主设备是另一回事）仍对；
> 按「不改写历史」的规矩，此处更正而不回改提交。**

（缩写：`:257-259` 先 `nvrtcGetNumSupportedArchs`/`nvrtcGetSupportedArchs` 并 `api.check` 通过 ⇒ NVRTC 已能应答；
`:267` `cuDevicePrimaryCtxRetain` 返回 `CUDA_ERROR_OUT_OF_MEMORY`，`:268-276` 抛出「卡被别人的进程占着」。）

### 1.2 第二层：`available()` 把「被占」压成「没有」

- 声明：`src/stdlib/tiles.cml:35-39`（`export func available() => bool uses var driver`），文档句：
  *「Whether this machine can run a program on a CUDA device: false when the driver, the toolkit or a visible
  device is missing.」*（`:35-37`）；`src/stdlib/tiles/README.md:241-242` 同义。
- 实现：**`src/stdlib/tiles/src/cuda.cpp:612-623`**

```
bool available() {
    try {
        (void)backend();
        return true;
    } catch (const DeviceUnavailable &) {
        throw;
    } catch (const std::exception &) {
        return false;
    }
}
```

⇒ **除「点名设备缺失」（`DeviceUnavailable`）之外的任何异常都变成 `false`**。而「0 号卡被别人的进程占满、
申请不到上下文」正落在这个 `catch (const std::exception &)` 里，且它在 `cuda_backend.cpp:268-276` 抛的是一句
**写得非常清楚的话**：

```
CUDA device 0 has no free memory for a context (CUDA_ERROR_OUT_OF_MEMORY); another process is using it --
see nvidia-smi, or name another ordinal with --devices
```

那处代码的注释（`cuda_backend.cpp:269-271`）甚至写明了目的：*「Saying so keeps a report from reading as a
broken driver or a build without a card.」* ⇒ **这句话是为防止误读而写的，然后它在两个地方被压掉**：
`available()` 压成 `bool`，诊断层压成「internal error」（§1.3）。
**这就是「8 卡机器说没有 GPU」的字面来源。**

### 1.3 第三层：诊断把「别人的进程占着卡」说成「编译器缺陷」

同一件事走 `device()`（`src/stdlib/tiles.cml:41-45`，`=> string!`）时，宿主上 565 字节 stderr 的全文（§4.3）：

```
():?:?: [Error]: Pass 'std::nvm' failed with an internal error: CUDA device 0 has no free memory for a context
(CUDA_ERROR_OUT_OF_MEMORY); another process is using it -- see nvidia-smi, or name another ordinal with --devices.
The pass gave up without a diagnostic of its own: it built or was given a graph it cannot handle, which is a defect
of the compiler rather than of the program. Try the pipeline without this pass or with the passes in another order,
and report the program together with the pass list. (name=RuntimeDiag::PassInternalError, code=0x0400000C)
```

类别来自 `src/kernel/diagnostics/registry.tsv:494`（`runtime	PassInternalError	0x00000C	error`，正文
*「The pass gave up without a diagnostic of its own: it built or was given a graph it cannot handle, which is a
defect of the compiler…」*）。**事实句是对的，"类别"是错的**，而这条链的四跳每一跳都单独成立：

1. `cuda_backend.cpp:272` 抛的是**裸 `std::runtime_error`**——同文件里另外两种失败都用专用类
   （`:217/:234` `DeviceUnavailable`、`:218` `BackendUnavailable`），**只有"被占"这一种是裸的**；
2. `deviceKernel` 只接 `BackendUnavailable`（`src/stdlib/tiles/src/module.cpp:594-601`）⇒ 裸异常**穿过算子边界**；
3. `checked()` 的四处映射（`module.cpp:59-92`）因此一个都没用上；
4. pass 边界兜底 ⇒ `PassInternalError`，并附送一句「请把程序和 pass 列表一起报告」——**把用户送去报一个不存在的 bug**。

**表里其实有归处**：`registry.tsv:560-565` 的 `DeviceNotSelected`（`0x0001AB`）注释原文写着
*「A run that selected no device at all（`--devices cpu`, or no `--devices` on a machine whose driver the back end
cannot use）while the operator needs one」*，而 `module.cpp:82-87` 正是把 `BackendUnavailable` 接到它上面。
被占的路径只是**没走到那一行**（见问题页
`internal/questions/2026-11-29-should-a-busy-device-be-a-pass-internal-error.cn.md`）。

## 2 排除过程：(a) 与 (c) 都不成立

### 2.1 (a) 运行期 NVRTC/driver 装载失败 —— **排除**

三条独立读数，任意一条就够：

1. 装载失败只会抛 `src/stdlib/tiles/src/cuda_backend.cpp:55-56`
   *「cannot load …; install the NVIDIA driver/CUDA NVRTC runtime」*——**宿主上 565 字节 stderr 里一个字节都没有**。
2. 失败发生在 `cuDevicePrimaryCtxRetain`（`cuda_backend.cpp:267`）之后 —— 能走到这一步，说明
   `Api` 的 `driver({"libcuda.so.1"})`、`rtc(nvrtcPaths())`（`:108-113`）都成功了。
3. **`cuda_backend.cpp:257-259` 在申请上下文之前就调了 `nvrtcGetNumSupportedArchs`/`nvrtcGetSupportedArchs`
   并 `api.check` 通过** ⇒ NVRTC **不是"装载不了"，是已经能应答**。

### 2.2 (c) 构建没把 CUDA 运行库带进 `out/…/libs` —— **排除（这个模块根本不链接 CUDA 运行库）**

- `src/stdlib/tiles/CMakeLists.txt:44` `find_package(CUDAToolkit QUIET)` —— **只取头文件**；
  `:43` 的注释写着 *「Load the driver and NVRTC lazily: importing tiles never requires a GPU」*。
- `:62-66` 只把三样东西传给编译：`CUDAToolkit_INCLUDE_DIRS` 与两个路径宏 `CAMEL_TILES_CUDA_BIN`、
  `CAMEL_TILES_CUDA_LIB`（运行期 dlopen 的搜索目录，`cuda_backend.cpp:88/103`）。
- `git grep 'cudart' -- '*.txt' '*.cmake'` ⇒ **0 命中**：**没有任何目标链接 cudart**。
- 因此构建期那句 `Could not find librt library, needed by CUDA::cudart_static` 是 CMake 为一条
  **本项目不用的链接目标**发的告警，与本现象无关；也**不存在**需要补进 `out/…/libs` 的 CUDA 运行库
  （`internal/tools` 里没有 `collect-out` 的对应物，**因为不需要**）。

### 2.3 (b) `--devices` 默认值 —— **成立，但这是设计，不是缺陷**

- `src/stdlib/tiles/src/capability.cpp:28-37`：`configuredCudaOrdinal()` 在**没有 `--devices`** 时
  `return 0;`（原注释：*「No --devices: the run prefers device 0 and the host runs the program when there is none.」*）；
  `--devices cpu` ⇒ `nullopt`（`:33-36`）。
- `docs/cli.md:63` 原文：*「without the option a missing device only means the program runs on the host」*。
- ⇒ 本宿主上「0 号卡被占 ⇒ `available()` 假 ⇒ 整个 GPU 面回落宿主」是**按文档发生的行为**。
  要不要改（默认改成「第一张可用卡」、或 `available()` 回答「有任何一张能开」）是**库层语义决定**，
  见同批的两页问题页；**在裁定前不改**。

## 3 算术闭合：146 = 22 pass + 124 skip，其中 119 + 5

静态读 6 份 gpu 计划（`test/tools/run-tests.mjs#loadPlanTests`，与运行的 `total` 独立对得上）：

| 门 | 条数 | 是什么 |
| --- | --- | --- |
| `cuda_free_device = true`、无 `skip_unless` | **136** | 要一张**空闲卡**；无空闲卡 ⇒ 跳 |
| `cuda_free_device = true` + `skip_unless have-cuda-device.mjs` | **5** | 两道门（`test/plans/gpu/tiles.plan.toml` 的 L1208/L1233/L1293/L1314 四条附近） |
| 仅 `skip_unless have-native-jit.mjs` | **1** | `test/plans/gpu/profile.plan.toml`（`host_loop.jit`） |
| 两道门都没有 | **4** | 直接跑 |
| **合计** | **146** | = 运行的 `total` ✓ |

运行读数只有一种自洽分解：

- **17** 条 `cuda_free_device` 拿到了卡并跑绿（＋ 4 条无门 ＋ 1 条 native-jit = **22 pass**）；
- **119** 条 `cuda_free_device` 因「无空闲卡」跳（`test/tools/free-device.mjs:147-159` 的
  `no idle CUDA device: all 8 cards on this host are held by another process (memory.used >= 1024 MiB each): …`）；
- **5** 条因探针答假跳；
- ⇒ 119 ＋ 5 = **124 skip** ✓，22 ＋ 124 = **146** ✓。

**分类判词**：124 条里 **119 条是「宿主占用」——按设计跳过，不是误判**（`free-device.mjs:19-21`：
*「only a selection that finds no idle card SKIPS the test」*）；**5 条是探针误判**。
而**今天本该能跑的 = 0 条**：那 5 条即使探针答真，也还要过 `cuda_free_device`，而今天 8 张卡全被占着。
⇒ **探针的缺陷不是"今天丢了 5 条"，是"卡一空就先把 5 条吞掉而读数上仍叫 skip"**。

## 4 最小复现（宿主实跑，读数原文）

`[provenance] tip (dirty: 4 files) | binary built 2026-11-29T16:52:02+08:00 | tree /home/zjwei/camel-work/effect-facts-cut-2 | tier fast | jobs 1`
——`dirty: 4` 就是本页的 3 个探针用例 + 1 个探针计划，**探针读数**。

### 4.1 `func main() sync { println(available()) }`（**不声明返回类型**）

stdout **`false`**（一行，无尾行），stderr 空。⇒ `available()` 真的为假（不是被探针读错的）。

### 4.2 `func main() => int sync { println(available()); return 0 }`（**与 `have-cuda-device.mjs:26-29` 逐字同形**）

stdout **`false`** 然后 **`0`**，stderr 空。⇒ 脚本 `:46` 的 `(proc.stdout || '').trim()` 是 `"false\n0"`，
**永远 exit 1**；即使 `available()` 为真，`"true\n0"` 也不等于 `'true'`。**这一行就是量具红。**

### 4.3 `func main() => string! sync { println(available()); return device() }`

stdout `false`；stderr **565 字节**（全文见 §1.3）。run `20261129_165534_70276_j9r4`，取件
`fail/probe.cuda_available/probe.cuda.device_reason/stderr.txt`（`-FetchFile … -FromThisRun`）。

## 5 边界

- 只读：未改 `src/`、`test/tools`、计划、`--devices`、`known_fail`；未改任何断言。
- 探针 3 个用例 + 1 个计划**逐个文件删**（`test/cases/probe/`、`test/plans/probe/` 都是被跟踪的目录，
  不整目录删）；两棵树 `git status --porcelain` **0 行**。★ 本页正是上一轮「删探针要逐个文件删」那条教训的复查。
- **没重跑 gpu 层**：`total=146 pass=22 fail=0 skip=124` 取自协调位的读数；本页只做了**静态分解**（§3）
  与**三次单例实跑**（§4），并让两者对到个位。
- 一处**未测**：一张空闲卡上的 `available()` 是否为 `true`（宿主今天没有空闲卡）——本页不假称测过。

## 6 判词

**卡没坏、驱动没坏、构建也没坏——坏的是三个各自都会答话的读数：探针把「有卡」读成「没有」（已修，`973f3e5be8`）、
`available()` 把「被占」压成「没有」（`cuda.cpp:612-623`，库层语义待裁）、诊断把「别人的进程占着卡」说成
「编译器缺陷」（`registry.tsv:494`，诊断层待裁）。三句都合理，合起来是一句谎；而这三句里没有一句是错的**——
它们是三个**各自对自己所在的那一层**成立的回答。**