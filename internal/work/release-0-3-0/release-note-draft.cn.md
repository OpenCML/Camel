# 0.3.0 发布说明草稿（待负责人确认内容）

**状态**：草稿。三个待确认项在 `agents/branching.md:45` 里——发布版本号、下一个开发版本、发布说明内容。**未获授权前不推 `release/0.3.0`、不碰 `main`、不打 tag。**

**读数出处（以最新一次晋级 210 为准）**：晋级 210（tier `fast`，读数尖 `a982e0cf4c` = `tag promotion/210`，host `tangshan88`，`measured_at 2026-12-12T08:35:34Z`）：`total 8288 / pass 7978 / fail 231 / skip 74 / known 5`；对 208 基线 `new_reds 0`、`vanished_reds 10`、`unattributed_reds []`、`unread_reds 0`、`red_table_rows 231` ⇒ **231 条红全部有卡**；**新增崩溃 0**。⇒ 发布闸的两条（新增崩溃为 0、新红都有卡）成立，且这一趟**没有未读区**。

> 早先的 209（`4e959a64a1`，`record.backends.read = fvm`）给的是 `5610 / 5402 / 155 / 50 / 3`、`unread_reds 84`——**那一趟只读了一个后端，155 不是全量**，本页原先引它的地方已按 210 改。

## 一、这一版改了什么（面向使用者）

1. **流与循环**：`yield` 退役、生成器改成 `loop`；流库驱动重复，`each` 取一个空间；推导式不再由前端降级成有序列（改由 `std::opt` 的一个遍做）。
2. **组装与提交**：提交按步骤做（保留声明、只放弃没有根到的副本），"模块声明的函数是程序的一部分，无论有没有人调用"。
3. **张量算子**：14 个算子补齐了声明（`registry.verify_ops` 14 → 0）。
4. **类型与诊断**：`println` 不再给回值；错误值、故障与 `has_aux` 的口径按设计页落定。

## 二、已知红（**231 条全部有卡**；按族写，不按条列）

**注意**：下面六个族是按晋级 209 那 155 条分的组，**沿用到 210 的 231 条时没有重算各族条数**——发布说明里若要点名某族"多少条"，发版那一刻按 `internal/reports/2026-12-12-promotion-reds-cards.tsv` 现数。逐条卡号在 `internal/backlog.md` 与那份卡表。

1. **张量律匹配（`opt.algebra library.laws.graph` 等）**：声明补齐之后律仍不响（`array_div_one: law did not fire`）⇒ 缺的一环在**匹配器**，不在声明表。**这一族是这一版里最值得知道的一条**：它的症状看起来像"几条律没触发"，成因在匹配层。
2. **流循环的类型/形状（`PassInternalError`、`PassEffectBeyondType`、`ExportUnsupported`）**：同一形状在 `std::opt` 内部报错、在 onnx 导出层报"不支持"，两层不同诊断同一个形状。
3. **`opt` 提交期的可达性剪枝**：提交保留声明是对的，但**某些副本没人命名却仍被绑进程序**；修点在"谁来发布这个根"，不在提交契约。
4. **`acc/` 采样与精度**：`rules.accuracy_*` 一类，含 `log1p` 在极小量级的精度命题。
5. **用例侧旧读数**：一批用例钉的是旧主张（`println` 变 `void`、`loop` 的值改成"各轮状态的序列"之后），逐步改判为旧读数并改写主张。
6. **元层自检的判据与设计的差**：如 hook 自检要求 `scanned > 0` 而某次调用按设计只有 0 个文件 ⇒ **判据比设计窄，本身就是缺陷**。

## 三、这一版明确**没有**修的东西

- **`prl` 执行路径冻结**（`P3` 之前不动）。晋级 208 打开的那条 `SIGSEGV`（`para.core concurrent_alloc.prl_rounds`）在 209 里没有复现（`[PASS] 119.08 ms`），但**一趟读数分不清稳定还是间歇**，卡 `C-1210-1157` 保留。
- **不为了让检查变绿改语义**：本版没有放宽任何断言、没有抬高块空间上限、没有改 GC/恢复时序。

## 四、升级注意

- 模块 ABI 与值表示：见 `docs/design/release/`；镜像与安装器按 `packaging/` 的口径。
- `each` 的写法、`loop` 的值（"各轮之后状态的序列"）、`find`/`race` 的写法按设计页；**语言参考教设计目标，不教"目前尚未实现"**。

## 五、待负责人确认（三句，`agents/branching.md` L45 + L81）

**L45 原文**："Do not push `main`, `develop`, a release branch or a tag without the user's authorization. Local integration and remote publication are different actions."

1. **发布版本号**：`0.3.0`（当前准备的就是它）。
2. **下一个开发版本**：默认 `0.3.1`。
3. **发布说明内容**：以本页第二节为准（按族写、把"约六成是真实缺陷"写明），确认后写进 `CHANGELOG.md`。

## 六、组装现状（12-12 只读核对，尖 `8d70b579cc`）

1. **现尖三处版本戳都是 `0.2.52`**：`CHANGELOG.md` L1 `[0.2.52]`、`pyproject.toml` L7 `version = "0.2.52"`、`config.h` L8 `#define VERSION "0.2.52"`。**别把尖上的数当成"已经 0.3.0"。**
2. **`release/0.3.0` = `3a9bef5a8c`，不在尖上**：`merge-base --is-ancestor` = False；它比合并基（`24d1113989`，208 那趟的 develop）**多一笔**（"prepare the 0.3.0 release: the version strings and the changelog section"），而尖比那个基点**前进 123 笔** ⇒ **那笔发布准备必须在新边界上重做**（重放、或从现 `develop` 重切后跑 `scripts/setver.js 0.3.0`），不能当"已合入"。
3. **origin 上没有 `release/0.3.0` 引用**（从未推过）；`v0.3.*` tag **0 条**。
4. **流程正本**：`agents/branching.md` 的 `## Release assembly`（L76–L89）六步——切枝、三句确认、**先推发布枝让 CI 测**、`main` 用 `git merge --ff-only` 后打 tag、删发布枝并 `--no-ff` 合回 `develop`、只 bump `develop`，末尾三条禁令。
5. **工具**：版本写入是 `scripts/setver.js <x.y.z>`（写 `package.json`、`config.h`、`pyproject.toml`、`CHANGELOG` 顶部）；`scripts/release-gate.mjs` 是**读数闸**不是打包；`packaging/` 下**没有发布脚本**，只有 pypi 包元数据。
6. **一处文档用词与文件名不一致**：`branching.md` L81 说 `changes.log`，本仓对应的是 `CHANGELOG.md`（`git ls-tree -r` 里没有 `changes.log`）——**照实记，不替它圆**。
### 12-12 更新：晋级 210 之后

- `develop` = **`a982e0cf4c`**（纯快进自 `4e959a64a1`），`integration` = **`115cded7767a`**，`tag promotion/210` = `a982e0cf4c`。
- 晋级 210：`total 8288 / pass 7978 / fail 231 / skip 74 / known 5`——比 208 的 `8287` **多 1 条**，正是本轮新增的 `native.when_declaration_overlap.body_less`；**新增崩溃 0**、**无卡新红 0**、**`unread_reds 0`**；对 208 基线**消失 10、新增 0**。
- 三次晋级（208 `all` / 209 `fvm` / 210 `all`）上发布闸的两条都成立，且 210 没有未读区——**发布闸不再是待定项**。
- 本节第 2 条里"必须在新边界重做发布准备"仍然成立，**新边界现在是 `a982e0cf4c`**。
- **组装六步一条都还没执行**：等授权与三句确认。
### 12-12 晚：组装前的只读核对（授权一到即可执行）

**一、`--ff-only` 这条路是通的**（这是最要紧的一条）：`refs/remotes/origin/main` = `675aa363b1`，`merge-base --is-ancestor main develop` **退出码 0** ⇒ `main` 是 `develop` 的祖先，`git merge --ff-only develop` 可用。`rev-list --count main..develop` = **5593**。`v0.3*` tag **0 条**。本地 `release/0.3.0` = `3a9bef5a8c`，**不是** `develop` 的祖先（退出码 1），仍须在新边界重做。

**二、版本戳的确切路径与现值**（按 `scripts/setver.js` 实际写的那几处核，别按印象）：

| 文件 | 行 | 现值 |
|---|---|---|
| `CHANGELOG.md` | 1 | `[0.2.52]` |
| `package.json` | 4 | `"version": "0.2.52"` |
| `packaging/pypi/camel-lang/pyproject.toml` | 7 | `version = "0.2.52"` |
| `src/tools/camel-cli/config.h` | 8 | `#define VERSION "0.2.52"` |

第五处 `packaging/pypi/camel-lang/src/camel/__init__.py:46` 是 `__version__ = _distribution_version("camel-lang")` ⇒ **没有字面版本可写**，`setver.js` 会自己打一句 "reads its version from the installed distribution; nothing to write"，**那不是失败**。（旧稿写"`config.h` L8"没写路径——正确路径是 `src/tools/camel-cli/config.h`，不是 `src/kernel/include/camel/config.h`。）

**三、`setver.js` 的行为**（读过源码，避免"半途而废的版本号"）：它对每个路径都按"历史上有过的名字"查找（`CHANGELOG.md`/`changes.log`、`packaging/pypi/…`/`pypi/…`），**找不到就抛错，不会写一半停住**——脚本注释里记的正是 0.2.47 那次"package.json 与 config.h 写了、随后抛错，树里到处是 0.2.47、唯独读者最先翻的两个文件不是"的事故。⇒ 跑完**要回读四处**，不能只看脚本打印。

**四、授权到手后的执行顺序**（仍在 `agents/branching.md` L76–L89 的六步内）：从 `develop` 尖端切发布枝 → `node scripts/setver.js 0.3.0` 并回读四处 → 提交 → **先推发布枝让 CI 测** → `main` 上 `git merge --ff-only` → 打 `v0.3.0` → 删发布枝并 `--no-ff` 合回 `develop` → 只 bump `develop`。
### 18:21 发布路径复核（只读，`origin/develop` 上的读数）

合并位在它自己座位上逐项量了一遍，**四处版本戳与第五处的行为都还成立**，另有一条**必须更正的事实**：

| 项 | 读数 |
|---|---|
| `--ff-only` 通不通 | **通**：`origin/main = 675aa363b1`、`origin/develop = a982e0cf4c`，`merge-base --is-ancestor origin/main origin/develop` ⇒ **rc=0**；`rev-list --count origin/main..origin/develop` = **5593** |
| `CHANGELOG.md:1` | `[0.2.52]`（第 3 行 `[0.2.51]`、第 23 行 `[0.2.50]`） |
| `package.json:4` | `    "version": "0.2.52",` |
| `packaging/pypi/camel-lang/pyproject.toml:7` | `version = "0.2.52"` |
| `src/tools/camel-cli/config.h:8` | `#define VERSION "0.2.52"` |
| 第五处 `__init__.py` | `:46 __version__ = _distribution_version("camel-lang")`，`:43` 注释"发行版自己的版本，不是第二份字面量"⇒ **不需要改**；`setver.js:52-64` 现在走 else 分支、打印 `nothing to write`（已核） |
| `v0.3*` tag | **0 条** |
| `v0.2*` tag | **52 个**；按版本序最后三条 `v0.2.49`/`v0.2.50`/`v0.2.51`；`v0.2.51` 的 `^{}` 就是当前 `origin/main` 的尖 |

**必须更正的一条**：**远端没有 `v0.2.52` 这个 tag**（全部 250 个 tag ref 里搜 `0.2.52` 零命中）⇒ 版本戳写着 `0.2.52`，而 `0.2.52` **从未发布**。这与"`0.3.0` 待授权"是自洽的：**树上的 `0.2.52` 是"下一个版本号已写、未落 tag"的状态**。

**两条操作提醒**：① `git ls-remote --tags` 的默认顺序是**字典序**，`v0.2.52` 会排在 `v0.2.6` 前面——**取"最后三条"必须按版本序排，不能按输出顺序**；② 5593 是"`main` 落后 `develop` 的提交数"，**不是快进的判据**，快进的判据只有 `merge-base --is-ancestor` 的 `rc=0`。
### 发布说明素材（12-12 只读取数，尖 `f76c69287e`）

**一、`CHANGELOG.md` 顶部读数（1249 行）**
- `[0.2.52]` 在 **L1**，**正文 0 行**（L2 空行，L3 即下一节）⇒ 它是提交 `8e6675bbb2`（`0.2.52: the development version after the 0.2.51 release`）加的**只有标题的空容器**，**不是 0.3.0 的内容**。
- `[0.2.51]` 在 **L3**，正文 **L5–L22（18 行）**，L23 起 `[0.2.50]`；段内 `0\.3\.0|breaking|不兼容|语义变更` **0 命中**；正文**不写日期**，tag `v0.2.51` = `675aa363b1`，**2026-12-04 23:35:36 +0800**。
- ⇒ **`0.3.0` 那一节要整段新写**，`[0.2.52]` 这个空容器按发版时的实际改动处理（是改成 `0.3.0` 还是保留为一次未发布的开发版本号，属发版那一刻的决定）。

**二、改动面（`git log --merges v0.2.51..origin/develop` = 2260 条合并）**
按主题词计（可重叠）：车道合并/批 **976**、记录/读数/卡 **461**、工具/构建/晋级 **238**、流/循环/重复构造 **197**、测试面/计划 **187**、诊断/错误/文案 **56**、GPU/tiles **53**、模块/导出/ONNX **37**、自动微分 **26**。按来源：`lane/*` 722、`gh/*` 246、`record/*` 76、`origin/*` 53。

**三、测试面（发布说明里"测试"那一句的唯一来源）**
`internal/reports/2026-12-12-promotion-210.record.json`（tier `fast`，tip `a982e0cf4c`，host `tangshan88`，`measured_at 2026-12-12T08:35:34Z`）：
**`total 8288 / pass 7978 / fail 231 / skip 74 / known 5`**；对 208：`new_reds 0`、`vanished_reds 10`、`unattributed_reds []`、`unread_reds 0`、`red_table_rows 231`。

**四、外部可见**
1. **生成器 / `yield`**：`docs/language/07_statements.md:94` 是"生成器是出口是流的普通函数，返回类型必须在函数头写成流类型（`func pairs(n: int) => (int, int).. { loop for i in 0..n do (i, i) }`）"；`git grep -F 'yield' -- docs/language` **只命中语法规则名**（`08_top_level_and_grammar.md:47`），**正文无 `yield` 一词**。
2. **版本戳与 tag**：`git tag --list 'v[0-9]*' --sort=-v:refname` 末三 = `v0.2.51` / `v0.2.50` / `v0.2.49` ⇒ **无 `v0.2.52`**；树里写 `0.2.52` 的位置含 `CHANGELOG.md:1` 的标题。**发布说明必须说清"0.2.52 未发布过"**，否则读者会以为它发过。
3. **`docs/design/release/` 标 reviewed 的：0 份**——状态表原文 `principles.cn.md 设计原则 → 草稿`、`主题文档组（16 组，见下表）→ 开写中`。⇒ 按 `agents/` 的口径，**尚未 reviewed 的部分以旧文档为准**；这一条**不进发布说明**（设计页是内部文件），但发版前要知道：**0.3.0 发布时，设计依据仍是"旧文档 + 已裁定的口径"，不是 `docs/design/release/` 全套。**
### 12-12 18:45 晋级 211：`develop` 前进到 `d91e8d48ad`（本节上面写的"新边界现在是 `a982e0cf4c`"已被本小节取代）

- **`develop` = `d91e8d48ad`**（纯快进，`a982e0cf4c` 是它的祖先），`tag promotion/211` 同 sha；记录提交 `7373d6c3a9`，`integration` 现尖 `7373d6c3a9`。
- 读数：`tier fast`、`host tangshan88`、`measured_at 2026-12-12T10:45:28Z`（= `18:45:28 +08:00`）、`backends.read = all`（因为 `opt/config.h`、`inline/engine.cpp`、`draft_inline.cpp` 有改动）：
  **`total 8288 / pass 7978 / fail 231 / skip 74 / known 5`**。
- 对 210：`new_reds 0`、`vanished_reds 0`、`unattributed 0`、`unread_reds 0`、`red_table_rows 231`、**新增崩溃 0**；**两侧红表 `Compare-Object` = 空**（逐行相同）。
- **这 74 笔里唯一的构建输入是 `caa50cf76d`**（`C-1210-1153` 的棘轮修复重投：`draft_inline.h` 4/0、`draft_inline.cpp` 88/3、`opt/config.h` 8/0、`inline/engine.cpp` 24/2），其余 11 个路径全在 `internal/`。⇒ **这是它第一次进整层，而层里一条新红都没有**——"批里编过"到这里才变成"层里不红"。
- 耗时：`build 15.1 s`、`test 137.3 s`、`checks 1 run / 0 failed (41 s)`、`gpu-plans exit 1`（transfer 19.5 / build 22.4 / plan 183.0，total 256 s）、整作业 `5m42s`；`[provenance]` **无 `discarding`**（槽位干净）。
- **发布闸**：两条在 208 / 209 / 210 / 211 四次读数上都成立；**组装六步仍一条未执行**（等授权与三句确认）。
### 12-12 19:0x 预演：`setver.js 0.3.0` 在一次性枝上真跑过（`scratch/setver-dryrun`，已删）

**结论三条，全部有原文**：

1. **它改四个文件**：`package.json` `"version": "0.2.52"` → `"0.3.0"`、`src/tools/camel-cli/config.h` `#define VERSION` 同改、`packaging/pypi/camel-lang/pyproject.toml` `version = ` 同改、`CHANGELOG.md` **在文件最前面插两行**；`numstat` = `2/0`（CHANGELOG）+ `1/1` × 3。**`__init__.py` 不在 `numstat` 里**，它走 else 分支、打印 `packaging/pypi/camel-lang/src/camel/__init__.py reads its version from the installed distribution; nothing to write`。
2. **`CHANGELOG.md` 那个空容器不会被覆盖**：判据是 `if (!notes.split('\n')[0].startsWith('[0.3.0]'))` ⇒ 把 `'[0.3.0]\n\n'` 拼到整个文件前面。改前 L1–L5 是 `[0.2.52]` / 空 / `[0.2.51]` / 空 / `Changes:`；改后是 `[0.3.0]` / 空 / `[0.2.52]` / 空 / `[0.2.51]`。⇒ **`[0.2.52]` 那个空节原样留着**。
3. ⇒ **所以"把空容器换成 `[0.3.0]`"不是 setver 能做的，要手工补一步**。发版时按这个顺序落：
   - 跑 `node scripts/setver.js 0.3.0`（它插标题）；
   - **在 `[0.3.0]` 标题下写正文**（§二 那六族 + §一 四条改动 + 测试面那一句）；
   - **删掉 `[0.2.52]` 那两行**（标题 + 其后空行），并在 `[0.3.0]` 正文里加一句"0.2.52 是 0.2.51 之后、0.3.0 之前的开发版本号，未单独发布"——**因为远端从未有过 `v0.2.52` tag**，留一个空节只会让人以为它发过。

**附带（非本页事项，只记不办）**：那棵树上 `git branch --list 'scratch/*'` 读到三条**不是这趟预演留下的**老一次性枝：`scratch/batch3`（建于 2026-12-09 11:50）、`scratch/no-discard` 与 `scratch/no-oper`（均建于 2026-11-29），**都不是 `origin/develop` 的祖先、也没有工作树占着**。**按"只删自己这次创建、并有创建记录的东西"没有动它们**；它们是清理的候选，不是发布阻塞项。
### 12-12 19:25 新增一条"已知差异"候选（要不要写进 0.3.0 说明，口径待决策者）

**读数**（`a808653805`，一次构建，5 趟 `-NoBuild`）：

| 只有 `while` 没有 `for` 的循环 | `LOOP type` | `collectionCount` | 今天交出的东西 |
|---|---|---|---|
| 1 个声明状态 + 体里写 `var` | `(int,int,int[])` | 1 | 收集数组 `int[]` |
| 2 个声明状态 | `(int,int)` | 0 | 末态元组 |
| **正对照：位置要求流**（`=> int..` 返回） | **`int..`** | 0 | 流本身 |

⇒ **生产侧已经能交流**；门槛是 `builder_control.cpp:4260-4262` 的"位置决定交付"（与 spec `:110`「交付跟着迭代空间走」冲突）。而**交出去的流今天没人能吃**：`for x in s` 三种写法全被 `LoopSequenceNotIterable 0x000120` 拒。

**两条候选写法（任选一句进 §一 或 §二）**：
1. **保守**："本版 `while`-only 循环的值仍是数组或末态；对已交出的流做 `for` 迭代尚未支持（`C-1210-1086`）"；
2. **更短**："流与 `while`-only 循环的交付形状差异见已知差异表"。

**为什么这条要摆到决策者面前（而不是我直接写）**：`1084`+`1102`+`1086` 是同一笔账，试改已跑出 77 条红、裁定"发版后做" ⇒ **可带发的前提是说明里写了这条差异**；但**若 0.3.0 对外把"流"当主卖点**，"可带发"立刻变成"发版前必须做"。**这是口径问题，不是技术问题**，我不代他定。