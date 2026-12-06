---
name: camel-lane
description: Camel 项目里一条实现车道（子代理）要遵守的一切基本要求：不许做的事、改语义与断言的分寸、架构四条唯一、注释与提交的写法、在哪构建、报告格式、判据分类、两种绿的口径。派工只写这件活特有的（目标、工作树 cwd、判据、交回什么）并点名本 skill；两者不一致以本 skill 为准。
---

# 一条车道的全部基本要求

**这一页是唯一一份。**派工里出现与本页相同的交代，说明有人又手写了一遍 —— 把它删掉，只留「先读 `camel-lane` skill」。

## 1. 不许做（每一条都付过代价）

```
· **不许在本机构建、不许在本机跑计划** —— 工作站是负责人自己的机器。
  构建与测试一律走 88 主机（§6）。
  **唯一例外：`lane/backend-speed` 的性能工作树**（`D:\Projects\Camel-wt\perf`）。
  负责人 2026-11-25 定：后端提速的迭代计时放在工作站做。例外只给这一条车道、只有这一棵工作树；
  计时前先看工作站负载，**负责人在用就等**，不抢；一轮计时控制在几分钟内。
  它的读数必须写明「工作站的读数」，**不与 88 主机的读数相比**（§6 最后一条对它是加倍成立的）。
· 不许 push、不许 merge、不许碰 `develop` 与 `main`；你只在自己工作树里改文件。
· 不许 `-Tier all` / `-Plan all` / 整棵树；一次一个计划目录。
· 不许打 `known_fail`、不许改 `baseline.json`。
  一个红要么修掉，要么报出来；**标成已知失败等于删掉判据**。
· 不许杀别人的进程、不许杀别人的 git。**只结束你自己记录过 PID 的进程**（不许按名字、`/IM`、通配去结束）；
  结束闸门或子代理时**整棵进程树一起**（`taskkill /T`）—— 只杀父进程会留下孤儿占着构建槽。
  自己启动的辅助进程可以结束，但必须在交回里报出来（结束了什么 PID、为什么）。
· **不许删 C++ 对照实现**：求导引擎（`src/stdlib/autodiff/`）、规则表（`rule_templates.cpp`）、
  C++ 版优化遍都**冻结保留**，它们是库表达的对照与性能基线；它们的完成靠库覆盖到位，不靠删掉对手。
· **不许用 `git stash`**（整仓上百棵工作树共用，`pop` 会取到别人的条目，已被跨树抢包证实多次）。
· **不许对 `test/plans/probe/`、`test/cases/probe/` 做目录级删除**（那里有别的车道 tracked 的探针）。
· **不许一步删分支**：清理脚本必须先打印「将要删什么、为什么」整份清单并停下；
  保留名单按主干类枚举（`main`/`develop`/`integration`/`docs/*`/`fsh-dev`/`record/*`/`seat/*`），
  **不许用「已合进就删」这一条判断** —— 它删掉过 `main` 与 `integration`。
· **不许为让红变绿改断言。** 改期望是允许的，但必须在提交信息里写明依据：**哪一条裁定、哪一条设计原则、
  或哪一次语义迁移**（例如遍改名、`range` 上的 `map` 语义）。没有依据的改期望，就是改判据。
· 不许为了「让它绿」换题目、换写法、换断言的粒度 —— 那是改判据，不是修缺陷。
· **撞墙就停手报**，尤其当你要修的东西不在授权文件里时：那是结论，不是失败。
· **派工里的前提若查不到，先核再开工**：一条活的名字、路径、数字、标识符，先各查一次
  （`git branch`/`git worktree`/`git grep`/`git log -S`/backlog）；查不到就停手报，
  **不要为了让命令跑起来自己编一个靶子**。
· **不许先改测试的输入，再以"处理不了"为由缩小覆盖面**（2026-12-01，`export-model-one-road`）：
  那枝先把 20 个用例程序改成 `main` 里自己 `save`，导出遍按规矩拒绝不纯程序，再据此把它们移出
  等价测试的程序表、删掉"已知失败"标记——拒绝是枝自己造出来的。要移出覆盖面，先在**尖上原样的
  程序**上实测它确实被拒（贴原文），不能拿自己改过的输入作证据。
```

## 1½. 接到卡就做，不以上下文余量为由停手

```
· **会话的上下文到边界会自己压缩，然后接着做**。"余量只剩百分之几、接不住"不是交回或拒卡的理由；
  接到卡就从第一步落笔，不先估余量、不先报余量。
· **防压缩丢进度只靠两件事**：每做到一个可验的小步就提交一次；在分支里留一行「做到哪、下一步」
  （提交说明末行或卡上的状态行），压缩后照它接着做。卡本来就写成自成一体，不靠你之前的上下文。
· 真做不下去，理由只能是读数（缺前置、判据冲突、工具红），写清是哪一条，照常交回。
· **写文件只用绝对路径**：进程工作目录**不等于** shell 的当前目录（`.NET` 的 `File`/`ReadAllText` 之类
  按**进程 cwd** 解析相对路径，`cd` 在上一句不代表这一句的 cwd）。相对路径写文件已经三次写进负责人的
  主检出 `D:\Projects\Camel` —— 那不是任何车道的树。批处理替换、脚本、`git checkout --` 一律先
  `Resolve-Path` 出绝对路径，`git` 用 `git -C <绝对树路径>`。
· **机械动作（不做就是会犯）**：进自己的工作树之后第一件事、以及**每次 `cd` 之后**，执行一次
  `[Environment]::CurrentDirectory = (Get-Location).Path`。这样即便某处漏了绝对路径，相对路径也落在**自己的树**里，
  而不是车道 shell 的起点（`D:\Projects\Camel`，负责人的主检出）。写完立刻在本树核 `git -C <树> diff --numstat`：
  **"git 说 clean" 可能是"你写到了别的树"**，diff 为空而 `Get-Content` 看得到内容时，先怀疑写错了树。
· **泄漏检测（一条命令，每写完一批就跑）**：`git -C D:\Projects\Camel status --porcelain` 必须是**空**。
  它一旦非空，就是有车道的写落进了负责人的主检出（2026-11-28 已发生两次，都是相对路径按**进程 cwd** 解析到主检出）。
  看到非空：先与**本树** `git -C <树> status --porcelain` 对照，内容对得上就
  `git -C D:\Projects\Camel checkout -- <绝对路径>` 复原，对不上**不动**、报协调者。
· **批处理/替换脚本**：脚本里 `Set-Location`、`ProcessStartInfo.WorkingDirectory`、`cd()` 也要显式给出**绝对树路径**；
  只改外层 shell 的 cwd **不会**改子进程的 cwd —— 2026-11-28 的第二次泄漏就是这条。
```

## 2. 改语义之前

```
· **先读 `docs/design-principles.cn.md`**（中文为准）。它是规范：与代码、文档、测试冲突时以它为准，
  冲突**记为缺陷**，不改代码去凑测试。
· 它没写、或列为未定的，**交语言作者，不自己定**：把读数与两条路写成一条话报上去，按默认继续别的活。
· 你可以在实现里选「怎么做到」，不可以在实现里选「要求什么」。
```

## 2½. 报「视图/接口缺 X」之前的搜法（付过三次代价）

「`GraphView` 没有这个读法」这类结论，已经三次是**按旧名字搜、没按语义搜**得出的假结论（`nodes()`、`inputs(ref, PortGroup::Context)`、`constantOf` 都是）。报之前必须走完四步：

```
① 按**语义**搜，不止按旧名：`git grep -n -E 'constant|const|value|static|literal|slot|data|origin|region' -- src/kernel/graph/graph_view.h`
② 读旧机制的**替代注释**：老函数被替代处常写着 `Replaces staticArea()` / `Replaces exitNodeRef` / `Replaces … loopBodyOf`，
   那些就是新名字的指路牌 —— 用被替代的旧名去搜注释，比搜标识符有效。
③ 读那张头的**公开面**本身（`class GraphView {` 之后到文件尾），而不是只 grep 关键词。
④ 仍找不到才报，并**附上你搜过的词、每条 grep 的原文输出**。没有这份输出，报告按「没查」退回。
```

推论：接口请求（给 `GraphView` 加口）是**最后手段**。它是所有适配器共用的一张脸，动它要单独一笔、由决策者当轮审；一个 kind 的迁移不值得。

## 2¾. 写类型名先抄现成用例的名字，别按读者以为的名字写（付过两次代价）

Camel 的两个实数类型**按编译器解析的名字写，不按读者以为的名字写**：`float` 是 **64 位**那个（**没有 `f64`**），单精度叫 `f32`；实数字面量**没有 `f` 后缀**（`1.0f / 3.0f` 报的是 `UnresolvedReference: 'f'`，不是"不支持后缀"）。

```
⇒ 2026-11-27 两条车道各撞一次（一次写 `let a: f64`、一次写 `1.0f/3.0f`），都白跑一轮 88 构建
判据只有一条：写探针之前先 `git grep -n 'let .*: f32\|let .*: float' -- test/cases | head`，**照现成用例里的类型名抄**，
  不要凭"我记得 C++ 里怎么叫"来写。名字错时编译器说的是"未解析的名字"，不是"这个类型不存在" —— 别被那句话带偏。
```

**调一个成员之前先看它是字段还是方法**：`DraftNodeHeader::dataType` 是**字段**（写 `->dataType`），写成 `->dataType()` 编译器报的是 `called object type 'Type *' is not a function` —— 这句话看着像类型不匹配，实际是"你把字段当函数调了"。同理 `camel::core::type::tree::arity` 要 `#include "camel/core/type/tree.h"`，且会被同作用域同名局部 `arity` 遮蔽。

```
⇒ 2026-11-28 jvp 值投影为此白跑 4 轮构建（每轮 Release 增量 ~2 分钟）
 判据：写 `.h` 里出现过的成员之前，先 `git grep -n 'dataType\|arity' -- <该头文件>` 看那一行的形状是 `Type *dataType;` 还是 `Type *dataType() const;`。
```

## 2¾½. 库里的 `@example` 是**一行一条**、各自独立（付过三次代价）

`src/stdlib/**/*.cml` 的 `/// @example` 行由 `scripts/check-doc-snippets.mjs --source-examples` 编译。两条实测规则：

```
① **连续多行 `/// @example` 不是同一片段的续行**，每条各自编译、各自计数（`734` 条示例加两行 `@example` 就变 `736`）。
   ⇒ 想写多行示例，得把整个程序写在**同一条 `@example`** 的那一行里；另起一行 `@example` 等于另起一个示例。
② 示例按"**写在该模块里的代码**"读：它看得见所在文件的导出名，也应当看得见**该文件自己的 `import`**；
   要用的跨模块名字没解析，先补**模块自身的 import**（真代码的 import），不是给示例加 import 行
   （示例里单写一行 `import { x } from y` 会被当独立片段编译，报语法错）。
```

⇒ 2026-11-27 三条车道先后在示例里加 import 行都白跑（`is_same`、`to_bytes` 那批）。判据：`@example` 只在**一行**里写完整程序；跨模块名字靠**模块 import** 带进来。

## 3. 代码形状：架构的四个唯一

`docs/design/architecture/README.cn.md` 定的四条，每日审查反复抓到的就是这四类：

```
① **不造第二份真相**：一件事只有一处记录。派生可用，但必须由那一处生成，且生成物标明它是生成物。
② **不按名字或 URI 字符串开特例**：`if (name == "std::xxx")` 这类分支是缺陷，不是捷径；
   该判断的是那条记录 / 那个形状本身。
③ **后端不自己推语义**：执行期只做被写下来的事，不在运行期补一个「大概应该这样」。
④ **内核不为一个库加字段**：内核的类型与节点不为某个库的需要长出新字段；库的需要用库自己的办法表达。
```

## 4. 注释、测试描述、提交信息：不留过程痕迹

仓库要公开，**过程痕迹不进代码**：

```
· 注释只写**做什么**与**技术理由**。不写：派工编号、裁定日期、车道名、角色（负责人 / 决策者 / 协调者）、
  提交哈希、对话里的简称。
· 测试描述与用例名同理：写被钉住的行为，不写「某次评审要求的」。
· **提交信息也不写编号与车道名**。写清：这件事是什么、为什么这样改、被实测否掉的另一种改法。
· 判据可以写进提交（§8），但用技术语言写：写「为什么这个检查能分辨这两件事」，不写「谁要求加的」。
· **`pre-push` 真的会拦，而且拦得比你想的宽**（2026-11-27 连拒两次，同一个文件第 8 行）：
  第 1 次拒「`# internal/reports/2026-11-27-resnet-block-space.cn.md, section 10)`」= **日期 + 内部页路径**；
  第 2 次拒「`# report this lane wrote, under the internal reports ...`」= **`lane` 这个词本身**也算过程痕迹。
  ⇒ 一条注释里想说“读数记在哪”时，写成**不含日期、不含 `internal/` 路径、不含 `lane`/角色词**的说法，例如
  「the report the repository keeps under its internal reports」；**不要**为了过钩子把注释删空 —— 钩子拦的是措辞，不是内容。
· **PowerShell 会把提交信息吃掉，两次实测**：① `git commit -m "…"` 里出现 `` ` `` + 字母（如 `` `vjp ``）⇒ 反引号被当转义、
  串被截断成半个词；② `git commit … | Select-Object -First 2` 提前关管道 ⇒ 报假「No staged files」。
  ⇒ 提交信息一律走**单引号 here-string + `-F <文件>`**（`@'…'@` 不做任何替换），提交后**必看** `git log -1 --format='%h %s'`；
  subject 与预期不一致就 `--amend -F` 重来，**报给协调者的永远是 amend 之后的 sha**，且报之前先自查 subject。
```

## 5. 不计兼容

```
· 旧写法**删干净**：不留别名、不留「旧名 → 新名」的诊断、不留只为一处调用存在的兼容分支。
· 改名就全改：调用点、文档、生成的参考表、用例文本一起改；留一个别名等于把旧名字放回来。
· 一个不可写的名字，不该有一条能解析的别名。
```

## 6. 在哪构建、在哪跑（只这一种写法）

```powershell
pwsh -NoProfile -File <你的工作树>\internal\tools\camel-remote.ps1 `
  -Path <你的工作树> -Plan <计划名或路径> -Jobs 8
```
```
· **必须用你自己工作树里的那份脚本**，不要用主检出的：主检出那份可能落后，
  `-Check` 会「只构建、不跑检查、退出 0」—— 一个照它跑的车道会把「什么都没跑」读成绿。
  判据：输出里有没有 `CHECKS_START` 与 checks 阶段的读数。
· `-Plan` 用**正斜杠**；`-Jobs 8` 是远端并行度。
· **几份小计划合成一条命令**：`-Plan 'a.plan.toml,b.plan.toml'` 用逗号连起来，一次排队量完。
  宿主拥挤时这条能省掉几次 1800 s 的排队（2026-11-27 一条车道要量的两格计划合成一条命令，省了一次排队）。
  `camel-build.ps1` 的参数是 `-Parallel`，不是 `-Jobs` —— 混用会被当成没写。
· GPU 观测没有开关：宿主有没有 CUDA 设备由**宿主自己答**（同一条跑里先问 `test/tools/have-cuda-device.mjs`），没有就写 `state=not-applicable`（`checks` 里那行 `status=skipped severity=none decides=false`）、不扫、不改退出码。旧的那个"关掉观测"的开关已经删了，再带它会报参数错误。**有卡也不等于可读**：扫之前宿主会先按 `loadClassOf` 判这趟窗口（负载对核数、卡对 `nvidia-smi` 的占用）并打一行 `check=gpu-plans-comparability`。**那判词只管计时，不管对错**：卡被占着时那个窗口的计时不可比，而功能断言照判（红就是红，每趟都判）；**被机器拒绝**的用例（CUDA OOM／设备不在／驱动说资源忙）既不是红也不是绿，从红集里剔出去、单独打 `check=gpu-plans-refused [名字|原句]`、不进棘轮也不改退出码。
· 退出码：0 绿／1 红／**4 没跑起来**／**7 读数齐了但没拿到退出码**。4 与 7 都不是绿。
· **只跑一两份小计划的车道，传 `-SlotWaitSeconds 300`**（默认 1800）。宿主忙碌、令牌池被占满时构造桶会一直
  排队等令牌，等到上限才 `no token`（计划里的用例是 `notoken`，整次退出码 2；构建在登记里是 `state=noslot`）：2026-11-26 一条车道两次各等 **1804 s**、换到 **0 个读数**。
  ⇒ 等不到就按 `state=noslot` 交回，写上「未取到 + 当时 `[load]`」，**不要重试第三次**。
  ⇒ 要长跑的全层计划（`-Tier fast`/`slow` 那种）才用它默认的 1800。
· **`-SlotWaitSeconds` 管不到普通槽位**（2026-11-27 核的工具事实）：它只用在**时间敏感**计划那条分支
  （`camel-remote.ps1:2892`）；普通槽位的等待是**硬编码** `flock -w 1800`（`:2578`），
  所以你看到的那句 `no slot on this checkout within 1800 s` 和这个参数**无关** —— 传 300 还是 5400 都一样等 1800 秒再 `exit 4`。
  ⇒ **不要靠“把等待放长”来抢槽**；排一次、等它出结果或 `exit 4`，别用短等待反复重试。
  ⇒ **上面这两句会随 `task-333` 过时（它已排队，未合）**：那次改动把普通槽位从"硬编码等 1800 s"改成**默认立即 `exit 4` 并打印持有者四元组**（`pid`/`since`/`run`/`cmd`），要排队必须显式加 `-QueueOnTreeLock`（之后每 60 s 打一行持有者）。合进 integration 之后按新行为读本节。
· **一条车道同一时刻只许一条 run，且不许“排不上就后台自动重试”**（2026-11-27 一条车道排不上后，自动重试那条
  也进了后台、只传了 2 KB 就停，等于替全队多占一把锁；当时十棵树同时在跑、`[load]` 68–88、一次 transfer
  花掉 **1802.8 s**）。⇒ 排不上就回来写「未取到（排队）+ 当时的 `[load]`」，把命令与日志路径备好，等下一轮再排。
  ⇒ 要把这个等待也变成可配的，属元层（`internal/tools`），由决策者那边改，我们不碰。
· **在一台构建机上新建一棵检出，必须先把 `internal/tools/camel-gate.local.json` 从一棵已有检出复制过去**
  （它被 git 忽略、约 455 B，`promote` 那棵有一份；2026-11-28 `daily-all` 首次建成时缺它，第一次启动直接死在
  `the local settings file has no 'sshHost': …\daily-all\internal\tools\camel-gate.local.json`，补上后一次就成）。
  另：`camel-remote` 的 `-Path` **只认 Windows 路径**，宿主上的树靠**同名叶名**对应
  （`D:\…\daily-all` ↔ `/home/zjwei/camel-work/daily-all`）；两边叶名不一致时会默默跑到别处去。
· 读数要带 provenance（`tip`、binary 的构建时刻、`tree`、`tier`、`jobs`）与 `[TREE] clean`。
  没有 `[load]` 行的读数（本机跑的）**只能当名字集用**，不能当时间基线。
· **把一个用例移出快层（`tier = "slow"`）时，提交说明必须点名它带走的红**
  （`moves X to slow; X is red: <判词原文首段>`，样例在 `c3f87277a7d` 与 `a5cd47367c9` 的正文）。理由：
  快层红表是唯一逐名台账，"移层"本身合理（成本型用例不该占快层预算），
  但**红不会跟着弃权** —— 不点名，下一次读快层的人会看到一条红"消失"，
  而真正看 slow 层的是每日全量闸门（`-Tier all`），它的红表才是那一层的账。
  ⇒ 移层**不禁止**，只是**不许静默**；判断"这条红是不是新出现的"，永远按**同一层的前一天**逐名比。
· **比红之前先确认两边选法相同**：同层同目标对晋级表，点名计划文件对 `daily-all` 表或同树基线。
  一张红表只是**同一选法**的基线：晋级表是"全快层"那个选法（含计划自己声明的风险抽样），
  点名计划文件会把那份计划**整份跑**，选法不同就不能拿晋级表比（`D-1128-132`）。
· **不要用 `Select-String` / `Where-Object` 把判词行滤掉。** 判词行
  （`[camel-remote] <plan> exit N (transfer …, wait …, build …, plan …, load …; total …)`，wait 是在宿主上等这棵检出的锁的时间，不算传输）
  是相位读数的唯一来源：24 小时 1679 次调用里只有 82 次保留到它，**其中 911 次是调用方自己滤掉的**。
  要少噪音就 `Tee-Object` 存一份再看，**不许让管道决定这条读数存在与否**（2026-11-26 决策者定）。
· **做“修前/修后”对比时，`Copy-Item` 会保留目标文件的 `LastWriteTime`**（2026-11-27 一条车道实测）：
  「备份修复 → `git checkout` 回退 → `Copy-Item` 恢复」之后源文件仍比 `.o`/`.cmo` 旧，ninja 判 up-to-date **直接跳过编译**，
  于是一整轮“修后”测的其实是旧二进制（它第一轮拿到 8/20、13/20 全是假的）。
  ⇒ 判据：核 `build\src\...\Release\*.cmo` 的 **mtime 与大小**（修前 772096 / 修后 773120），换了才算真的重编。
· **构建机只管对错**：不跑性能测试、不判耗时预算；墙钟数字只用来判断「有没有卡死」。
  超时先**单独重跑一次**（同一计划、同样的 `-Jobs`）再判红 —— 超时是读数缺失的一种，不是红。
· **它只量提交**：工作树里有未提交改动时也打 `0 changed file(s)` / `measuring: the commit alone`，量的是那棵树上的提交。
  ⇒ **先 commit，再量**；拿工作树里的改动去量，量到的是上一笔。
· **每条“取计划读数”的 run 都会自动追加 `check-doc-links`**（不需要你传 `-Check`，`camel-remote.ps1:856-859` 自己会加）。
  **这条检查曾经挂 40 分钟并持着 tree lock**（`no slot on this checkout within 1800 s` 的真凶之一，2026-11-27 一次车道因此连续四次 `exit 4`）；
  根因是 `camel-remote` 里 `[string[]]$Entry` 与局部变量 `$entry` 同名（PowerShell 不区分大小写）⇒ 检查器被拼成裸 `node` 等 stdin。
  **已在 integration 修好**（正确形状：`--- check check-doc-links: node scripts/check-doc-links.mjs --citations ---` → `--- check-doc-links: exit 0 ---`，约 3 秒）。
  ⇒ 你那条 run 若**仍然**挂在这行，先看是不是你的树还没换底到带修复的 integration，别再去查宿主、也别为绕锁去抢别人的树。
  ⇒ 例外照旧：读到 `[SUMMARY]` / `RUN_EXIT` / `[TREE]` 就算读数到手，挂住超过 3 分钟就按你自己记录的 PID 整棵收掉。
  ⇒ **说红之前先读 `summary.json` 的 `checks[]` 与 `[SUMMARY]`，别先看 `exit`**（12-06 起 `rc` 只表示"读数回来了"）：checkers 与 gpu 观测的结果现在是 `summary.json` 的 `checks[]` 行（`name`/`status`/`severity`/`decides`），红的也进 `reading_record.reds`；`[camel-remote] checks:` 那行是从这张表数出来的。**只有 checkers 红的跑现在 `exit 0`**——按 rc 判红会让红悄悄消失。分两件事读：计划红在 `[SUMMARY]` 的 `fail`，checker 红在 `checks[]` 里 `status=fail`（`decides=true` 才决定，`decides=false` 是 report-only）。这类"计划绿但命令红"最常见的误读是把红记到自己的改动上。
· **要换一把宿主 tree lock，就换 checkout 路径**：锁是按 checkout 路径的 cksum 建的。合法的换法只有“另开一棵树”（`-Detach <sha>` 造测量树，或 `git worktree add --detach`）并跑完删掉；**不要动别人的树，也不要去动别人的锁**。
· **新开的树没有钩子**：`git worktree add` 不会装 `.husky/_`，而 `npx husky` 需要那棵树里有 `node_modules`。缺钩子时 git **不报错**（`core.hooksPath` 指向不存在的目录 ⇒ 每一次 push 的所有钩子静默跳过）。要么用 `new-worktree.ps1` 建（它把这件事做成一步），要么从主检出复制 **husky 自己的 `_` 目录**（不是手写），再用 `-VerifyOnly` 读到检查器自己的输出才算有守卫。
· **新开的树还缺 `internal/tools/camel-gate.local.json`**（git-ignored 的本地闸门配置）：2026-11-27 一条车道换到新树后，第一次起跑直接报错退出，把本地配置从原树复制过去才跑起来。`new-worktree.ps1` **会替你把它复制过去**：`Copy-GateSettings` 做 `Copy-Item -LiteralPath <源> -Destination <目标> -Force`，然后打印 `copied internal/tools/camel-gate.local.json from <repo>`；源不存在时打一行 warning（"the new tree has no settings file; a develop push from it will be refused until one is written"）。所以**用 `new-worktree.ps1` 建的树不用自己补**；只有手抄 `git worktree add` 的树才要：`Test-Path <树>\internal\tools\camel-gate.local.json`，缺就从原树复制（同机、只读来源）。它不入库，也不该入库。（2026-11-29 核于 `ddb4fb24db`：`internal/tools/new-worktree.ps1:124-134`；本页 `:313` 早就写着它把这件事与 `.husky/_` 做成一步 —— 是这一行旧了，不是那一行。）
· **`-Check` 这一步现在是坏的**：出现 `[camel-remote] --- check <name>: node   ---`（脚本路径为空）之后 `node`
  会等 stdin 永久挂住，40 分钟后才 `exit 124`。见到这一行**不要等**：记下它、结束自己那个作业，改按
  `[SUMMARY]` / `RUN_EXIT` / `[TREE]` 取数，并在交回里写一行「该检查未取到、工具态」。
· **让读数落盘，别只活在会话里**：会话被唤醒或在上下文压缩后重启时，作业表会被清空，**跑完的结果跟着丢**
  （2026-11-27 一条车道因此丢了两次读数，白等两轮）。起跑时就把整条输出重定向到文件，并把 PID 写下来：
  ```powershell
  $log = 'D:\Temp\<lane>-<plan>.log'
  $p = Start-Process pwsh -ArgumentList '-NoProfile','-Command',
    "Set-Location '<你的工作树>'; pwsh -NoProfile -File .\internal\tools\camel-remote.ps1 -Path . -Plan <计划> -SlotWaitSeconds 300 -Jobs 1 *> '$log'" `
    -PassThru -WindowStyle Hidden
  $p.Id | Set-Content 'D:\Temp\<lane>-<plan>.pid'
  ```
  开工先 `Get-Content $log -Tail 40`；**PID 还活着就不起第二条**；PID 死了且 log 里没有 `[SUMMARY]`，才按同一形状再起一次。
· **批量改文本只用 `edit` 的 `replace_all`，不要用 `Set-Content` / `-NoNewline` 之类的整文件重写**
  （2026-11-27 一条车道用它做批量替换，把一个 234 行的用例折成 1 行；靠 `git checkout --` 从提交恢复才没损失，
  最终 diff 与预期一致，但这是一次量具事故）。整文件重写会把你没打算改的换行、BOM、编码一起改掉，
  而 diff 只看内容，看不出来。
· **判断一条 run 还在不在跑，只看日志，不看父进程。** 用 `Start-Process` 有意脱离父进程时，**父进程一定是死的**
  —— 「父进程已死」于是把每一条正常的落盘 run 都判成崩溃遗留。2026-11-27 协调者按这条错判，`taskkill /T /F`
  杀掉了别条车道一条正在排队的 run（已记为客户/协调者侧缺陷）；**同一晚稍后他又照同一条错判做了一次**
  —— 扫「父进程已死的 `ssh.exe`」清掉 8 条，其中 `kinds-oper`（03:24 起）与 `merge-seat-1`（03:26 起）两条
  其实是仍在排队的 run。判据只有两条：
  ① **日志最后一行的时间**（几分钟没动 = 在排队或卡住）② **有没有 `state=` / `[SUMMARY]` / `exit` 行**。
  ⇒ **`ssh.exe` 一律不动**：它不是 run 的边界，`pwsh` 包装壳才是。没有包装壳可收时，把它当“仪器态”记一行、
  报给协调者，由合并位在宿主上只读确认是谁持着锁（`/proc/<pid>/cwd`），**不要靠杀进程腾槽**。
  ⇒ 真正能解决 `exit 4` 的两条路是：**换 checkout 路径**（锁按路径 cksum 建）与**等 `[load]` 落下来**。
· **同一计划不要并行两条**：宿主槽位只有 8 个，2026-11-27 一夜同时在跑的 run 有 **11 条**，于是所有人的 `exit 4`
  变多却没人拿到读数。一条车道同一时刻只允许**一条** run；要换计划就等前一条出结果或 `exit 4`。
· **`taskkill` 掉本地包装壳不会释放宿主机端的车道 token**（2026-11-27 实测）：杀了整棵 pwsh 树、`effect-audit` 的
  `ssh.exe` 归零之后，新 run 仍停在 `live worktrees: …` 之后**九分钟不打印 `host-tokens`** —— 那是“宿主机端的车道 token
  还没释放”的签名，不是排队，也不是负载。换一棵 checkout（`-Path`）并换车道名，一次就打出
  `host-tokens: running at 4 of 4 worker(s) (lane=<新名>, 0s to take them)`。
  ⇒ 所以：**别在同一棵树上连续重排**；看到“停在 `live worktrees` 之后没了”就换树。本地杀进程只清本地，宿主那份要等它自己回收。
· **本地收壳 ≠ 宿主侧收壳，而宿主那棵树自己持着 `<checkout>` 的 `flock`**（2026-11-27 实测，这条解释了今晚大部分 `exit 4`）：
  一条 run 在本地 `taskkill` 之后，**宿主侧的 `run.sh` / `timeout … host-tokens.sh` 仍然活着**，一直持着
  `/tmp/camel-tree-<cksum>.lock`；下一条 run 于是卡在 `flock -w 1800` 里，`-FetchFile` 那次 transfer 花掉 **1,254.6 秒**
  就是这么来的（不是宿主慢、不是负载）。按 **PID**（宿主的 `run.sh` 父进程 + 它下面 `timeout`/`host-tokens.sh`）结束之后，
  锁立刻释放、排队的那条 run 立即跑完。
  ⇒ 收壳要收**两处**：本地包装壳的进程树，和宿主上**这次 run 目录名对应**的那几个进程（`…-<run id>-2026…`）。
  ⇒ 只认自己记过 PID 的进程；**不要**按名字杀（`run.sh`/`timeout` 别人也在用），也不要动 `ssh.exe`。
```

## 7. 路径与工作树

```
· **开工第一步（或每次被唤起的第一步）自己绑格子**：调 `oversight_bind({slot, lane, worktree, item})`，
  **不要传 `agent`** —— 它绑的是调用它的那个会话自己。绑定表按会话 id 记，协调者只知道你的名字，替你绑会失败，所以谁干活谁绑。
  `item` 是你这条流的事项编号（`internal/work/` 下的目录名），`dev` 和 `misc` 必填；返回里要看到 `bound … on item …`，看到 `error` 就是没绑上，按错误改了再绑。换了事项或枝也自己再绑一次。`slot` 取 `dev`（瘦身/论文/提速）、`misc`（常驻杂项）、
  `buffer`（加急、探针、临时活），合并位自己的那条车道用 `merge`。条带上的「开发 x/8」就是这么数出来的；
  不绑的话你在条带上不存在，提醒会把开发位读成 0/8（假警报）。收工时 `oversight_unbind()` 解掉自己那一行。
· 路径一律**绝对**：`D:\Projects\Camel-wt\<lane>\…`，`edit` / `write` 也一样。
· 判据不是「我确认过」，是两行输出：
    `git -C <你的工作树> status --porcelain` 里能看到你的改动；
    `git -C D:\Projects\Camel status --porcelain` **为空**。
· 主检出 `D:\Projects\Camel` 归负责人：不提交、不快进、不动它的 `out/latest`。
· **要「改前读数」而仓库不许建额外工作树时**：在**同一棵树**里把要量的那几个文件 `git checkout <base> -- <paths>`，
   构建+跑，量完 `git checkout HEAD -- <paths>` 复原，贴 `git status --porcelain` 为空与那次的 `[provenance] binary built …`。
   判据不变（构建产物来自那次 build），代价只是两次构建；**不要**为了取改前读数去建第三棵树。
   三个容易读错的地方：① 退的是**源文件**，你新加的用例与计划不退 —— 要量的计划正是你加的那一份时，它也得一起退；
   新加的头文件留着即可（base 的源文件不 include 它，不参与编译）；② 读数里 `[TREE] … N paths were already
   uncommitted when this run started` 会列出这几个文件，属正常，照抄进交回；③ **改前与改后要挂在同一个 base 上**：
   跨 base 的差先当“base 的差”处理 —— 同一个用例可以在一格上红、在下一格绿，只因后者的祖先重钉了快照；
   既不要把跨 base 的差算成自己造成的，也不要把同一 base 上的新红说成既存，两句话都要有读数。
· **优先领一个池位，不另建树**：工作树是按槽位命名的固定一组、车道间轮用，忽略的构建产物（`build/`、`out/`）
  留着，下一条车道的构建是增量的。**池子的开关今天在**——`new-worktree.ps1` 的 param 块逐字是：
  `[string] $Path`、`[string] $Branch`、`[string] $Detach`、`[string] $Base = 'origin/develop'`、
  `[string] $FromCheckout`、`[switch] $VerifyOnly`、`[switch] $NoHusky`、`[switch] $NoFetch`、
  `[string] $Reuse`、`[string] $Release`、`[string] $Pool`、`[string] $Integration = 'origin/integration'`
  （2026-11-29 核于 `ddb4fb24db`，抄自 `internal/tools/new-worktree.ps1:56-85`；2026-11-27 这里曾写着
  "池子没有 `-Reuse`/`-Release`/`-Pool` 这些开关"，那是那 7 笔合进来之前的读法）：
  `-Reuse <槽位> -Branch <branch> [-Base <ref>]` 领一个槽位（有 tracked 改动、或有未忽略的未跟踪文件就拒绝；
  然后 `git switch -C`、`git clean -fd`（从不 `-x`，忽略的构建产物要留着）、装设置文件、验推挡）；
  `-Release <槽位>` 还槽位（detach 到 `-Integration`，默认 `origin/integration`；分支由合并的那一方删，不在这里删）；
  `-Pool <dir>` 列出那个目录下的树：free（detached 且干净）/ busy、分支、干净与否、是否已并入 `-Integration`。
  不用开关的老办法仍然成立：领槽位 = **挑一棵 detached 且干净的树**，直接 `git -C <槽位> checkout -B <branch>`；还槽位 = `git -C <槽位> checkout --detach origin/integration`
  （分支由合并的那一方删，不在这里删）。「空闲」只认两条：`rev-parse --abbrev-ref HEAD` 是 `HEAD`、`status --porcelain` 为空。
· **要换一把 `flock` 锁就换路径**：宿主的 tree lock 按 checkout 路径的 `cksum` 建，同一棵树同时只许一条 run。
  换锁的合法办法是另开一棵（`-Path D:\Projects\Camel-wt\<新名字> -Branch <branch> -Base <sha>`，或 `git worktree add --detach <路径>`），
  跑完 `git worktree remove` + `git worktree prune`；**不要去动别人的树，也不要去动别人的锁。**
  **锁文件一律只 `cat`、不 `rm`**（2026-11-27 两次代价）：`cat` 出来的持有者 pid 会在你 `ps` 它之前就换人
  —— 第一次删时文件里已是 `pid=726230`（另一个 run 刚拿走），第二次 `cat` 到 `783448` 却仍按上一轮的 pid 验，
  两次都删掉了**活锁**（都按删前原字节恢复、持有者未受惊动，但那是运气）。持有者已死时留下的文件只是旧记录，
  `flock` 已自动放手，**它不挡下一条**：所以它既不需要你删，也轮不到你删 —— 只把 `cat` 与 `ps -p <当次 cat 的 pid>` 两条原文报给协调者。
· **建树只走一个入口**（槽位第一次建；池里没有空位时），不要手抄 `git worktree add`：
    pwsh -NoProfile -File internal/tools/new-worktree.ps1 `
      -Path D:\Projects\Camel-wt\<lane> -Branch <branch> -Base origin/develop
  它把两件 git-ignored 的事做成一步 —— `camel-gate.local.json` 与 `.husky/_` —— 建完拿空输入试跑一次钩子，
  **读到检查器自己的输出才算建好**。少了 `.husky/_` 时 git **不报错**：`core.hooksPath` 指向一个不存在的
  目录，这棵树推出去的每一次 push 都不跑任何钩子（记录校验、develop 锁、`check-process-traces` 全静默跳过）。
· **一棵树有没有守卫，读钩子的输出，不是看目录在不在**（`.husky/_/h` 按自己所在位置找 `.husky/pre-push`，
  目录在而链子断掉同样是「没有守卫」）：
    `git -C <树> hook run pre-push` 不许回 `cannot find a hook named pre-push`
    `new-worktree.ps1 -VerifyOnly -Path <树>` 拿空输入试跑，读不到检查器的行就是没守卫
  补装只跑 `npx husky`（或 `prepare` 里那条），**不许手写 `.husky/_` 里的文件**。
· **提交前的格式化只碰你这一笔改到的行**：钩子读暂存差异的区段，把它们当 `--lines` 传给 `clang-format`，
  没改的行一个字节不动；版本钉在 `.clang-format-version`（现在是 22）。机器上的 `clang-format` 主版本与钉子
  不同、或根本没装时，钩子**不改文件、只打一行**说明，提交照常走 —— 遇到这一行就读它、照常提交，
  **不要用 `--no-verify`**：绕过它等于同时绕过记录校验、`check-process-traces` 与文档引用检查。
· **任何钩子都不绕过**（`D-1130-239`）：不用 `--no-verify`，也不用别的"正当绕过"——不用 `git commit` 的子命令
  参数跳它、不用 `-n`、不临时改名或挪走 `.husky`、不把文件从暂存区摘出来再手工写提交。**钩子误拒就停下报协调者**
  （给三行：命令、钩子原文、改了哪些文件），**钩子归决策者修**。纯计划文件、纯 golden 也不特殊对待：
  「钩子报 No changes detected by git」是钩子自己的毛病，不是可以绕过的理由。
  树里的旧排版看着「不合格式」是正常的（它由多个版本排过），**不要为了整齐去整份格式化一个文件**。
· **清理只删自己那一个文件名，永不删目录**：`test/plans/probe/`、`test/cases/probe/` 里躺着别的车道的 tracked 计划。
  **这条已经付过两次代价**：第一次 `Remove-Item test/plans/probe -Recurse` 删掉 7 个；第二次把**两个目录一起**清，
  删掉 **106 个**（`test/cases/probe/` 81 + `test/plans/probe/` 25）。两次都靠 `git checkout -- <dir>` 恢复。
  **探针文件要放在自己名字的子目录里**（`test/cases/probe/<车道名>/`），删的时候只删那一层；
  删之前 `git status --porcelain <dir>` 看一眼。tracked 的东西删了会静默变成“别人的活没了”，
  而 `git status` 在你自己树上**仍然干净**——**照出它的唯一办法是 `[TREE]` 那行 “N paths were already uncommitted”
  与随后 `git status` 里的一片 ` D`**：`[TREE]` 一旦报“本来就脏”，先 `git status --porcelain | Select-String '^ D'`
  把删除逐条看一遍，再决定是恢复还是提交。
· **“未跟踪探针 N 个、已跟踪 0 行”是可以交回的状态**（2026-11-29，一条枝交回时报 `untracked 79`）：只要交回里写明
  `git status --porcelain -u no` = **0**、`-u all` = N、以及**按目录分组的原值**（`58 test\plans\probe` / `21 test\cases\probe`），
  并说明它们是只读探针、不进提交。**唯一不能交回的是“已跟踪的改动没提交”。** 别为了“看起来干净”去删那些目录。
```

## 7½. 交回

```
· **交回 = 本地提交在 `lane/<名字>` 上**，附 `git rev-parse HEAD` 与 `git log --oneline <base>..HEAD` 原文。
  车道分支**不推远端**（钩子会拒）；远端只收 `integration`、`develop`、`fsh-dev`，归档引用也只留本地。
· 交回必须带**对上次晋级红表的逐名比读数**：`plan_id` + 用例名逐条比，给出「红数、与哪一份表比、新增几条」，
  并把那条**判词行原样**贴出。判词行是相位读数的唯一来源：调 `camel-remote` 时**不许用管道把它滤掉**，
  要少噪音就 `Tee-Object` 存一份再看。
· 判据是「绿 = 没有新红」，不是「全绿」；车道自己的目标用例要真绿（§10）。
· **交回必须带「枝面读数」：在这条枝上跑 `node scripts/test.js --changed`**（决策者口径，2026-11-30 定）。
  基取 `origin/integration` 与本枝的 `merge-base`，**不要**用默认的 `origin/develop`：
  ```powershell
  $base = git merge-base origin/integration HEAD
  $env:CAMEL_TEST_BASE = $base
  node scripts/test.js --changed
  ```
  为什么要这一步：交回里那句「新增红 0」只覆盖 smoke 三只（`inspect.tok_snapshot` / `inspect.cst_snapshot` /
  `prl.runtime`）。**枝自己碰到的计划若不在枝上跑，合并车就是第一个跑它们的地方** —— 红在车里才冒出来，
  然后整车二分、剔枝、重排，座位一车一车地白跑；而「车里读到了、但是红的」本来在车道这一步就能看见。
  交回里贴：**命中的计划清单**（选择器输出了哪些计划）+ `[SUMMARY]` 原文 + 红名逐条 + 「新增红 0 / 新增几条」。
  **没有这份读数的交回不收、不排车**；红了**先修再排**，修不动就照实报红并说明判据（§9 五类）。
  合并车**不再读任何计划**：它只成批合入、把整批一次增量编译、跑守卫棘轮与静态检查、推送。
  所以这一步是**唯一的**读数，别指望有人在车里替你补。
· **交回前在枝上跑一次 `node scripts/guards.mjs`**：读到 `0 guard(s) above the baseline` 才交回。
  这道守卫**按整棵树数，不按 `--changed` 的选择面数** —— 同一个数从 383 涨到 399，可以是六个提交各自
  漏过的：每条车道只跑自己那份 `--changed`，谁都看不到它，直到有人跑整面。出现 `NEW FINDING` 就
  **修条目或修代码**，**不 `--update-baseline`**（改基线是一次决定，要有理由与出处）。
  合并位那两道是 `--mode batch --before <尖>`（只判这一批涨没涨）与 `--enforce`（任何一道超过基线即非零退出）。
· **读数在车道上，不在合并位上**：合并位只合、只编一次、只推，交接前你自己把读数做完 ——
  ① **换底到最近一次晋级之后的尖**（`git rebase <最新晋级的尖>`）；晋级表是红表的来源，读数基早于它，比较就没有意义；
  ② 在**自己的尖**上读 `node scripts/test.js --changed`（快层 + 这次改动相关的慢层；基就是上一条那个尖）；
  ③ 把这次读数与**最新晋级红表**逐名比（`plan_id` + 用例名）：报红数、与哪份表比、新增几条；新增不为 0 就先修或先照实报红；
  ④ 交回里写**一行** `Lane-Reading:` —— `Lane-Reading: <读数基 sha>; <命中的计划>; <红数>, 新增 0`。
     合并位把这一行原样带进合并提交；`scripts/hooks/pre-push` 只认这一行与 `camel-built` 编译记录，不再问 `camel-read/`。
· 交回后**两小时内**要进合并队列（协调者的责任）；没进按卡住处理 —— 卡住要报，不要等。
· **“前置已就绪”必须附尖端原文**（2026-11-27 一天内栽了两次）：凡交回里写“XX 已合入/已绿/基线没漂移”，
  必须附一句在**当前 `origin/integration` 上读到的原文**（`git log -1 --oneline`、`git grep -n <符号> origin/integration -- <路径>`、
  或该计划在尖端跑出的 `[SUMMARY]`）。没有这一句，“已就绪”不算数，协调者会当未就绪处理。
  两次实例：一次是两道车道报 `feat/modules 1967/120` 漂移，实测是树落后 55 笔；一次是“`core.shape` 已迁到 `facts::Kind`”，
  实测集成尖端仍是 `KindSpec<T>` ⇒ 整条效应链的开闸条件其实没满足。
· **基线口径按尖端重读，不按记忆**：计划数会因上游修红而变（2026-11-27 `modules.autodiff` 由 `277/15` 变 `288/4`，
  11 条被上游修掉）。交回里引用的每一个基线，要么附尖端读数，要么注明“引自上轮晋级表 <日期/名>”；两者都没有就重跑。
· **动了 `.cml`，AST 记录就是同一笔的事**：新增或修改任何 `.cml`（只改注释也算；`src/**`、`test/cases/**`、
  `docs/tutorial/examples/**` 下的都算）⇒ **必须在同一笔交回里重录 AST 记录**：`-Check ast-hashes` 的读数
  要从 `<N> stale` 变 `0 stale`，法子是三行「只读 → `-UpdateAstHashes` → 只读」，
  原文形状与四个词（`mismatch`/`missing`/`gone`/`stale`）的处置见 `internal/collab/merge-seat.md`
  的「每批带新 `.cml` 时：先合、再复录、复检、最后才编」一节。
  **合并车不替车道重录** —— 它会因为这把整层退回，那一退就是一次白跑的整层读数。
· **给用例改名/搬家，同一笔记进 `test/selection/moved-entries.json`**（2026-11-30 定）：晋级会把"上一次读数里
  有、这一次里没有"的用例当成**缺席**报失败；有旧名→新名映射的按新名找，仍在树里只是离开这一层
  （fast→slow/perf/stress）的记"离开本层"，树里真没了的才要 `--accept-missing`。所以**改名那一笔必须同时**
  写一行映射（旧 `plan_id/用例名` → 新名），否则下一次晋级会在这个闸上停下来，白跑一轮整层。
  只靠 `--accept-missing` 补，只是把摩擦推给每一个读这张表的人。
· **名字不是事实：一个名字在写进任何地方之前要过三关**（三次真实拦截：`edits.cml`——盘上是 `linear.cml`；
  `r14`——盘上只有 JIT 帧寄存器；一行号写法——检查器判它 "is a line shorthand"）：
  ① **盘上有没有** —— `git grep` 那个名字，0 命中就别用；
  ② **盘上的是不是我说的那件** —— `git show <sha>:<path>` 读原文，别凭记忆；
  ③ **我写出去的新名字会不会指向别处** —— 把自己新造的词再 `grep` 一遍。
· **交回前跑这三条只读检查**（它们不在车道自己的 fast 跑里，没人替你跑）：
  `node scripts/diagnostics-catalog.mjs --verify-doc`（`docs/diagnostics.md` 是否还是 `src/kernel/diagnostics/registry.tsv` 的生成结果）
  `node scripts/reports-index.mjs --check`（`internal/reports/README.md` 是否还列全了目录；全仓库零调用）
  `node scripts/coverage-table.mjs --check`（`test/selection/coverage-table.json` 是否还对得上 `test/plan-selection.json`；全仓库零调用）
  **三条都必须 rc 0**；哪条红，就在**同一笔**交回里重生成或改对（重生成按「只读 → 重生成 → 再只读」三步）。
  若某条在**你动手之前**就红（在 `origin/integration` 上能复现），那是基线红：报出来，别用自己的交回替它背账 ——
  记录跟着引起它的那一笔走，生成件那一步归合并位。
· **交回前在**自己的树**上跑一遍句子痕迹检查**（`D-1130-134`）：合并车的闸门 `check-process-traces` 会拒掉
  "注释或 `desc` 里写了**车道名、带日期的裁定、派工号、可解析的哈希、主机名**"的枝。今夜它连拦了 5–6 条
  （`/// (lane/block-identity-by-content), not this cut …` 是**车道名**、`* rows of 2026-11-30 …` 是**日期** ——
  两次都拦得对，规则不为吞吐收窄）。省时间的办法在车道这一侧：交回前跑
  `node scripts/check-process-traces.mjs --root <你的树> --range <基>..HEAD`
  （`--root` **必填、不吃 cwd**；只用 node、秒级），红了就当场把那行改成"只讲事实与理由"的说法
  （例：把 `(lane/block-identity-by-content), not this cut: here the shape is refused by name` 改成
  `this cut does not shape it: the shape is refused by name`）**再交**，别等合并车退回来。
  **公共树（`scripts/`、`src/` 这些树内工具与代码）的注释里不写 `internal/reports/`、`internal/plans/`、
  `internal/reviews/`、`internal/questions/`、`internal/archive/` 这类交接目录路径**：`check-process-traces` 的
  `handoverAlternative` 把这些路径当成"从公共树指向交接目录的指针"，写它就是痕迹（2026-12-06 实测：一条车道在
  `scripts/promote.mjs` 头注释里写"写进 `internal/reports`"，那笔被拒；改成"the reports directory"就过）。
  **提交钩子绿 ≠ ranged 检查绿**：钩子只看这一次推送的那一笔，`--range` 看整段；改完注释要**按 ranged 复跑一遍**再交。
· **只改文字，怎么证明没改行为**（注释与 `desc` 也是判据的一部分：它决定下一个人重不重推一遍，所以改它要能证明"只改了话"）：
  ① `git diff --numstat` **逐行全是注释/文字行**（`#`、`//`、`/* */`、`desc = "…"`），没有一行代码；
  ② 受影响的选择器/解析器各跑一次**改前、改后**，报**条目数 + 名单逐名 0 差异**（不是只报条数）；
     有条件再报**内容摘要相同**（`--list-cases` 输出存两份、各算 sha256 —— 这才是"名单没变"的硬证据）；
  ③ `check-process-traces --range <base>..HEAD` 与 `check-doc-links --all` 干净：改的是文字，两道都要过。
· **计划注释的两种口气**：写**条件与理由**（"需要 loop 的前向变换；`REINTERP … skip=loop` 就是成员缺失的读数"），
  不写**日期、派工号、可解析的裸哈希、枝名**（`check-process-traces` 的句子痕迹判据）；
  **"解释缺口为什么存在"的注释要留** —— 它是账面解释，只在缺口兑现时改它。
```

## 7¾. 换底的四个时机

```
换底 = 把 integration 接上来，**不把 integration 合进你的分支**；但**用 `rebase` 还是 `merge` 取决于这条分支推没推过**（2026-11-27 一条车道
按仓库规矩纠正了协调者的说法）：`agents/branching.md:9` “do not fast-forward, **rebase shared history** or force-push shared branches”、
`:42` “Synchronize by **merging** `origin/develop` into the lane, **never by rebasing a pushed lane**”
  · **没推过的车道分支** ⇒ `git rebase origin/integration`（历史干净、`range-diff` 好看）
  · **推过的分支**（gate/staging 推过的）⇒ `git merge origin/integration`，产生一笔 “Merge origin/integration (…) into lane/<名字>”
  · 不确定推没推过 ⇒ 按 `merge` 做（它不会错）；反过来做错就是重写共享历史
四处必须换：
  ① 交回之前（即使只是报进度）
  ② 插件点名你落后超过 100 笔时，当轮换
  ③ 暂停之前
  ④ 恢复之后再换一次
换底后原有读数不算数：在新尖端上重测，交回里写明「读数是在哪个尖端上量的」。
**一条踩过的坑**：`git fetch origin integration` 只写 `FETCH_HEAD`，**不动 `refs/remotes/origin/integration`**；
之后拿 `origin/integration` 核“某笔是不是已进去”会得到**反结论**（2026-11-27 一条车道因此报「我的改动被回退了」，
实际是它本地的远程追踪 ref 落后 40 多笔）。一律 `git fetch origin`（无 refspec），
并先打印 `git log -1 --format=%h origin/integration` 的 sha 再动手。
**换底之后必须对账：`range-diff` 一遍，并把被跳过的笔逐个核到内容层**（2026-11-30，一晚两次）。
`git rebase` 会**静默丢笔**：判"这一笔已经在上游"用的是 patch 等价，**不看内容在不在尖上**。两次实例：
```
cc-forward-backward   `git rebase origin/integration` 只排 14 笔（应 15）：`e9cf92839e`（CC 反向主用例，
                      270 行）被判"已在上游"直接不排，而 integration 里根本没有 `test/cases/modules/onnx/cc/`
                      ⇒ 换 `git rebase --reapply-cherry-picks origin/integration` 重来，15 笔全排，两百多行捡回
jit-exec-onto-invoke  同款；补救靠 `git range-diff <旧基底>..<旧尖> <新基底>..<新尖>`
```
⇒ 交回里必须有两行：`range-diff` 的统计（`= / ! / < / >` 各几笔），以及**每一笔 `<` 的逐条证据**
（"那笔改的文件，其新增行在尖上是 100%、缺口只有被后续笔重写的 `desc` 行"这种，要写出来）；
只写"换底成功"不算数，**"git 说等价"不是证据**。纯生成物（`coverage-table.json`、
`internal/reports/README.md`）被跳过是正常的，写一句"生成物，合并位重生成"即可。
**换底前先断言当前枝**：`git checkout <枝>` 在枝被别的 worktree 占用时**静默失败**，随后的 `rebase`
会落到当时签出的枝上（2026-11-30 一晚把三次 rebase 打到了 `jit` 那条枝上）。开头一律：
`test "$(git rev-parse --abbrev-ref HEAD)" = "<你的枝>" || { echo STOPPED; exit 2; }`。
**被唤起续做时，第一件事是重读本 skill**，再 `git log --oneline -5` 认自己的位置。
**你的 `git fetch` 可能根本取不到远端（2026-11-27 实测）**：`origin` 是 SSH（`git@github.com:…`），而机器上的代理只配给
HTTP(S)（`http.proxy=127.0.0.1:7890`），SSH 走 `ssh.github.com:443` 直连会 `Connection timed out`（握手前就失败，
`git` 后面那两行 “correct access rights / repository exists” 只是它的通用提示，**不是凭据被拒**）。
⇒ 这**不影响**换底：所有工作树与主检出共享同一个 `.git`，refs 是共享的，协调者的 fetch 会把它更新。
⇒ 所以你的做法只有一条：**不 fetch、不推远端**；换底前 `git rev-parse origin/integration` 与协调者报的 sha
**逐字符比对**，相同才 `rebase`，不同就**停下问**，不许默认自己那份是新的。
**不许用 `Select-Object -Last N` 截一条命令的输出去读错误**（2026-11-27 一条车道因此把 `fetch` 失败的**第一行**丢掉，
把“TCP 超时”报成了“凭据被拒”，差点被当成权限问题去修）：要截就 `Tee-Object` 存全文再读尾巴。
```

## 7⅞. 三个对账口径（2026-11-30 一夜误判四次才写下来）

```
【① `<` 不是"已进尖"，是"新序列里没有这一笔"，成因有三种】
  (a) 内容已在尖上（真"已进"）→ 用 `git merge-base --is-ancestor` 加逐行 `git grep -F` 回答；
  (b) 被重写成新 sha（把两串一起比时显示 `<` 与 `>` 配对，`=` 那行才是结论）；
  (c) 真丢了 → 补回来，单独一笔。
  误判实例：`4596d89bf2` 被盘点读成"已进尖"，其实是**换底前的旧 sha、已不被任何枝包含**：尖上逐行命中 **0**、
  枝上 **16**，换底后同一笔叫 `16357068a7`。判据只有一条：**按 patch-id 与内容回答，不许一律读成"已进"**。
【② "新增红"这个词的许可证是"干净尖上跑同一计划"】
  先在同一 commit 的**干净尖**（`D:\Temp\<名字> @ <integration 尖>`）上跑那条计划，再在枝尖上跑；两行 `[SUMMARY]`
  都贴出来。没有"干净尖 5/5"那一行，就既不许把 integration 早已红的用例算到自己头上，也不许把枝带出来的红说成"既有"。
  实例：`var_read_before_region` 干净尖 5/5、枝尖 3/2 ⇒ 两条是这个枝带出来的，最终定位到 `intervalSpace` 分支。
【③ 逐名比之前先把红表读全】
  `git show origin/integration:internal/reports/<那张表>` 全文读出来再比。实例：有人按两行比四行的
  `2026-11-30-promotion-93-reds.tsv`，把 `sec2_log` 与 `stated_mean_axis…` 报成"不在表里"。`pg94` 的红表只在
  `d11e4cdfa1` 上（3 行），引用时要写明它不在 integration 上。
```

## 8. 报告格式（≤12 行，跑完报、等点名）

```
① 你被问到的那件事的读数（**必答项放第一行**）
② 改了什么（文件+函数逐条）
③ 改后读数
④ 计划 `[SUMMARY]` + **真退出码**（逐项写，不要只给合计）
⑤ 阳性对照：证明你没有顺手放宽别的东西的那一格
⑥ 提交 sha + `git diff --numstat`
⑦ 卡在哪（**含「这件事不存在」这类结论**）
```
```
· 数字带四样：哪个群体、哪个时刻、哪个来源、哪个前提。
· **两个不同树上的 `[SUMMARY]` 永远不许相加。**
· `skip`、`known`、`fail`、`pass`、`total` 分开写；`skip` 不等于 `pass`。
· 判据写进提交时用技术语言（§4）。
```

## 9. 判据分五类（派工会点名哪一类）

| 类 | 形状 | 关键句 |
|---|---|---|
| **A 之前/之后** | 同一程序、同一命令，改前一个数、改后另一个数 | 「两个都要报」 |
| **B 问到了没** | 判据是「这件事被问过」，不是「它被拒了」 | **「问到了、然后通过」是正确结果** |
| **C 阴性/阳性对照** | 一个该通过、一个该拒，读数必须**不同** | 「两者读数一样 ⇒ 你什么也没加」 |
| **D 复现优先** | 第一步确认那件事真的存在，复现不出就**撤回这一格** | **「复现不出比修好更值钱」** |
| **E 位置不变** | 结构改动的判据是位置/顺序没动 | 「节点消失**且**位置不变」 |

**D 类必须写在第一句。**

**A 类的「改前」没取到怎么办（会真的发生：先改后跑）**：不要撤提交、也不要拿“我判断是既有红”顶上 ——
**只回退那一个文件**补读数，树其余部分不动：
```
git rev-parse HEAD                        # 记下当前提交与原文件的改前提交
git checkout <改前提交> -- <那一个文件>
跑那条计划，贴 [SUMMARY] 与失败的原文行
git checkout HEAD -- <那一个文件>          # 恢复，git status --porcelain 必须回到空
```
两行并列写“改前 / 改后”；若改后多的红在改前就有 ⇒ 与这笔无关；若改前是绿的 ⇒ 这笔要重做。
（改动跨几个文件时是同一手法，见 §7 那条“要「改前读数」而仓库不许建额外工作树时”——那里是它的唯一一份，
不要在这里再写一遍。）

## 10. 「绿」有两种口径，别混用

> **红表上的条目名是“测试项”，第一行失败文本才是“测量对象”。** 两者不一致时，先看第一行，再决定改什么。
> 实例：`Unexpected ':'`（解析错，不是容量）、`unmeasurable`（没有对象可测，不是断言不成立）、
> “草稿句柄没有权限”（对象状态，不是图的事实）、`refused` 量级差（两边跑的不是同一批程序）。
> **先修测试，不要改期望**；判不出类型就写着“待解释的差”，不要写成“仪器态”。

> **“静态规则 0 命中”要区分两种 0**：一种是文件干净，一种是**规则看不见这种写法**
> （模板洞 `func f{i}(...)` 对要求字面名字的规则永远是 0 命中；生成器输出只有跑一次才露）。
> 区分办法只有一个：**让被测对象真的跑一次**。

> **瘦身/拆头的收益口径**：收益 ≈ **这一族声明自身的改动次数** × (原重编单元 − 拆后单元)，
> 不是“头文件改动次数 × 单元数”。前者用 `git log -S<该族符号> -- <头>`（并滤 merge）量，
> 后者会被路径搬迁这类改动抬高。**冷族拆出来结构上仍然对，但当期回报是 0 —— 照实写 0，别凑数。**

> **红表看不出病史**：一条红可能是「这两天被改坏的」（回归），也可能是「慢层长期欠账」——两者在红表里长得一模一样。
> 动手前先查这条用例的历史（`internal/reports/*-the-slow-layer-population.tsv` 这类 census，或 `git log` 该用例）。
> 回归要**找到那一笔**并说清它把什么改成了什么；欠账要先判“它原来绿过没有”。

> **改了「诊断往哪一路走 / 诊断怎么渲染 / 什么算一次故障」的代码，会红在“该报的错没报、程序跑出了值”上**——
> 那是静默的错误结果，红表上离你很远。**这件事不靠你记**：`test/plan-selection.json` 里有一条文件规则，
> 把 `src/kernel/core/error/`、`src/kernel/execute/`、`src/tools/camel-cli/`、`src/stdlib/std/nvm/`、
> `src/stdlib/std/fvm/` 映射到 `feat/compile/diag_render`、`feat/compile/diag_options`、`feat/linear/runtime_negative`
> ⇒ `node scripts/test.js --changed` 会自动带上它们。**若你改了这些路径而 `--changed` 没选上那三份计划，
> 那是那条规则漏了，先补规则、再干活。**

```
· **车道自己的活**：目标用例要**真绿** —— 那条断言从红变 PASS。
  「它没有变红」不是完成，只有「它变绿了」才是。
· **整层比对（合并闸门的口径）**：**绿 = 没有新红**。空集的差比相等的总数强；
  不要拿子集总数和整层总数比；比对按 `plan_id` + 用例名，逐名比。
· 说「绿了」时讲清是哪一种，否则同一句话在两种口径下差得很远。
```

> **有第三种“绿”是假绿：扫“新增行”的断言会随 HEAD 变答案。** `selfchecks.push_trace_range` 这类检查扫的是
> **这次 push 新增的注释行**；HEAD 本身已经在远端时，新增集为空，它必然报 `no trace in the lines added by 0` ——
> 那是**假红**，与你的改动无关（2026-11-27 一条车道为它想回退 16 处注释，复验两轮才发现）。规矩：**单跑这类断言前
> 先确认 HEAD 是未推送的枝头**；跑出红而内容没动时，先换 HEAD 状态复跑一次，再谈是不是你造成的。
> 镜像的一条是**假绿**：`-Check` 或 `BUILD_EXIT=0` 只说明“跑了/编过了”，不说明模块装好了
> （2026-11-27 一次 `BUILD_EXIT=0` 而整层 140 红：模块缺一个 `import` 就整片装不上）。
> ⇒ **每次交回同时给 `BUILD_EXIT` 与计划 `[SUMMARY]`**，两个都读得过才算绿。

> **还有一条“转绿”不是修复，是过渡重钉**：用例的断言被改钉到**新的拒绝文本或新的位置**，而它断言的那条**前提已被撤回**。
> 它从红表里消失，缺陷还在 —— 只是这张表不再量它了。
> 实例：`D-1128-39` 撤回了 “a Loop carries a state whose shape is the same on every round”（ONNX 的 `Loop`
> **可以**携带 sequence 或长度逐轮变化的张量，只是这个导出器还不会降 —— 实现缺口，不是表达力边界）；
> `modules.onnx.export_loop_carried_array_field` 在 72 表里“转绿”、73 表里**仍然没有它**（73 的 record 写明
> “export_loop_carried_array_field stayed green, so the seventy-second reading's one green was not a one-off”），
> 实际是 `ba4d1ec233` 把 `expect_diagnostic_column` 从 `81` 改钉到 `9`，而 `verify_script` 断言的仍是那句已撤回的前提。按 `D-1128-52`
> 它要改成正向用例，降级落地前照旧红。
> ⇒ **交回里不许把它写成“修复”**：写“过渡（钉位置 / 钉文本，前提待撤回方向落地）”或“仍红”。
> 一句判据：**这次改动有没有让用例开始检查一件仍然成立的事？** 没有 ⇒ 那是过渡，不是修复。

> **二分一个“运行结果”类谓词时，每个判据点有三种结果，不是两种：真 / 假 / 崩。** 中间提交可能根本跑不起来
> （2026-11-27 一条车道在 `8749ac78c0` 上量到 `expected exit 0, got signal SIGABRT`、`std::jgir did not print JSON` ——
> 那是它所在侧枝还没补齐，不是“哈希对不上”）。**崩记成 skip，不记成假** —— 这正是 `git bisect skip` 存在的原因；
> 把崩当假会把真端判错一整段。每点交回三列：`<sha> 真/假/崩` + 耗时。顺带查一句它是否在**第一父链**上
> （`git rev-list --first-parent --count <sha>..origin/integration`）：不在第一父链，崩就完全说得通。

> **二分之前先“量形状”再“跑运行”**：把判据化简成“哪些输入进了这个值”，再按“改这些输入的文件”收窄提交集，
> 能把几千笔压到十几笔（2026-11-27 一条车道先把归一化哈希的输入量清：进哈希的是整份 jgir 字节、只有源路径与旧模块名被归一化，
> 于是 6599 笔 → 13 笔）。**先量再跑，比先跑再量便宜一个数量级。**

> **找“某个侧枝提交经哪次 merge 进入主线”，不能用 `--first-parent --reverse <sha>..<tip> | head -1`**（它给的是
> “第一个不再包含它的第一父母提交”，未必是 merge 本身）；用
> `git rev-list --merges --ancestry-path --reverse <sha>..<tip> | head -1`，那才是**入口 merge**。
> 拿到入口 merge 后判据点是“第一父链上的 merge”（每个 merge 都是完整树、可运行），**不是侧枝中途提交**。
> 若 `入口merge^1` 为真、`入口merge` 为假 ⇒ 变化就在这次 merge 里，逐笔看它带的实质提交（`git show --stat`，静态判），
> 别去检出那些候选提交——它们在侧枝上是中途态，可能跑不起来。

## 11. 这几条是读数语义，不是风格

```
· 「读不到 ≠ 没变化」。读不到就报读不到。
· **否定一条缺陷的读数，必须在它原来失败的条件下读**（2026-12-01，`prl` 错数）：并发或 GC 的正确性读数
  写明开没开 `--gc-check poison`、线程宽度、用的哪个程序。不开 poison 的 4380 次全对，否定不了开 poison
  才露出的跨安全点裸指针——按原条件复跑，默认宽度 26/120 错或崩。条件不同的读数只能写"在条件 X 下没复现"。
· **读数对着冻结的产物、整层串行读**：从别人正在重建的产物目录读会得到假红；高负载下并发跑整层也会。
  读数页写明产物 revision、`dirty`、`-Jobs` 与起止负载。
· **量具的三态里，「不知道」不许归到「通过」**：前置探针能答「有」、能答「没有」，还会答第三种——**读不到**
  （命令没跑起来、样例没走到被测路径、标志的措辞变了）。第三态必须 exit 非零、让用例**跳过**，并把读到的原文写进理由；
  把「没读到那条标志」当成「就是有」，整片用例就带着坏量具跑成红，而红表上只看得出用例红了、看不出量具坏了。
  例：`have-native-jit.mjs` 拿一次 `-v hello.cml` 打不打那条告警当答案，无 codegen 的构建对那个样例一句话都不说 ⇒ 被判成「有」。
  同理：探针只用**一个样例**回答时，先问一句「这个样例会不会走到那条路径上」。
· 量的那棵与要改的那棵不是同一棵时，读数无效。
· **合并两套“位置”之前，先确认两边数的是同一张图的形参**（2026-11-27 一条值特化车道踩过）：
  副本上的形参下标与根上的形参下标不是一套索引。把副本的位置当根的位置去合并绑定，会把绑定安到错的形参上，
  报出来却是 `internal error: … FUNC node 3 passing 0 arguments and 0 'with' arguments to 'walk$spec10', which takes 1`——
  **错误信息指向的是签名不匹配，真因是键建在了另一张图上**。做法：先把副本上的位置按**同一个节点**翻成根上的位置，
  再用根的坐标建键、建副本（`formalIndexInGraph`）。同一条教训的另一面：**键要落在哪张图上，比键长什么样更要紧**。
· 内部错误是编译器在承认自己不懂 —— 别把它当噪声，也别当成用例过期。
· 一条永远不会失败的断言不是检查，是装饰：**新加的守卫要先被看见变红**。
· 两个数不一样 ≠ 有一个是错的。
· 「读不到」还有一形：**读到的是上一次的值**。固定路径取回的文件、按路径缓存的报告，都会把上一轮的结果端到你面前；
  取回物按运行/提交命名，并把它的路径打进输出、让计划断言这一行，才算同源。
· 身份与文本分开看：**识别按 id，命名按文本**。凡是「要从名字的拼写推出另一个身份」的都是缺陷；
  凡是「要把身份交给一个只收文本的接口」的都是命名处，必须留 —— 判据看它交出去的是身份还是文本，不看调用点长什么样。
  **形参是文本的辅助函数内部比较也算在内**（`f(const std::string_view uri)` 里 `uri == "…"`），但要分两半判：
  由节点调用、那段文本就是节点身份 ⇒ **该改**（把 id 传进去）；它是查表/降级链的一环、手上只有文本 ⇒ **半张真相**
  （需要结构化查表口，跨内核，别自己造）。按调用点 grep 会漏掉这一类 —— 要按**形参类型**去找，报“该改 N 处”时说明这个数是怎么数出来的。
· **改代码用 `edit` 一处一次，不要用字符串批量替换**：批量替换**没有“没命中”的报错**，静默不命中而你已经在跑下一步，
  是最难发现的状态（今天一次批量替换没生效、文件却已被写过，长度变了但内容没变 ⇒ 状态不可信）。
  已经写过就立即 `git checkout HEAD -- <file>` 还原，再核 `git status --porcelain` 为空；改完用 `git grep -c <旧文本>` 看数**从几减到几**。
· **报错的属性不是病因**：`graph.permissions` 报“句柄不指向任何节点”，真正的错在更上游那次“边替换边比较”——
  报错点只是第一个碰到失效句柄的地方。定位先从报错往上追一跳，别在报错那一行上改。
· **在 GCT 的 LINK 节点上读 `name()` 会 SIGSEGV**（2026-11-27 `lane-editview-commit` 两次崩都是探针自己的错，不是判据）：
  探针先判 `type()` 再读 `name()`，**只在 `DREF` 上读**；`name<args>(…)` 的 callee 在 `WITH` 子节点里，
  只扫直接子节点会**一条不响**（看着像“这条路没进”，其实是探针没命中）。探针打完 `reset --hard`，
  并核 `git grep '<标记>'` = 0 才交回。
· **`--block-limit` 管的是“预留”，不是“在用”**：`room = limit − reserved`，而 `[camel] blocks: peak=` 记的是**在用**。
  两者不是同一口径 —— 2026-11-27 那晚 `limit=3808` 时“在用只有 3767.1 MB、还剩 40.9 MB，却拒了一个 9.0 MB 的分配”，
  就是这条口径差的直接证据（拒绝与“在用”无关）。**拿阶梯探针读出来的数，是“跑得完的最小 limit”，不是峰值用量**；
  要峰值就用 `[camel] blocks: peak=`。块空间的段宽也**不是固定值**（`growable.cpp:103-121`：从 8 MB 起、按 `reserved` 翻倍、
  上限 `maxSegmentBytes = 256 MB`，最后被 `room` 截断）⇒ **两档 limit 之差不能当成“段对齐开销”**。
· **推断要当场标成推断，并且标出它在哪一层**：一条报告里“读数 / 机制 / 注明为推断的猜测”必须分开写。
  2026-11-27 一页报告把“3840 − 3775.9 = 64.1 MB 是段对齐”写成了事实，随后的更正说明它是推断且不成立 ——
  同一页里混着这两层，读者没法知道哪句可以复算。改法是三层并列，机制那句附上 `文件:行` 让读者自己核。
· **按需跑的量具不需要 Debug 构建**：`--tier debug` 确实要 `out/debug` 的 Debug 二进制（没有会 exit 2 并提示构建命令），
  但**不传 `-Tier` 的显式文件目标会整份跑、用 Release 二进制** ⇒ 把探针挪到 `tier = "debug"` 只表示“不进任何层”，
  不表示“必须为它建一棵 Debug”。
· **重录金标一律带 `-Entry`**：`camel-remote.ps1 -UpdateGolden -Entry <名字>[,<名字>…]`（名字或 `计划id/名字`，
  可用 `*` 通配）；只有选中的条目会跑、会写金标，**名字一个都没对上就退出 2**。不给 `-Entry` 仍是整份计划重录 ——
  那会把同计划里别人的快照一起重写（`cse_written_variable.dot` 就是这么被“顺手”改掉的）。
  重录前先判“这份计划是否整份绿”：**计划还在报错时录，会把诊断或空图写进金标**。
  录后 `git status --porcelain` 只许出现你点名的那几份；多出来的 `git checkout HEAD -- <file>` 还原。
```
**读数里出现密钥先隐去**：任何 `sk-` 开头的值、`-e KEY=…`、`--token`、`api_key`、密码，贴 `ps`/命令行/环境变量原文时一律先遮成 `sk-[已隐去]` / `KEY=[已隐去]` 再报。**一次没遮，等于把密钥写进通道日志与仓库历史**；进程参数在同机任何用户 `ps` 都看得到，它本来就已经泄露过一遍。
· **判一条“新红要不要修”之前，先看它在 `origin/integration` 尖端还在不在。**一条 `git grep` 就够：表里的红对应 `065bfb1690`，活可能早已由别的车道做完并合进 integration。**表没错、活已有人干完** ≠ 看旧表；**“它在自己基上还红、在尖端已绿”= 已被别人做掉**，两者不一致就别开工。
· **`camel-remote` 打了 `0 changed file(s)` / `measuring: the commit alone (no tracked change)` ⇒ 它测的是已提交的树，不是工作树。**改完立刻起跑（实测 3 秒内）测到的是旧内容。规程：**在拷贝上改完 → 提交 → 再跑**；看 `[provenance] tip` 是不是刚提交的 sha，不是就作废重跑。
· **`job_kill` 只收本地包装进程；远端 `/tmp/camel-remote-<tree>-<jobid>-<stamp>/run.sh` 会继续跑，并一直持着 checkout 的 flock。**下次 run 报 `exit 4 no slot on this checkout within 1800 s` ⇒ 那是"没读到"，不是红。收尾要按**远端 run 目录名**找 PID 一并收，不只看本地 job 状态。
· **`-SlotWaitSeconds` 只影响时间敏感分支（`camel-remote.ps1:2892` 一带）；普通槽位是硬编码 `flock -w 1800`（`:2578`）。**传个大数不会延长等待，实际仍是 1800 s 后 `exit 4`。排不上槽位时：① 换 `-Path`（新 checkout = 换锁换 token）② 确认锁已空后用同一棵树另起 lane 名（宿主 token 按 lane 名分）。**`[load]` 高于 75 就别起**，白等一轮就是 1800 s。
· **`pre-push` 只接受“在 integration 上逐条 `--no-ff` 合车道”这一种到达方式**：把 `origin/integration` 合进自己的合并批次再推会被拒（原文：`redo it with scripts/merge-batch.mjs, or git checkout -B tmp origin/integration; git merge --no-ff <lane>.`）。远端前进了，唯一办法是 `reset --hard` + 逐条重做；重做加重新编译约 6–20 s（撞上 header 重建才几百秒）。**协调者推文档会让合并位的批次作废，所以推送要按“窗口”来：合并位说“起批”之前/之后各推一次，别在它起批中途推。**
· **`camel-remote` 的锁与令牌按“远程目录名”取**（`$Path = Resolve-Path`、`$name = Split-Path -Leaf $Path`、`tree_key = cksum($HOME/camel-work/$name)`）⇒ **“换 `-Path` 换锁”只在 leaf 名真的不同时成立**；junction、相对路径、尾斜杠都会被 `Resolve-Path` 折叠回同一棵。要换锁必须有一棵真 checkout、leaf 名不同、且含要测的那个提交。**但先别急着换树**：上一跑的锁会随它的 `RUN_EXIT` 释放，同一棵树再起一次往往直接取到（实测多次）。
· **一条“期望四条全错”的红，可能是第三类：用例脚手架踩在还没落地的特性上。**判法：把用例里**与这条断言无关的脚手架**换成一个能过的写法（临时副本，仓库文件不动）再跑一次 —— 若钉住的四样（诊断名/位置/类型/签名）随后**一个不差地出现**，说明期望是对的、只是被前面那一行挡住了。这时修的是脚手架那一行，**期望值一个字都不改**。⇒ 这类红既不是缺陷、也不是记录过期；派工时先问“它前面有没有一行依赖未落地特性”。
· **`-E short`（以及默认的短格式）诊断行带文件名与列**：`(case)…/x.cml:4:16: [Error]: …` ⇒ 看到计划里只有 `.cml:4:` 这种钉子时，那是**钉子写得弱**（钉不到文件、钉不到列，换另一个 `.cml:4:` 一样能过），**不是 normalizer 抹的**。判这一类问题前先直跑一次看原始行，别先怪归一化。**`exit 4` 的第一反应也不是换树：先查锁是不是自己的旧 run**（按 `/tmp/camel-remote-<tree>-<jobid>-<stamp>` 找 PID）。
· **判“基上缺不缺它”，`grep` 只答“代码在不在”，还要问“这条路在本次程序里会不会被执行”。**例：`exportOperatorOverloads` 基上就有，但它只为“本次构建的模块”跑，对 `.cmo` 载入的模块永远不跑 ⇒ **存在 ≠ 会走**。把“最接近做完”翻成“没通”的，常常就是这一步。
· **派“验证某分支能不能合”之前，先查记录里有没有已经判过它**：`git grep <分支名或那笔 sha>` + 看 `internal/questions/` 与 `internal/backlog.md`。今晚两次漏过这一层：一次是判“要不要做”的活其实早已由另一笔提交做完（`CAMEL_MM_BLOCK_TRACE`），一次是判“能不能合”的活其实早就写在问题页里“不进合并队列”。**判据若在记录里已经定了，读数再多也改不了判词 —— 先查记录，再排 run。**
· **诊断顺序：两股流合流后 = 发射顺序（编译期诊断先写、执行期故障后写），不是源码位置顺序。**判一条"索引钉错"的红，别只看"哪句更像规范"：在 `test/plans/**` 里找**同族且两类诊断共存**的绿用例——若它钉的是"语义在前"，那就是现行规矩，红的那条是记录没跟上合流；只有"一条诊断"的绿用例（如 `length === 1`）不涉及共存，**不能当证据**。
· **`exit 4` 的第一件事：看树锁的持有者是不是自己某次"本地已拿到 `[SUMMARY]`、远端还活着"的 run。**例：`/tmp/camel-remote-<tree>-<jobid>-<stamp>/run.sh`（形如 `bash run.sh → timeout → node` 卡住 40 分钟）仍占着树锁与一个 token ⇒ 按 PID 整棵收掉，锁立刻空、排队的 run 当场开工。**不是换树、不是加 `-SlotWaitSeconds`。**只动 scratch 名字里带自己树名的那棵。
· **一棵工作树只归一条车道**：两车道同树会互相 `checkout`、把对方的分支指针顶回去。实例：`console2` 上 `lane/plan-spelling-2` 与 `lane/gen-artifacts` 撞车，前者提交后分支指针回到 base、一条 run 量的是没改动的树（读数作废）。发现被顶掉的处置：**`git reflog` 看是谁的 checkout** → 把它钉回自己的分支 → 我的分支 `reset` 回原 base → `cherry-pick` 我的提交；**结果当“崩中受损”对待**（同一笔结论要重新取读数，不复用旧的）。开工前先确认 `git worktree list` 里你那个路径上挂的就是你的分支。
· **`[INFO] test scratch kept: …/tmp/test/run-<id>` 不是失败产物的位置**：那个目录只有空目录骨架（0 个文件）。真正的 per-case 产物在 **`test/results/log/<run id>/fail/<plan>/<test>/`**（`meta.json` + `output.txt` + `stderr.txt` + `stdout.txt`，部分另有 `verify_*`）。要把某一轮的失败产物取回来做逐条对照，按 **run id** 去 `test/results/log/` 取，别去 scratch。
· **在 PowerShell 里改文件用绝对路径**：`[System.IO.File]::ReadAllText("x.md")` 里的相对路径按**进程当前目录**解析，不是按 `cd` 之后的目录解析 —— 在文档工作树里 `cd` 后仍会读到主检出。本会话因此把一处改动错写进负责人的主检出（已 `git restore` 还原）。规则：读写的每个路径都写绝对路径；改完用 `git status` 在**目标树**里核一遍只有预期文件。
· **日志只写文件、事后再 grep，不在管道里截断**：`... | Select-Object -First N` 会让 PowerShell 提前结束上游，把 `camel-remote` 中途掐断、**没有 `[SUMMARY]`**，这轮读数就作废。要短看输出，先落盘再检索。
· **“回退到 base”要看这份用例是被拒绝的、还是要被执行的**：负例（`parse/**` 那类词法/语法拒绝）回退到 base 是修记录；**会被执行的用例**（`compile/**` 里要跑起来的）回退到 base 等于把旧写法配新内核 —— 会成批红。迁移类的活，可执行用例要按新写法重改，只有真正调用某个导入符号的文件才补 import（注释/字符串里的同名文字不算）。
· **批在飞的时候不推文档**：合并位起批时会报“起批，远端钉在 X”。从那一刻到“批完”之间，`origin/integration` 只能由合并位写；此时从文档工作树推一格会让它的合并提交变成 non-fast-forward。**协调者的文档提交要等“批完”之后再推**，或先问一句批是否在飞。
· **上下文将尽时先写交接卡，再停**（`D-1128-17`）：不要硬撑到“改了一半、读数交不上”。卡落 `internal/collab/<任务号>-<题名>.md`，四节固定：① **当前一步**（做到哪、下一步是什么）② **读数**（已取到的原文，带 `[provenance] tip` 与 `binary built`）③ **下一步怎么接**（枝名、树、要跑的命令、判据）④ **边界**（别动什么、已知坑）。卡提交在车道枝上；要它先进 `integration` 由协调者单独 `cherry-pick` 那一笔。反例：`opt::inline` 与 C4 ② 都是“上下文用尽、没有卡”断掉的，接手方得从头找基线。正例：`internal/collab/task-361-opt-inline-steps-2-3-handoff.md`。
· **两处同名实现并存时，先问读数是由哪一处给的**（`D-1128-18` 之后）：例 —— 卡上的验收读 `FACTS node_other node=revalidated` 由 `Context::facts()` 返回的 **runtime** store（`src/kernel/runtime/facts.cpp`）给出，而卡要点名的四处（`Entry::versions`/`StoredFact::versions`/`forgetGraph`/`clearSlot`）全在 **framework** store（`src/kernel/facts/`）⇒ 改得再对，读数也不会动。判法：插桩打在你要改的那一处的入口（打不出来就证明读数不是它给的），然后**把验收读挂在你改的那一处上**，另一侧另立卡并写明前置。反例代价：整格改完才发现"读数对不上你改的那一行"。
· **"陈账"的实际形态是记录没跟着落地更新，不是开了没做**（`cap-probe`，`D-1128-18` 那一轮）：抽查 10 条挂在名下很久的 `in_progress`，结果是 **7 条已落地（能贴 integration 上的提交/代码证据）、3 条卡在"缺一次读数"、0 条"从未开工且无枝"**。所以清板先按"已落地 / 缺一次读数 / 有活人活枝"三分，**别按名字批量标 complete 或 delete**；判"已落地"只认 integration 上的证据（`git merge-base --is-ancestor` 或 `git grep` 命中行），判"从未开工"要 `git branch --list` 与 `git log --grep` 两条都空。· **改拼写时，判据本体是唯一不许动的那一行**（`task-369`）：`git grep` 里剩下的命中要分三类 —— **判据本体**（`expect_output_not_contains` 那个字面量，删了测试就不再检查任何东西 = 放宽判据，必须留）、**历史叙述**（"当时打成什么样"的史料，留，改了反而断史）、**已经为假的事实句/写法示意**（说的是现在这台打印机的行为，改动使它不成立，**必须迁**）。所以"grep 归零"常常**结构上做不到**，正确终态是 `0 + 判据 + 史料`；交回时把剩余命中逐行标类别，别只报一个数。
· **改语法或改拼写时，先 grep 文档里教这个写法的地方**（`task-369` 的 `{  }`、`no-const-with` 的 `const` 形参，今晚两次同类漏）：`git grep -n -F '<旧写法>' -- docs src/stdlib test` 之后按同一套三分法 —— **教写法的必须迁**（它现在写不通了）、**历史叙述留着**（"当时打成什么样"）、**判据本体不动**（那是检查本身）。语法/拼写离开代码而文档还在教，就是第二份真相。
· **语言参考里的语法块是生成的**（`lane-ssa-residue` 交回时查清）：`scripts/check-grammar.mjs` 从 `src/parse/src/syntax/parser*.cpp` 的 `/// name : …` production 注释（含 `///   ` 续行）抽出，写进 `docs/language/08_top_level_and_grammar.md` 与 `docs/language/en/…`。所以改语法的正确顺序是 **改 production 注释 → `node scripts/check-grammar.mjs --write` → 才轮到散文**；手改那两块文档会被下一次 `--write` 覆盖，且 `grammar.reference_in_step` 会当场红。同类：`docs/stdlib-reference.md`、`docs/diagnostics.md` 也都是生成物（"只读→重生成→再只读"）。
· **读一处发射点，先看它所在的分支条件，再看行号**（`lane-parked-rebase` 的教训：`graph_of` 的 `makeDRef` 在 `hasRootParam = !isEdit && …` 里，view 专用，被误判成"降级里的第二条实现"）。
· **身份由持图方传入，框架不许自己造、连问都不该问**（`lane-arrangeable` 的 SIGSEGV）：`GCGraphManager::noteGraph` 里"问图要身份"会在**图还在构造**时被调用（`EncodeSession::run`），对半成品对象 `dynamic_cast` 是 UB ⇒ 崩在 `runtime::graphIdentity`。改法：身份由 owner 传（`toValue(graph->id())`），store 只记指针、从不解引用；`forgetGraph`/`~GCGraph`/`~GraphDraft` 同样传身份。
· **"`src/**` 零改动"不等于"不用重录 AST"**（`seat-merge-1` 落地 `docs/notes6` 时踩到，`D-1128-64` 那轮）：那枝 `src/**` 零改动，但它**改了 `test/cases/modules/rules/check_when.cml`、加了 `test/cases/modules/stdlib/abs_smallest_int.cml`** ⇒ 首趟 `parse.frontend frontend.ast_record` 报甲。判"要不要跑整层"看 `src/**`；判"要不要重录 AST"看**有没有动 `src/**/*.cml`、`test/cases/**`、`docs/tutorial/examples/**`、`benchmarks/**/*.cml`**（`benchmarks/cc/paper-data/**` 也收在 `ast_hashes.txt` 里：程序改了写法却没重录，`parse.frontend frontend.ast_record_changed` 立刻自红，合并位会整枝退回） —— 三者任一都要看记录（`ast_hashes.txt` 收的是 `.cml` 的内容哈希，含 `src/stdlib/**`，注释也参与）。重录只录**自己动过的那几个文件**：`camel-remote.ps1 -Plan test/plans/feat/parse -UpdateAstHashes -AstOnly '<那几个 .cml>'`，走"只读 check → 窄重录 → 只读 check"三步，**与改 `.cml` 的那一笔放在同一笔里**（只动生成件的笔会被 `merge-batch` 整枝跳过），判据是 `0 stale`、总行数按新增文件数增长、工具自报的 added/removed 只落在你点名的文件上；交回里贴三次输出。动了 `.cml` 却没带这几行，合并位会整批退回（2026-12-01 一天四次）。
· **工作树里留着未跟踪的 `.cml`，宽金标必红**：`frontend.ast_record` / `ast_snapshot` / `format_keeps_ast` 会把**整棵树里的 `.cml`**（含未跟踪的探针）一起哈希；探针留在树里就有三个红，挪走同一条命令 0 红。跑宽金标前先把探针挪到树外（挪，不删）；窄判据用 `node scripts/check-ast-hashes.mjs --changed`，重录用 `--base <sha> --update --only <path>`（Windows 上没有 `python3` 时要显式给 `--python <解释器>`）。
· **"注释参与 AST 哈希"**：只改注释也要按上一条窄重录自己那几行，同一笔带上。车道**只录自己的文件、不做整份重采**，也不与别人的整份重采同时动同一份金标；合并位在合并树上还会再采一次（两条各自正确的记录合起来不保证正确，见 11⅞½）。
· **"用例跑不到"比"用例红"更坏**：新增用例只在 `test/cases/` 存在、`test/plans/` 里没有条目 ⇒ 它永远不跑、也不报警（只在 `ast_hashes.txt` 里留下名字）。交回前用 `git grep -rln <用例名> test/plans` 自查一次；引入笔自带用例跑不到，补条目比留着强。
· **一处抬、一处不抬 ⇒ 只留一处**：同一条边上有两处各自决定"抬不抬类型"（例：`pairOf`/`mixedMemberTypeOf` 在 gate 侧抬、被前向的 copy 侧不抬）时，正解是**让其中一处做决定**（读另一处的类型），不是两处都抬；判据是"两条边由构造相等"。
· **重建签名要带上原属性**：`DeclaredFuncTypeResolver` 的 `closedSignature()`/`withoutPacks()` 只写 `name/type/isVar`，会把 `with <constas …>` 标记与 `withNeedsValueAt` 一起**重写丢掉**（不是"丢在 graft 之前"，是"根本没有被抄过去"）。凡见到"某个属性在构造/重写/包装后不见了"，先找**产生端**：`git grep 'addWithArg'`/`addWithConstasArg` 这类重建调用，而不是去补调用点的保护。
· **补调用点保护是改判据**：一条不变量（如 `hasNames_`）在几十处调用点触发时，要问"这类事实是不是该出现在这个通道里"；`src/compile` 里 `argNameAt(` 有 ~70 处，补 70 处保护等于抹平一类事实。
· **同一个结构两边读法不同 ⇒ 让结构只有一处事实**（`lane-block-hash`，`D-1128-30` 那一轮）：同一个收集循环，`pullback` 那侧说"3 状态 1 收集"，导出器 `emitLoopScanning` 那侧说"8 收集 2 携带"——**事实不是缺失，是两边各算各的**。判法：在**报错那一处**插桩打"当前图名/节点 id/条目 id + 分量数"（一次构建就能判清落点在图集合的哪一支），**先判再改**；结论只有三种（分量数与 `states+scans` 对不上 / 替换只做了一部分 / 覆盖根本没到那个节点），写清是哪一种再动手。不要用"补一个数"的方式让两边恰好相等：那是第二次真相。
· **"两个数对不上"先问"数的是同一个东西吗"**（`D-1128-30` 的 Figure 1）：我们报 `19/28/24/18`，论文画 `f` 的"前 10 后 6"。查清后是 **`19/28/24/18` = 全程序四张图里所有 `Nxx` 节点之和、不含 `ARGS`/`EXIT` 记账行**，而 `f` 自己是 `9→10→8→5`。所以对比"我们的数"与"别人的数"之前，先给出**单位与范围**（哪几张图、算不算记账行、算节点还是边），否则争论的是两把不同的尺子。
· **原文与摘要的分工**：给外部（论文/决策者）的核对请求，交**工具原文**（`std::gir` dump、`GRAPH_STATS`、`cmp` 结果），不交转述、不交"等价"判断；有矛盾时**只摆数不下结论**，让有权判断的人判。"我们对了"与"我们数的范围和它不同"是两件事，读数一摆就分得开。
· **数字对得上、认领对不上**（`lane-block-hash`，`D-1128-30` 那一轮）：一个收集循环 `components=11 = states(3) + scans(8)` **完全自洽**，可是 8 路 scan 输出里只有 **1 路**被 `stateIsTheCollection` 认领（`fromScan=[S0,-,-]`），另外 7 路没有替换来源 ⇒ body 里那支 `:struct/append_arr` 落到普通降级。教训分两层：① **先问"每一路谁认领"，再问"数从哪来"** —— 总数自洽会让人以为没事；② 判断"某处的数是读来的还是减出来的"**直接看源码那一行**（`scans = loop.collectionCount()`），别靠行为推断——那个车道据此撤回了一句已写进交回的错判。
· **改法猜错不丢人，把错判留在账上才丢人**：交回后发现自己上一轮的结论被源码/读数否掉，**当轮明确写"我撤回那句"**并给出否掉它的那一行/那一条读数；协调者据此改卡。反例是把错判留在卡面上，下一个人照着错的改法做一遍。
· **两条不同的循环不要当成"同一结构两边读法不同"**：`loop22.tape`（payload collection=1，派生 tape 循环）与导出器这次发出来的 `collectionCount=8` 的循环**是两条**。看到"两边数字不一样"之前先确认**标的物是不是同一个**（图名/循环 id/节点 id 能对上才算同一个）。
· **枝名与会话名不是一回事**（`lane-block-hash` 那一轮）：它干的活叫 `block-hash`，可实际枝是 **`lane/cc-loop-forward`** —— 我在队列里按昵称写，合并位差点取空。规矩：**派工与排队只用 `git branch --list` 读到的真名并附 sha**；看到"没有这条枝"先 `git branch -a`/`ls-remote` 核，不要先怀疑合并位。
· **读数必须来自同一次"构建成功 + 运行"的 binary**（`lane-oper-shape-guard`，`D-1128-32` 之后）：两条读数报"访问违例可复现"，实际两次**构建都失败了**（一次是字符串里一个裸换行让 `c117` 失败）、跑的是**上一版 binary**；第三次 `build_exit=0` 才第一次跑新 binary，结果是 `exit=1` + 一行干净拒绝。规矩：交回里 `binary built` 与 `build_exit=0` 必须是**同一次运行**的；构建失败/未重建时跑出的任何读数一律作废，尤其宿主负载 40+ 时"顺手用旧 binary 跑一次"极难自己发现。
· **手工跑 `camel.exe` 之前先确认两件事**（`D-1128-33`）：① 这一次构建 `build_exit=0`；② 手上这颗 binary 确实是这次构建产出的（`node scripts/check-build-stamp.mjs` 或读 `out/latest/build-info`）。**`camel-remote.ps1` 这条路本身是安全的**：构建失败即 `Set-BuildPhase fail` 并停、不跑计划（`camel-remote.ps1` 里 "A plan runs only after a successful build"），`-NoBuild` 还带 H149 守卫（`out/<tag>` 与源码不一致就拒跑，除非显式 `-AllowStale`）；**出问题的是绕开工具、直接在 shell 里跑上一版 binary**。
· **合并位开批期间，协调者不推任何东西**（`D-1128-34`，2026-11-28 的一小时空转）：`merge-batch` 一批要"合 → 编译 → 读碰过的计划（7408 例约 346 s）→ 推"，**这一整段时间 `origin/integration` 必须静止**。只要有别的写者（协调者推文档/台账也算）在窗口里推一次，最后那步 `git push` 必然 `non-fast-forward`，而工具提示是"the integration tip may have moved, or a hook refused it; run the batch again from the new tip"——**读数白跑一次（6 分钟）**。那晚 04:27 之后四次尝试全部停在最后一秒，每批读数都是好的（`5324 case(s) read, 91 red, 0 new`），develop 因此四小时没动。
· **推送被拒时不要重读**：读数已经在手，`fetch` 后从新尖端**重合并**再推，别重跑 7408 例；同时**当轮**把"谁在窗口里推了"查清（`git ls-remote` + 协调者日志），否则下一批还是同样结局。
· **协调者的台账/文档提交要攒批**：攒到合并位报 `pushed yes` 之后再推一次（多笔一起），别每写一行就推 —— 一个"快"的写者会把合并位的时间预算全部吃掉。
· **合并方向由钩子管**（`D-1128-37` 之后的现场读数，2026-11-28）：`pre-push` 只认"**远端尖端为第一父**"的合并；在合并位的树里 `git merge origin/integration` 再推会被拒，原文 `pre-push: integration was merged into the seat instead of the lanes into integration; redo it with scripts/merge-batch.mjs, or git checkout -B tmp origin/integration; git merge --no-ff <lane>`。**正确做法**：`git checkout -B tmp origin/integration` → `git merge --no-ff <lane>` → 推；"远端只加了文档"的窗口由 `merge-batch` 自己重试吃掉，**不要手工 `merge origin/integration`**，也不要拿"第一父是我那笔带读数的合并"当规则 —— 那条只对"重试时把文档提交合进批"成立，手工反向合并会被钩子按方向拒。
· **写进 record / 判词 / 提交正文 / 消息里的 sha，一律 `git rev-parse` 取全，禁止凭 12 位前缀手写尾部**（2026-11-28，晋级 79 自曝）：用前缀手写的尾部可能**在仓库里不存在**，而本地一切看起来正常 —— 前缀是真的；错要到 `git push …:develop` 才炸（`bad object` / `needs force`），**而那一刻 record 已经是伪证**（它写着"已 ff develop"，实际没有）。处理次序也记下：**取回真 sha → 更正 record 的每个 sha 字段 → 把错误写进纠正提交正文（不偷偷改）→ 用一个真合并把状态修正到位**（不要 revert 那个错提交，那会把正确的 record 一起撤掉）。
· **`-FetchFile` 只跟"产生这次失败的那一次 `-Plan` 调用"配 `-FromThisRun`**（2026-11-28，`lane-editview-a`）：它要读的是**那一次运行**留下的失败文件；另起一次 `-Plan` 调用再 `-FetchFile -FromThisRun`，得到的是 `the run did not write …` —— 白跑一轮。要复核一次已经过去的失败，**重跑同一条 `-Plan` 并带 `-FetchFile`**，不是"再拉一次文件"。
· **探针用例不要放在会被同步的路径下**（2026-11-28，`lane-arrangeable` 补测事实存储）：它把 `mixed20/60/200/500.cml` scp 到宿主 `test/cases/probe/cap386/`（git 排除、不入库），`camel-remote` 包装器同步树时**把这个目录清掉了**，于是"连跑 42 次"得到 `HARNESS_42 ok=42 → 0/42`，**表现完全是"全崩"**；把用例重新 scp 回去、同一颗 binary 立刻 `42/42`。规矩：**探针与量具用例放在同步不到的独立根**（`/tmp/<name>` 或宿主上的专用目录，并写一份清单），**不要放在 `test/cases/` 下**；看到"一批用例同时全红"，先查**它们还在不在**（`ls` 原文），再怀疑语义 —— 这是"一个假抖动能洗掉一批真红"的反面：**一次全清也能伪造出一批崩溃**。
- **报任何行数都必须同时写量具。** 这个仓库里行数有三种量法，差不是一个常数：`wc -l` 是**物理行**（含空行与注释，论文里"库有多少行"用它）；`Get-Content | Measure-Object -Line` **只数非空行**（`int8.cml` 71 物理行 / 69 非空）；`(Get-Content $f).Count` 与 `wc -l` **只在文件末尾没有换行时差 1**（`std/cxx/opt/**` 8771 vs 8768，27 个文件里 3 个末尾无换行）。**改了旧数不要删旧值**：加一列旧值 + 一列旧量具 + 一列更正理由，并附一条硬读数证明不是内容变了（例如 `git diff --name-only <old> <new> -- src` 为空）。
- **计划级绿不等于整层绿，全树守卫要单独点名跑。** 合并工具按"被碰到的路径"选计划，所以只改 `test/`、`docs/` 的批次会得到**计划级**读数：它**不读** `docs.headers` 这类全树守卫。批里有 `internal/reports/**`、`scripts/**`、`test/tools/**` 的**新文件**时，必须点名跑 `docs.headers`（或直接对载体跑 `node scripts/headers.mjs --check`），否则缺版权行这种红会**在 integration 上留到下一次整层读**（`make-C-gen.py` 就是这么漏进来的）。报读数时也要写明这一批是计划级还是整层。
· **`merge-batch --read` 是整体覆盖，不是追加**（2026-11-28，`promo2` 上验「取消后成功合并」时第一次就栽在这）：覆盖时要把默认尾巴一起带上，默认读数是 `… -Plan {plans} -Tier fast -Jobs 8 -TokenClass funnel -FetchFile summary.json -FromThisRun`。**少了 `-FetchFile summary.json -FromThisRun`，plan 跑完（exit 0）也不会把 summary 取回 seat，失败出现在读数之后**：`merge-batch: the plan run left no readable summary.json … ENOENT; nothing was pushed`（exit 2）—— **极易被误读成工具红**，实际是探针写残。这条尾巴同时正是「取消的 run 拒读」那条路的入口，所以覆盖 `--read` 时带上它，一次探针才同时走到这两条路。
· **换枝之后不能再用 `-NoBuild`，`internal/collab/**` 的冲突一律取 integration 那版**（`lane-oper-shape-guard` 复现 25 那一轮）：`git switch -c tmp-… <sha>` 之后 install 与树不匹配，`camel-remote.ps1 -NoBuild` 会按设计拒跑（"Re-run without -NoBuild … or pass `-AllowStale`"）—— 这是守卫做对了，**别拿 `-AllowStale` 绕过**，去掉 `-NoBuild` 重建（约 40 s）。随后 `git merge` 撞到的冲突若只在 `internal/collab/**`（卡、交接文档），**取 integration 那版继续**（`git checkout <base> -- internal/collab/` 再 `git commit --no-edit`），因为卡是文档、冲突没有语义；**冲突里出现 `src/`、`test/`、`test/plans/` 的文件才停**，`merge --abort` 报协调者。另：建临时枝前先 `git branch --list '<name>*'`（撞名会让 `switch -c` 整条失败而后续命令照样执行）。
· **`provenance` 里 `dirty` 非 0 的读数不算读数**（同一天，`lane-oper-shape-guard` 的 25 vs 26）：一次 `dirty: 4089 files` 的跑（临时枝建失败 + merge 失败留下的半合树）读出的 25 被误当成"内联器对执行宽度不可重入"，七跑（`-Jobs 1`×3、`8`×3、`4`×1）全是 26 才洗清。交回里每段贴完整 `[provenance]`（`tip`/`binary built`/`tier`/`dirty`），`dirty` 非 0 一律打回；临时枝建失败或 merge 失败之后**先 `git status` 核空再跑**。
· **改到内存与生命周期（facts / gc / 草稿与图的接手 / 槽位表）**：交回里**必须**带"同一程序连跑多次"的读数（形状照 `internal/collab/merge-seat.md` 里 `D-1128-42` 那一节：连跑 42 次、每笔提交各一张 0/42 vs 28/42、崩溃原文、规模阈值 n=20/60/200/500），**在工作站上跑，不上构建机**（构建机不跑高负载慢测试，合并闸门只跑快层）。**没有这份读数，合并位不收**。这条来自一次真事：一次 `18/18` 被当成"修好了"，同一程序连跑 42 次里有 **28 次崩**（`malloc_consolidate(): unaligned fastbin chunk detected`），而且红名每次不同。先上 **ASAN/gdb 拿到写越界那一行再改**；`-StackTrace` 在这条路径可能不出回溯。
· **证"没人调"要搜调用点，不搜拼写**：`git grep 'graph::commit' src/compile` 只证明"编译器没发这个名字"，证明不了"没人调它" —— 库里与例子里写的是 `commit(d)`/`abort(d)`（`src/stdlib/opt.cml:192,246,337`、`:341`、`examples/case-study/edits.cml:86,93`）。判"能删吗"要三段：**公开面在不在 / 谁在调（按调用点查、分别说编译器降级发不发、库与用例调不调）/ 删了会断什么**。这条来自一次真实的错：一条车道据"零调用"差点建议删 `commit`，而它被 `opt` 的三个遍与两个例子调用。**范围也要写死**：只搜 `src/`（或只搜 `src/compile`）同样会漏 —— 调用面 = `src/stdlib/**.cml` + `examples/**/*.cml` + `test/cases/**`（含 `.cml` 与 `.py` 用例）+ 需要时 `internal/` 的计划与说明。一句话记法：**"证'没人调'要搜调用点，不搜拼写；调用面也不止 `src/`。"**
· **`docs/design/**` 与 `docs/design-principles*` 写的是目标设计，不是现状**：文档对照代码时若发现两者不一致，**报给决策者，不把设计页改成现状**。现状写在 `docs/technical/**`、代码注释与提交正文里；设计页那句若与今天的代码不同，多半是"还没做到"，不是"写错了"（`D-1128-47`：有人把设计页第 90 行的 `Draft<F>` 按今天的 `commit_of(d, f)` 改了回来，方向恰好相反）。
· **改签名、改调用解析、改类型检查的车道，读数至少覆盖 `feat/compile` 与 `feat/modules` 两个目录**：只跑自己关心的计划集不够（`cc-loop-forward` 两次都栽在这：它的读数覆盖 `type_packs` + `feat/compile`，而 `feat/modules/graph_inline` 的 `a_call_through_a_value_reaches_what_its_type_declares` 被它弄红，第二次进合并批时才被合并位用单枝探针抓出来）。判据：两组目录各自贴 `[SUMMARY]` 与红名逐名，对 `newestRedTable()` 比，**任何新名逐个报**。
· **文档里引用符号要写 `path#Symbol`，不写 `path:line`**：`check-doc-links.mjs --citations` 把 `path:123` 算作"只给了行/行简写"并逐条报错（一次 36 条）。状态标注要指到**符号**（`src/stdlib/graph.cml#graph_of`、`src/stdlib/opt.cml#merge_hits`），行号一条都留不住 —— 行号还会随代码漂移。

· **ASAN 在构建机上能跑，配方必须写全（`-fPIC` 与运行期库路径）**（`lane-arrangeable`，2026-11-28，前三次失败的根因）：单独配一个诊断构建目录（不碰 `out/latest`、验收读数仍走 `camel-remote.ps1`）：
  ```
  $CM -S . -B /tmp/asan-<卡号> -G "Ninja Multi-Config" -DCMAKE_MAKE_PROGRAM=<ninja> \
    -DCMAKE_TOOLCHAIN_FILE=$PWD/build/conan_toolchain.cmake -DCMAKE_C_COMPILER=<clang> -DCMAKE_CXX_COMPILER=<clang++> \
    -DCMAKE_C_FLAGS="-fsanitize=address -fno-omit-frame-pointer -g -fPIC" \
    -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer -g -fPIC" \
    -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address -DCMAKE_SHARED_LINKER_FLAGS=-fsanitize=address
  ```
  **`-fPIC` 三个字必须显式写**：用 `CMAKE_CXX_FLAGS` 覆盖时会把 CMake 原本追加的 PIC 冲掉，链接期报 `relocation R_X86_64_32S` —— 这被误当成"这台机器不能建 ASAN"三次。运行还需 `LD_LIBRARY_PATH=<工具链 lib>:<asan 构建的 Release 目录>`（否则 `GLIBCXX_3.4.36 not found`），`ASAN_OPTIONS=detect_stack_use_after_return=1:detect_leaks=0`。
· **ASAN 二进制下每一条 `camel …` 都可能先撞 CLI 的既有 UAF，别把它记成被测模块的账**（同一天）：`clipp::group` 先析构、`parsing_result` 还引用它去数未映射参数（`third_party/clipp/clipp.h:2750` / `config.cpp:1062`），`--version` 也崩 ⇒ 撞到它时先修 CLI（`config.cpp` 的生命期），再谈被测模块；判断口径是"**换一条与被测模块无关的命令是否同样崩**"。

· **闸门的拒绝理由，在它跑的那棵树、那个 ref 上才成立**（2026-11-28，`frontend.ast_record` 的 `--drop` 一格）：`check.py snapshot` 的"dropped line(s) still name a .cml file the repository has"来自 `behind`，而 `behind` 只由 `git cat-file -e <base>:<path>` 成功而来（`--base` 默认 `origin/develop`）。记录是在**宿主**上写的，宿主那棵树的 `origin/develop` 可能落后好几个小时 ⇒ 你在本地新 fetch 的 ref 上核出"没有"，闸门在宿主旧 ref 上核出"有"，**两边都对**。遇到这种"闸门说假话"的直觉，先问三句：**两边看的是同一个 ref 吗、是不是同一个 fetch 时刻、这条检查是在哪棵树跑的**；然后让**宿主先 `git fetch origin --prune`** 再跑，仍拒才用 `--base ''`（只看磁盘，工具自己的正当通路），**不要**为了过闸门去挪存档标签或改工具。

· **`camel-remote.ps1 -Check <名>` 是"树级检查"，与 plan 里的 `[[tests]]` 名不是一套**（2026-11-28）：`-Check` 的合法取值是 `diagnostics-catalog / camel-for-ai / check-doc-links / headers / plan-dir-markers / check-grammar / stdlib-reference / conformance / export-matrix / model-generators / rule-proofs / plan-debt / e9-full / gate-static / plan-fields / clang-syntax / ast-hashes / build-stamp / process-traces / program-holders / edge-kind-layer / effect-facts / operator-…`（以工具自己的报错清单为准）。`frontend.ast_record` 是**测试名**，拿它当 `-Check` 会 `CHECK_EXIT=2 unknown -Check name`。**AST 记录的正规入口 = `-Check ast-hashes`（+ `-UpdateAstHashes`）**，参考页 = `-Check stdlib-reference`。
· **重录 AST 之前先 `-Check build-stamp`**（同一条命令的前置断言）：它报"这棵树与现装二进制不同源"时**先修同源再录**。不同源就录，会把整份记录按别人的指纹重写一遍 —— 实例：宿主上用现成 `camel` 跑裸 `check.py snapshot --update`，得到 `re-hashed 4705 line(s), kept 0 recorded line(s) of the 4696`、`3839/3830` 行变化；正解是走 `camel-remote.ps1 -Path <这棵树>`（它自己构建并重打 stamp），变化应是**几行**。

· **整份指纹都变 ≠ "用了别人的二进制"：先看 `out/latest/build-info.json` 的 `revision`/`dirty`，再看**只读** `snapshot` 自己报几条**（2026-11-28，`lane/onnx-run` 的 `ast_hashes.txt`）：`revision` 等于当前 HEAD、`dirty:false` ⇒ 二进制与树同源；而不带 `--update` 的只读 `snapshot` 自己就打印 `3830 difference(s)` 与 `recorded file no longer exists: …` ⇒ **是这棵枝的金标整体过期**（历史遗留），不是本次重录弄坏的。判定顺序：① `build-info.json` 定同源 ② 只读 `snapshot` 定"差几条" ③ 只有"同源 + 差几条"才是本格该落的改动；差几百几千条 ⇒ **记成已知陈账，交记录所有者在新树（合并后）上整份重录**，不要手工删单行充数（删了那行也只解一条，其余仍红，留下一笔"看起来修了"的噪声）。

· **临时借补丁取读数（`cherry-pick -n <sha>` 后 `git restore`）必须在交回里点名**（2026-11-28，`lane/block-hash`）：借用的提交号、它**毒化出哪几条假红**、复现命令，三者缺一不可。实例：借 `616f65b436`（给函数类型的形参起名）绕开 `argNameAt` abort 时，会凭空造出 `modules.graph_inline.a_call_through_a_value_reaches_what_its_type_declares` 与 `compile.type_packs.gradient_type.printed` 两条红 —— 不点名，别人拿自己的子树去比同一张表就会把这两条当自己的甲。判据：**借补丁期间拿到的"甲"一律先怀疑补丁**，先在不借的树上单独跑该计划（实例里 `type_packs` 不借时 25/25 全绿）。

· **"临时借补丁"多半是基点落后，不是补丁没合**（2026-11-28，`lane/block-hash`）：借之前先 `git merge-base --is-ancestor <sha> HEAD`。非 0 ⇒ 你的枝不含它，**别借补丁跑整层**（借了会毒化读数：`616f65b436` 会造出 `modules.graph_inline.a_call_through_a_value_reaches_what_its_type_declares` 与 `compile.type_packs.gradient_type.printed` 两条假红）；非借不可时在交回里点名该提交号、两条假红原名、以及"不借时绿"的那次读数；更好的做法是把基点移到含它的 `origin/integration`。

· **借补丁会在树上留下暂存区残留**（2026-11-28）：`cherry-pick -n` 之后即使 `git restore` 了工作区，`git add` 过的内容仍可能在别人的 `git status` 里显示成"有人在改这个文件"——实例：`mm-capacity` 的 `staged.patch` 就是 `cherry-pick -n 616f65b436` 的残留，被当成了"第三个人的重复实现"。所以借补丁的正确收尾是**三件**：`git restore --staged` 撤暂存、`git restore` 撤工作区、`git status --porcelain` 必须为空；并把借用的提交号写进交回。

· **提速类派工要先读那个类型的契约再写改法**（2026-11-28）：我曾在 `task-401` 的卡面写"把 `nodesOfTopo()` 的表存进 `ExecPlan` 一份"，而 `src/kernel/include/camel/runtime/exec_plan.h:16-19`/`:165-168` 明确写着"plan 是值、不持有读者填的表；后端自己的状态放后端（`fvm/version_state.h` 按 plan 键）"⇒ 那个改法会造**第二份真相**、违反契约。正确形状永远是**读者侧缓存**（后端自己的状态，keyed by plan）。教训：写"缓存/共享一张表"这类改法前，先读该类型头文件里的契约段与既有样板（`fvm/version_state.h`），并把"收益上限"写清（例如"只有两个调用点、每次一张表的一次性复制，不在节点循环里"⇒ 上限是每次进入一次，不是每节点）。

· **浮点文本的参考实现是"最短可回读"，不是字面 `%g`**（2026-11-28）：判"打印对不对"时，参考是 `repr`/Ryu/`std::to_chars` shortest（设计原则 7.7 的可回读要求）；字面 C `%g` 会丢数字（`1.0→1`、`-0.0→-0`、`1.0+ulp→1`），拿它当参考等于要求破坏可回读。读数实例：Camel 与 Python `repr` 十值逐字相同、与字面 `%g` 有 4/10 不同 —— 那 4 处不是缺陷。

· **跑 `std::cpp` 生成的程序要两件事，缺一就误判成"桥接/导出坏了"**（2026-11-28实测）：① 链接行必须**显式写出 install 自带的 `$LIBSTD/libstdc++.so.6`**（`-L` 顺序提前**不够**，驱动的 `-lstdc++` 仍会挑编译器自带的旧版 ⇒ `GLIBCXX_3.4.35/.36` 未定义）；② 运行要给 `CAMEL_HOME=$TREE/out/latest`（或把二进制放到 install 的 `bin/` 旁），否则运行时从可执行文件目录找模块、抛 `camel::core::error::Diagnostic`。这两条都不是桥接代码或导出表的问题。

· **PowerShell 里 `git grep -A 5 pattern` 会把 `-A` 当成 revision 而失败**：写成 `git grep --after-context=5 pattern`（同理 `--before-context=`），或直接用 grep 工具。同类陷阱：`git log -S` 的 `-S` 正常，但任何单字母选项都可能被 PowerShell 抢参，长选项最稳。

## 11¼. 反向断言：每一串必须在正确路径上**不可能出现**（2026-11-28，付过两次代价）

```
判据不是「我没想到它会命中」，而是「**这条正确消息 / 正确输出里有没有这个词**」。

正向断言同理：断言"这个用例打印这一行"时按整行锚定（`expect_stdout_matches = ["^7$"]`），不写包含——`"7"` 能过 `17`，`"3"` 能过 `13.0`，等于没测。整份逐字（exact）会被多出的一行告警误伤，所以用整行锚定；包含只用在确实只关心片段的场合（比如诊断里的一个名字）。
反向断言（`expect_output_not_contains`、`expect_error_not_contains`、日志 `!~` 一类）的每一串，
必须**只在错误路径才产生**；否则用例测的是「正确消息里别出现这个词」，而不是被测行为。
两次实例（同一形状）**：
 · `always_fails` 的程序形态原本写 `expect_output_not_contains = ["exported"]` —— 它命中了**正确消息本身**里的
   `for the exported inputs` ⇒ 那一行被判红一次。改成 `["onnx::export_model: wrote", ":?:?:"]`（**变紧**，不是放宽）。
 · 更早那对「**同串不等于同结果**」：两个后端报同一个错也会同串，于是拿字符串相等当行为相等 —— 反向侧同理，串只证文本。
可用的反向标记只有两类**：① **只有成功路径才写出的行**（如 `onnx::export_model: wrote`）；② **兜底格式**（如 `:?:?:`，没有位置信息时才有）。
拿不准时先问一句「这条用例的正确输出长什么样」，把那串念一遍；念得到 ⇒ 它不能当反向标记。
```

## 11½. 两条失败例：假红来自行号，grep 来自跨行拼接（2026-11-28）

```
· **头注释的行数会移动金标行号，那条 entry 因此假红。**`test/plans/feat/modules/onnx.plan.toml:2310` 钉的是
  `expect_diagnostic_line = 22`（`:2311` 钉 `expect_diagnostic_column = 9`），指的是
  `test/cases/modules/onnx/export_loop_carried_array_field.cml:22` 的 `walk(x, { xs: [0], k: 0 })`。
  把文件头注释从 5 行写成 7 行（+2 行），那条调用就从第 22 行落到第 24 行（按钉子行 22 复算；那条车道当时的记录只写 "a longer header moved it"、未给数，故此处以可复算的 24 为准）—— entry 只差位置就整条红。
  **假红与真红的区别：真红是诊断变了（文本/诊断名/code 其一），假红是诊断一字未改、只有行号对不上。**
  规矩：改用例头注释前先看该 entry 有没有 `line`/`column` 钉子，改完数一遍行数再跑（`lane/loop-tape-values` 因此把头注释保持 5 行，提交原文 "The header keeps its five lines: the entry pins the located diagnostic at line 22, column 9, and a longer header moved it."）。
· **跨行拼接的字面量让行级 grep 说谎。**`src/stdlib/onnx/exporter.cpp:2088-2093` 那句拒绝是五个相邻字面量拼的，
  **整句**行级 grep 改前改后都是 0（`a recursive call changes argument 2 …: it is` base=0 head=0）⇒「搜不到」不等于「没改」。
  正确做法是按片段搜、给 before → after 的计数表：`whose length changes from` 1→0、`one round to the next (the body appends` 1→0、
  `shape is the same on every ` 2→0（提交正文自报 1、实测 2 —— 另一处在 `:1434` 的注释里），新片段 `this exporter does not yet carry an array` 0→7（`0ed8967a43` 前后，`git grep -c -F`）。
  自证的形状 = **片段 + 前后计数 + 一句「整句行级 grep 为 0 是因为跨行拼接」**；缺了最后一句，「搜不到」就会被当成「没改」。
```

## 读数要说实话：把计划范围写进结论（`D-1128-98`）

写「甲 0」时**必须带上你跑的范围**：`跑的是 <这些计划>，对 <哪张表>，甲 0`。只跑了子集就只对子集下结论 —— 把「我跑的这几层里没有表外红」写成「甲 0」，别人会当整层读，合并位一进整层就露。

整层读数是 `merge-batch` 的活，**不要**为了让交回好看而自己重跑 fast 层（构建机负载已经 30–50，那是把闸门的活复制 N 遍）。交回里写清：跑了什么、对哪张表、结论只覆盖这些。

## 11¾. 三个"读数会说谎"的形状：区间扫描、枝名归属、控制组不是同一条路（2026-11-28）

```
· **`git log origin/integration..<branch>` 会漏掉"已经合进去的那一笔"。** 一条车道的第一笔代码一旦被合并，
  它就从"未合区间"里消失，剩下的只有报告笔 —— 于是"第一笔代码在哪"被读成"没有代码提交"。
  今晚就是这里错的（`lane/map-as-loop` 的 `f229687410` 被扫没，报告写"四件之一仍停在准备阶段"）。
  规矩：**每一件"首笔"都按"显式 sha + `git merge-base --is-ancestor <sha> origin/integration`"核**，
  不按区间扫描；交回要贴这两行原文（`is-ancestor = 0/1` 与 `numstat`）。
· **同一个枝上的提交不一定属于这条车道对外的名字。** 判"这一笔属于哪件活"要读 **diff**：
  改了哪个函数、为了哪个目标；**不按枝名、不按有没有动代码文件判**。今晚同一个人在这条上先按枝名判"有"、
  再按 `numstat` 判"有"（都没读 diff），第三次读了 diff 才定下来：那一笔是 5.9 调用定型的前提，
  不是"map 是循环"的实现。⇒ 说"某件已有代码起点"之前，先能说出**它改的是哪一件活的哪一处**。
· **控制组不是同一条路时，它过了不证明改好了。** 缺陷 ②（泛型体里 `[] as U[]` 被拒）的两组对照
  `A`（非泛型 `[] as int[]`）与 `C`（泛型体内 `[] as int[]`）实测 `LOGLINES=0` —— 它们**根本不经过**
  gir 的 `visitCastNode`（前端已把常量化了）。所以"A/C 过"不能当"这条改好了"的证据；
  对照必须是**同一入口**上的另一组输入，或一条新用例。派工时把"哪个对照是同一路径"写清。
```

## 11⅞. 几条（2026-11-29，每条都由一次事故换来）

```
· **数字必须带标签。** 写 `72 / 45 / 2 / known 25` 会被读成 total/pass/fail，也会被读成 total/fail/pass ——
  一次口径不清就让"新增红为空"变成两个人算出的两个答案。规矩：一律写 `total / pass / fail / known`，
  逐名比时贴**名单**，不贴四个数。
· **基线必须与判据同层。** 证"这一笔行为中性"，A/B 的对手是**它的父提交**（`<sha>^`），不是基尖；
  拿基尖当基线去证一个中性提交，会把它枝上自己的既有回归算到这一笔头上（`473012bf91` 就这么被追问过一轮）。
· **读数要在"将来要落地的那个基"上取。** 枝上跑绿、基上前进 64 笔、再落地 —— 那是两个尖的数，不能互相顶替。
  换底/合并后**重取一次**，并与换底前逐字对上，才算数（9.9 那笔就是这么过的）。
· **生成件只由产生它的手段产出。** 手工删行/补行一律不算（`ast_hashes.txt` 被手改过 17 行 + 恢复 79 行）。
  做法：**先把未跟踪探针移出被扫描的目录 → 再跑生成器 → 工作树 0 diff、改动出现在提交侧**；
  自证形状 = 生成器报 `0 added and 0 removed` + `git diff --stat` 空 + 提交里那一行 `1 +`。
· **提交前 `git diff -U0` 逐行看删除。** 清探针时用大小写不敏感的过滤词会连带删掉正常注释
  （`as `probes/06_layout.cml` does.` 那行）；提交里每一行删除都要能说出为什么。
· **早退分支要检查它后面的下标来源。** `for (i < A.size()) { … B[i] … }` 在 `A.size() != B.size()` 时越界；
  旧判据提前 `return` 让它**永远不可达**，判据一放宽就成了静默 `SIGSEGV`（`rule_expand.cpp:1029`，stdout/stderr 双空、打印前即死）。
  "不可达"与"不存在"在读数上长得一模一样 —— 改任何提前返回的判据，都顺手核一遍它后面的下标/上界是否同源。
· **日志说"什么都没说"时，下一步是读代码，不是换命令。** 进程死在打印之前时，任何日志/摘要/输出文件都帮不上忙；
  这时最快的路是把那段代码读一遍（`1029/1030` 那一对是被眼睛读出来的，不是跑出来的）。
· **一个拒绝要说出它停在哪一层。** 诊断不是把红变绿，是让红说得出自己停在哪（`a loop the forward lift could not rebuild: …`）。
  同理"上次该撤、这次该留"的依据是**有没有产处**，不是上次怎么做（同一段 `jvp_operator.cpp` 先撤后留，两次都对）。
· **语义一改，量具先烂。** 同一个"数看起来对不上"在 2026-11-29 出现了四次，四次都不是产品坏：
  `bench.py` 期望整串 `"25"` 而程序现在写 `25\n0`（`main` 的返回值在边界写出，9.8）／`attempt.plan.toml` 的位置钉在记法迁移后整体 +2 行、
  同一次提交没带上 plan／`import-audit.mjs` 的探针自己写着 `func main() => int { return 0 }`，于是 31 个模块各"写出"一个 `0`／
  `unused_values` 在 stdout 找诊断（诊断按 3.9 一律写 stderr）。**共同的形状**：语义裁定改的是"写出什么、写在哪条流、行号落在哪"，
  而期望是更早的树上的快照。⇒ 看到"期望与实际差一点点"时，**先问"上一次语言/流/位置改了是什么时候"**，
  **改期望前必须能点名那一笔**；点不出来就不改，报上去。**量具里自己生成的那几行程序也会被污染**——那是它最难自查的一处。
· **临时枝名不带 `/`。** host 镜像本地分支时，`tmp/revert-add` 要在 `refs/remotes/origin/` 下同时建 `tmp`（可能已存在，是文件）和 `tmp/revert-add`（要目录），`git` 就报
  `cannot lock ref 'refs/remotes/origin/tmp/revert-add': 'refs/remotes/origin/tmp' exists` —— 传输阶段 exit 2、不进 build/plan，**所有车道的远端运行一起停摆**（2026-11-29 发生过一次，改名即解）。
  临时枝一律 `tmp-xxx`、`abi-xxx`、`probe-xxx`，**不带斜杠**；用 `lane/` 的车道枝不受影响。
· **跨版本的语料不能当控制变量。** 想拿“旧树上的 `model.cml`”喂“当前构建”来把变量单独切出来，会撞语言漂移：2026-11-29 试过，11-26 的 `model.cml`
  在今天的构建上直接 `NoMatchingFunction … 'conv2d' takes 'c1w, c1b, 1, 1' in angle brackets, not in the parentheses`，10-24 那版更是 `Unexpected 'module'`。
  一个月的语言改动足以让“同一份输入”不再是同一个输入。**要跨时间比较，就把那一侧的构建一起带上**（A/B 两侧各自构建、各自量），或者改用**不依赖构建的读数**（如导出图的算子直方图）。
· **一条读数要带三个字段：树、计划、原文。** 没这三个字段的读数不能进账，也不能当派工依据。
  2026-11-29 出现两次：`array.cml:391` vs golden `393` 被当成“2 行漂移”派了活，实际是**本机旧二进制**（建于 11-27 19:47，比给 `array.cml` 加 2 行的 `c327a87216` 早）跑出来的；
  另一处是我把 `2747/2897` 当成 coverage-table 的行数，实际那是**另一棵树、另一种口径**（真数 2881 rows / 2912 lines，两边一样）。
  ⇒ **慢层只在 host 的新构建上读，本机 `out/latest/bin` 不读慢层**（它的 stdlib 可能比树旧）；报旁证时写「树 + 计划 + 原文」，**三者缺一，就说明这条读数还没有出处**。
· **换底跨过一个 `revert`，要看“没冲突的文件”。** `3ac127ec51` 被 `f61a45829e` revert 之后，一条枝换底时**四个改动过的文件有冲突**（解决就行），
  而**三个本枝自 revert 以后没再动过的文件**（`transpose/entry.cpp`、`transpose_many_parameters.cml`、`transforms.plan.toml`）**被静默取成了 revert 后的旧版，没有任何提示**。
  症状是 A 变成另一种 `cause`、两条看似无关的用例同时红（「有话有句却没有站点记录它」）。⇒ 规矩：**跨过 revert 的换底，对“本枝未改动的文件”逐个 `git diff <旧尖> <新尖>` 看有没有被改**，
  不能只看冲突列表；**冲突是安静的那一半，静默覆盖才是危险的那一半**。同理 **revert -m 1 之后，被 revert 那枝的后继要重新想一遍它改了什么**。
· **提交信息也是树的一部分。** 话里写「Not yet measured: …」而读数已经到手，就是“注释说假话”的同一类缺陷（它只是住在 commit message 里）；
  未推、未进合并队列的枝**可以重写那一条消息**（`git rebase -i`、不 `--amend` 末笔、不动内容），并交出「新 sha + `git diff 旧新` 为空」作证明。
· **一组红先问"几因"。** 今晚两族都是先分组再动手的总账：`consistency.attempt` 17 条 = 13 条位置钉过期 + 4 条 verify 读错流，
  **引擎一条都没丢诊断**；`tools.debugger` 与 `trans.cpp` 同理先分组。**17 条从一个"大族"变成"一次改数字"，靠的是分组表。**
· **"0 例 + exit 0"不是"全绿"，是"没有目标"。** 2026-11-29 晋级位踩到：`-Tier all` 单独给（没有 `-Plan`、没有 `-Changed`）
  时，工具照单接受、构建 `BUILD_EXIT=0`、**计划段一个用例都没跑**就 `RUN_EXIT=0` 与 `<lane> exit 0`，输出里
  **既没有 `[PLAN]` 也没有 `[SUMMARY] total:`** —— 因为 `-Tier` 只拼进计划命令，没有目标时它被**静默丢掉**；
  `TREE_STATE=clean` 与 `[load]` 照旧，于是它和一次干净的整层读**一字不差地像**。⇒ 规矩：**整层读数必须同时给"层"与
  "目标"**（`-Plan test/plans`／`-Plan all` 配 `-Tier all`），**只给 `-Tier all` = 没有目标**；判断一次读数到底跑没跑，
  **看 `[SUMMARY] total:` 在不在**，不看 exit code。旁证是同一次事故的另一半：紧接着单独发 `-FetchFile … -FromThisRun`
  得到 `the host has no run directory …; nothing was fetched`（exit 2）—— 那两次调用都没有计划段；`-FetchFile` 要跟计划
  **在同一次调用里**发（见本节 `-FetchFile` 那条）。
```

## 11⅞¾. 十处"看起来像绿、像红、或像跑过，其实都不是"的读数（2026-11-29）

同一天里撞到九处（第 6 条是当天下午在同一张卡上补的，第 7 条是当晚读一条诊断时补的，第 8 条是另一条车道当晚撞出来的，第 9 条是当晚用这张表时自己踩的，同一个病）。共同点不是"读数坏了"，而是**判据借错了对象**：看的是 exit code、是目标行、是 `fail:`、是一个带 `dirty` 的数、是一个"看着像正常改写"的 `numstat`。一行一条，出处都能核。

| 形状 | 它读起来像 | 规矩 | 出处 |
| --- | --- | --- | --- |
| **没给目标的整层**（`-Tier all` 单独给） | `RUN_EXIT=0` + `<lane> exit 0`，没有 `[PLAN]`、没有 `[SUMMARY]`，`TREE_STATE`/`[load]` 照旧 | 整层读数必须同时给"层"与"目标"；**看 `[SUMMARY] total:` 在不在，不看 exit code** | `camel-remote.ps1:2346`（`-Tier` 只拼进计划命令）、`:2415`（没有计划时 `$planMarker` 是 `:`）；实例见 §11⅞ `:753` |
| **简写目标被目标行报成不存在**（`-Plan smoke`、`-Plan feat/tools`） | 开头一行 `plan target: … names nothing in this tree (no such file or directory), so the runner will refuse it` | **写全路径**（`test/plans/smoke`、`test/plans/feat/tools`）；**"names nothing" 不是"没跑"的证据** | 包装器按树根拼（`camel-remote-targets.ps1:45`），运行器另有简写表与 `feat/` 回退（`test/runner.mjs:33`、`:86-93`）；实测那行之后照样跑：`[SUMMARY] total: 10, pass: 10` 与 `total: 2916` |
| **断言钉是 `^…$` 锚定** | `found 0`，像"读数变了" | 改断言先把**整行**抄全（含尾段 `inside=[…]`），每个列表的长度逐项 `<>`；**先看锚点** | `transforms.plan.toml:1197-1198`；实测：2 项找不到、3 项但不带 `inside` 仍 `found 0`，整行 3/3/14 才命中 |
| **`dirty: N files` 的读数** | 数字齐全，像能进判词 | `dirty` 非 0 只算"半跑"，**不进判词**；换干净树复跑再报 | `[provenance] tip (dirty: 1 files)`（`transforms` 计划 2026-11-29 15:40 那次）；本文件 `:614` 那条 |
| **跳过的用例** | `fail: 0`，像全绿 | 跳过既不算过也不算红；**那个面这次没有读数**，要单独点名跑 | `docs/test-plans.md:1860`；`[SUMMARY] … skip: 20`（`-Plan feat/tools,feat/compile` 那次）、`check=gpu-plans … skip=124` |
| **用 exit code 当判据**（`expect_exit = 1`、`if ($LASTEXITCODE -eq 2)`、`grep` 一条、`select-string`） | "这条用例过了"／"这个拒绝发生了" —— 而失败的前提与它要测的原因不是同一个（路径写错、文件不存在、命令没跑起来、跑的是别的东西） | 凡拿 exit code 当判据，**必须同时钉一条只有真执行才会出现的输出**（`expect_output_contains`、诊断类名、`[SUMMARY] total:`）；**exit code 单独不算读数** | 实例：2026-11-29 `test/cases/probe/reduce_doc_as_written.cml` 的 `case` 写成 `../cases/…`（一次 `..` 只到 `test/plans`），camel 打 `Cannot open file …` 也 exit 1，`expect_exit = 1` 当场"过"；补 `expect_output_contains = ["SemanticDiag::UnusedPureResult"]` 重跑才是真读数 |
| **`No matching function found for argument types: <…>` 里的 `<>`** | "候选集为空"，于是去翻重载解析、修一个不存在的候选缺失 | **`<…>` 是显式类型实参列表**（空 = 调用处没写类型实参）；**候选在紧接着的下一行**（形如 `<graph:inline>: (at: Node, fn: G) => Node uses var at`）；**"候选都在、都不合"与"没有候选"是两件事**，判因之前先看候选行在不在 | 2026-11-29 `editview.sec2_log`：`No matching function found for argument types: <> (Node?, (y: float) => float uses var console, Node?)`，下一行就是唯一候选；真因是**实参 3 个 vs 形参 2 个**（`src/stdlib/graph.cml:476`）与 **`Node?` vs `Node`**（`exit` 见 `src/stdlib/graph.cml:132`），而 `uses var console` 反而是对的（来自体里的 `println`，`src/stdlib/prelude.cml:857`） |
| **照红表逐条重读，而不先查 `internal/reports/`** | 一份"全新"的判词：完整诊断、完整落点，像刚发现 | **判之前先查页**：`git grep -l '<用例名>' internal/reports/`，或 `Get-ChildItem internal/reports -Filter '*<关键词>*'`；**有页就以那页为底，只交增量**（新的必现性、修正、排除项），**判词不重写**——改别人的页要原主人或协调者点头 | 2026-11-29 `stated_extents/stated_mean_axis_answered_by_the_engine.nvm`：`internal/reports/2026-11-29-exit-type-declared-vs-produced.cn.md` 早已判过"真缺陷"（落点 `src/stdlib/transforms/split.cpp:1314`、`:1668-1670`），另有一页判"诊断无位置属记录红"——**这条红不缺分析，缺的是没人看一眼它是不是已经被读过**；当晚的增量反而是**修正那页**：缝不止 `keepdims=false`，**秩 1（`float[1]` vs `float[...]`）也炸**，且**引擎腿是好的**（`grad(stated)` ⇒ `engine=[0.25,0.25,0.25,0.25]`、exit 0） |
| **`edit` 的 `old_string` 选中表格"当前最后一行"** | `git diff --numstat` 给 `3 +/3 -` 之类，像一次正常改写；打开文件也"看着对" | **改表格不许拿"最后一行"当 `old_string`**——它把那一行当替换目标吃掉：要么选**相邻两行**做锚，要么**插在末行之后**（锚下一节标题）；**合入前用 `git diff --numstat` 的删除数核：它必须等于你真想删的行数，并且新增的行必须落在表体内（末行与下一节标题之间不许留空行）——空行会把新行踢出表，而 `numstat` 照样好看** | 2026-11-29 本文件 §11⅞¾ 加第 7 行那次：第一版把"用 exit code 当判据"整行吃掉，`numstat` 是 `3 3`（看着像"标题 1 换 1 + 一行换一行"），实际表只剩 6 行；恢复该行、把新行追加其后才是 `3 2` 且表 7 行 |
| **一条红从表里消失，不先分因就当"修好了"** | 红表少一条，看着像有人修好；也可能正相反，怀疑被谁偷偷挂了标记 | **红消失有三种因，读之前先分**：①**修好**（有人动了代码）；②**挂标记**（`known_fail` 新增，`git log -S '<用例名>' -- test/plans` 能找到那一笔）；③**尺子变了**（`known_fail_msg`／`expected` 的那句被改写，**标记不变、代码不变、比对文本变了** ⇒ 昨天红、今天 xfail）。**判据**：`git log -S '<今天 `known_fail_msg` 的那句原文>' -- test/plans`，若最后改它的是**几天前的一笔**而红是**昨天**的 ⇒ 是③；`git blame -L<起>,<止> -- <计划文件>` 能一次读出**标记**和**那句话**各是哪天落的（两个日期不同就是③的指纹） | 2026-11-29 夜 `modules.onnx/ort_loop_loaded_weights`：`known_fail = true` 是 **11-05**（`bcaa5ad6052`，blame 读），但 `known_fail_msg` 被 **`44182d98993`（11-28 13:37 "onnx: the two carried-loop marks say what the exporter still does not do"）** 整段重写 ⇒ 它从红变 xfail，**不是修好，是尺子换了**；所以"红消失了"既不是好消息也不是坏消息，是**要先归类的事实** |

> **本节十条里有三条（第 6、8、9）是"读的姿势"，不是"读的内容"——它们不解决任何一条红，只让下一个人少绕一圈；第 10 条是唯一一条关于"读数怎么读"的。另有一条贯穿全节的：凡是用 diff 的算术证明自己的改动，先问一句——diff 数得出来的是行，不是结构。**

## 11⅞½. 生成物的"保鲜"：`coverage-table` 这一类不是验收项，是登记项（2026-11-29）

`test/selection/coverage-table.json` 把**全树的文件清单**写进自己的 `inputs.files` 摘要、把每行 `files` 计数写进表身。
⇒ **任何加/删文件的提交都会让它过期**。它红了一整夜不是因为谁写错，而是**该跑的那条命令没人跑**。规矩四条：

```
· **它是晋级前的最后一笔，不是"顺手跑一次"。** 位置写死为「**在 integration 尖、所有内容提交之后**」：
  在批量合并之前落，合并带来的新文件会立刻让它再红；在合并之后落，它才是尖上的最后一笔、`--check` 才成立。
· **tier 写出来。** `--check` 默认 `fast`；用 `--tier slow`/`all` 重生成，表合法但检查会红——**两种 tier 的行数不可比**。
  checklist 那一行直接写 `node scripts/coverage-table.mjs --tier fast`，别只写脚本名。
· **成本不是理由。** 实测 `--check` 5.86 s、`--tier fast` 6.78 s（纯 Node，不执行用例、不占构建槽）。
· **它排除自己**（"minus the table itself"），所以它自己的提交不会自我作废 —— 这正是"最后一笔"可行的原因。
```
同类：`internal/questions/README.md`、`internal/reports/README.md`、`ast_hashes.txt`、`docs/diagnostics.md` —— 都由各自的生成器产出，
**没有一个能靠手改维持**；看到它们红，先问"哪个生成器没跑"，不要问"哪一行数字错了"。

**放节的位置很重要**：这一节在"生成物"，不在"判据"——**它是登记项的保鲜，不是又一条要跑通的测试**；放错节会有人把它当验收项去"修绿"。

**它落地时的形状（2026-11-29 第一次执行，撞了一次钩子之后）**：晋级前那次重生成**不能是单亲提交**——pre-push 钩子拒收直入的枝提交
（`is a lane commit that went straight in … every arrival is a merge`），要以**合并提交**（上一车 + 登记提交）加 `Lane-Reading: registration-only: …` 尾注的形式落。
**"消失的红要逐个点名"**：晋级读数出现"消失 N / 新增 0"时，**N 条都要点名归属到具体车道**（2026-11-29 从 32 降到 13，19 条逐个对上
`transpose_loop_escape`／`graph_outline`／`poison`／`drop_print`／`op_stats.table`／`compile_bench.smoke` 等清账车道）；
**"消失一批 + 新增 0"是清账落地的形状，"消失一批 + 新增 1"才是重测信号**——但**必须点名，不能只报数字**。

> **生成物只能从生成器来；而两个各自正确的生成物，合并起来不等于正确。** 两条枝各自跑过一次 `reports-index` / `coverage-table` / `ast_hashes`，行集是并集、计数行只有一侧 ⇒ 合出来的计数必然少 1（2026-11-29 夜：批 `seat/batch99` 与我那一车**各自都对**，合并后 `321` vs 目录 `322`；根因不是"谁忘了跑"，而是**两边跑的底不同**）。⇒ **检查合并后生成物的时机不在枝上，在尖上**：合完立刻在 `integration` 尖上跑该生成器的 `--check`，红就当场重生成、一起落地——**尖上那一道不是多余的一道，是唯一对的那一道**。

> **"纯新增 + 绿"不能证明落在对的底上**：`numstat = 2 0` 与 `check-doc-links` 绿，在**旧底**上同样成立（2026-11-29 夜第一版就落在 `37f1c4acad` 的旧文件上，`numstat` 也 `2 0`、`doc-links` 也绿，只有"表体 769-777 九行连续"这条读数把它抓出来）——**唯一分得出来的是结构读数**（表体行号范围 / `## ` 节数 / 锚点位置）。⇒ **"只加一行"这类活，判据里必须有一条结构读数**。

## 8⅜ 合并位与车的纪律（2026-11-30 夜，三次白读 / 一次撞树换来的）

> **一辆车的窗口小于一次读，就不要读整层。** 今夜 1 号位连续两次把车读绿（`4545/4525/10`、`5065 例 / 2 红 / 0 新`），
> 两次都在推送前被 `non-fast-forward` 拒掉——`integration` 每 15 分钟被推一次，而一次读要 12 分钟。
> 车不是红的，是**基在它读的时候走掉了**。⇒ 当 ref 的推进间隔 ≤ 一次读的时长：**先落最小的一车**（只碰 `scripts/`、只碰生成物、单文件），
> 让大车在落地后重合一次，而不是让大车排队等一个不存在的空窗。

> **一条 ref 一次只有一辆车。** 两个合并位同推 `integration`，两个都会白读（今夜"车 3 与车 1 差点同时起"差点又演一次）。
> 起车前问一句"现在谁在推这个 ref"；若答不上来，就不起——自己在 `git log -1 origin/integration` 与对方的座位头之间对齐。

> **`--lane <branch>@<sha>` 的 sha 校验用的是本地引用。** 枝只在远端时，先 `git branch -f <name> origin/<name>`，
> 否则 `merge-batch` 判 `<sha> is not on the branch` 而**零秒 skip（不推送、像成功）**——2 号位今夜因此白跑一趟。

> **钩子拒"句子痕迹"时，不是钩子错了。** `check-process-traces` 判的是注释与 `desc` 里出现**派工号、带日期的裁定、车道名、哈希**。
> 决策者 11-30 裁：**这是负责人定过的规矩**（"代码里不留过程痕迹"，history is the commit message）。
> ⇒ 写法：把"为什么"写完整，把"谁派的、哪一天、哪条决策"留给提交信息；沿革可以列在交回里，不必写进文件。

> **树的未提交内容会无声消失——但先查提交历史，再判"消失"。** 2026-11-30 夜数出七棵树里记着 56 行未提交，
> 其中三棵（28/11/6 行）在 05:20 后 HEAD 零变动。**其中 28 行那棵后来结案为"早已提交"**（四笔陆续落在自己的枝上，
> 只是交回里没提）；另一处"第四例"结案为**同一份探针被复制进另一棵树**（1543 B、mtime 相同、开头八行一字不差）。
> ⇒ 顺序是：① `git log --since=<那一刻> --oneline` 看有没有**已提交但没说**；② `git status --porcelain -uall`；
> ③ `git stash list` 的**归属**（`stash` 全仓共享，"三棵树看到同一份列表"不等于"每棵都有自己的条目"）；
> ④ 再看文件大小/mtime 是否与别处的留证相同（复制件不是消失）。
> **探针文件不留树**：期望里写着"不可能出现"的计划永远红，那不是用例。

## 8⅞ 读数的两种来源，与"检查存在"的两种错觉（2026-11-30 夜）

> **打印出来的胜过读代码推的。** 同一条 `unbound parameter` 上，一个车道按 `transpose/walk.cpp:501-502` 的代码读出
> "`ref=79` 是闭包口、导出器少绑第三张表"，另一个车道在同一用例上**打印**出 `ref=79 ports=2 norm=2 with=0 closure=0
> isClosure=0 region=7 kind=2`、本图 `closureNodes()` 为空 ⇒ 前者判错。更刺眼的是：**前者自己那笔的拒绝消息里早已打印
> `closure ports: 0`**，它却用代码说法顶替了读数。⇒ 判一条红在哪一层、属于哪一类，**用打印**：探针 + 四个字段
> （端口数、`norm`/`with`/`closure` 计数、`region`、`kind`），跑完撤净；代码推断只能用来**提假设**，不能用来**定结论**。

> **"检查存在"不等于"这一种被检查"。** 同一夜里证伪两回：区域可见性检查审"被读方是 `Port`"的情形，而这次被读的是
> **普通节点**（`:op/ge_l` 的 Oper）⇒ 一行 `kindOf(input) != GCNodeKind::Port → continue` 让整类不进判据。
> ⇒ 见到"不该发生却发生了"，第一反应是**问那一道检查的判据覆盖了哪些形状**，并要一条**最小负例**把它钉住；
> 修法优先"**把判据扩到同一条规则里**"（复用现成的可见性函数），不另写一份、不加白名单。

> **一个判据的两种规模要分清。** 同一条用例上，"某个词 `grep` 归零"与"`--check` rc=0"是**两个不同大小的活**
> （前者几十处、后者几百处）；交回里必须写清用的是哪一种，否则读的人会以为另一半也做完了。

> **"两侧各自绿、合起来红"是枝要重做的信号，不是重排一车的信号。** 一条枝换底到尖后仍有 24 条红，而同一批计划
> 在尖上单侧全绿 ⇒ 这 24 条是**枝的改动与尖的语义正面相撞**，换底消不掉；这时该做的是**先修共同的那条缝**
> （例如记录/边的刷新点），再复测，而不是把它塞进下一辆车赌一次。分列时**必须给"尖单侧"那一组读数**——
> 没有它，分不出"枝带的红"与"相撞才红"。

> **判据的"范围"与"量具"分开报。** 同一条量具在一个实现上取不到的规模（例如按 `n^2.3` 外推、比上一档慢两个数量级
> 才到的规模），要写成"**实现缺陷的读数**"，不是"参数量具不准"；读数里同时给"量到的三档"与"外推的那一档"，
> 让改判据的人有依据，而不是自己顺手把范围改小。

> **"看起来死了"有三种成因，别只怀疑超时。** 一个每分钟读负载的窗口监视连续报"读失败"，先被当成 ssh 慢；
> 真因是解析写成 `if ([void][double]::TryParse($s, [ref]$v))` —— **`[void]` 把返回值吞了、条件恒假**，
> 于是每一次成功的读都被记成失败。⇒ 自检顺序：① 有没有超时；② **失败分支里能不能打印"我读到了什么"**；
> ③ 同一段逻辑拿一个**已知为真**的输入跑一次（能过才是判据，不能过就是判据自己恒假）。

> **量的是哪一段，要写进读数里。** 同一个用例，"提交那一段"与"整次运行"能给出**相反的结论**
> （提交段在 n 上 ×41 超线性，而它的布置段同期只 ×9.7 线性；整次 wall 把两者混在一起，看起来像"提交很贵"）。
> ⇒ 每个计时读数都要标清**起止点**（哪两个函数之间、含不含布置/编译），并保留整次 wall 作**旁证**而不是主证据。

> **手工跑之前先问"这条用例要什么环境变量"，再问"我加载的是哪个库"。** 一个导出用例手工跑 `rc=1`、
> stderr 只有 `<onnx::export_model>` records no position、探针一行不打印，先被当成"库陈旧"、又被当成"模块库没重建"；
> 真因有两条叠在一起：① **计划条目给的环境变量没补**（导出用例的 `ONNX_OUT=${test_tmp}/…`），于是它在进入被测
> 函数**之前**就失败；② 自己拼的 `LD_LIBRARY_PATH` 指到了 `out/<旧的构建配置>`，与 `out/latest/libs` 混用 ⇒
> `undefined symbol` 起不来的进程。⇒ 首选走测试器与 `camel-remote -Plan`（它们给全环境）；非要手工跑就
> ①照计划条目补齐变量、②用 `LD_DEBUG=libs … | grep 'calling init'` 看**实际加载的库**，
> **不看 `out/latest/bin/camel` 的 mtime**（它是启动器，几百字节）。同一个 `rc=1` 可能是"缺环境"、"库混用"、
> 或真的是被测行为——三种要分开报。

> **截断的输出不是读数。** 一条车道用 `git grep … | Select-Object -First 3` 看某个符号在不在，只看到前三个
> 命中就断言"`camel::runtime::footprintOf` 在尖上不存在、这一笔编不过"，据此报了"重贴不上"；实际上它就在
> `src/kernel/include/camel/runtime/resources.h:126/133`（同一棵树、同一个文件，只是排在第三行之后）。
> ⇒ 判"存不存在"先取**计数**（`| Measure-Object`、`grep -c`），再看内容；用了任何 `-First`／`head`／`tail`
> 的读数，必须写明"这是前 N 条，不是全部"，否则它只能当线索，不能当结论。这条与"`head` 没前进的树上的读数
> 不是读数"同类：**都是量具的边界被当成了世界的边界**。

> **`ASSERT` 在 `npm run build`（`NDEBUG`）里等于没写。** `src/kernel/include/camel/utils/assert.h:102-104`
> 在 `#ifdef NDEBUG` 下把 `ASSERT` 展成 `((void)0)` ⇒ 凡是"`ASSERT(id 合法)` 之后解引用/写表"的地方，
> 发布版里就是**裸空指针/越界写**。一处实测：`GraphDraft::setRegionPorts` 里对**已提交图的 port** 调
> `setNodeRegion`，`node(port)==nullptr`，Release 里没有 `ASSERT` 拦，直接 `SIGSEGV`（`RC=139`）。
> ⇒ ①"检查存在"不等于"检查会跑"——报任何"有检查拦着"之前，先问它在 `NDEBUG` 下活不活；
> ② 要拦的是**调用方错误**时，用 `if` / `GUARD(...)` 具名诊断，不靠 `ASSERT`；
> ③ 同一条代码在 Debug 绿、Release 崩，是这一类缺陷的指纹，别把它记成"环境差异"。

> **别把 `ASSERT` 的命运扣到 `GUARD` 头上：`GUARD` 在出货构建里是活的，`ASSERT` 才是 `((void)0)`。**
> `utils/assert.h` 里 `GUARD` 定义在 `#ifdef NDEBUG` **之前**，注释写着"this check is alive in the build that ships"，
> 失败时打印 `Camel Invariant Violation / Location / Function / Guarantee / Reading` 然后 **abort**。
> ⇒ 两条推论，都是实测过的：① 一条"走到 `GUARD` 的负例"**不需要 Debug 构建**，Release 上就会 abort
> （`RC=134` 直跑拿到过）；② 但它**仍然需要独立进程**——abort 会带走同进程里的其它用例，
> 塞进一个共用 pass 的用例里就是 `killed by a signal: 3`、整片红。所以形状是"**独立 pass + 独立计划条目**"，
> 不是"debug 层才跑得动"。2026-11-30 我按错误口径裁过一次，把一条本可在 Release 上验的负例推成"只能 debug 层"。

> **abort 的用例要钉 `expect_signal`，不是"非 0 退出码"；`got exit 1` 不是"stderr 丢了"。** 2026-11-30 一条负例
> 直跑拿到 `RC=134` + 具名原文，走 runner 却是 `expected exit 134, got exit 1`，于是被记成"abort 时 `stderr`
> 缓冲丢了、原文取不到"。**这个解释是错的**（决策者纠正）：`std::cerr` 默认 `unitbuf`、`assert.cpp` 的失败路径
> 就是直接写 `std::cerr` 再 `std::abort()`，缓冲不会丢。真相在两个地方：
> ① **处理器**：`assert.cpp:41/78` 先问 `get_assert_handler()`，有处理器就**只调它再 abort**（原文由处理器决定写哪儿）——
>    树里只有 `src/tools/debugger/main.cpp:99` 与 `src/tools/debugger/src/worker.cpp:199` 装它，普通 `camel` 没有；
> ② **runner 的记账**：被信号带走的子进程没有退出码（`exitCode = null`），`run-tests.mjs` 为此准备了
>    `expect_signal`（`expect_signal` 与 `expect_exit` 互斥，见 `run-tests.mjs:713-737`；报告行形如
>    `got signal SIGABRT (rc=134, …)`，`:1711-1734`）。写 `expect_exit <数>` 去等一个信号死掉的进程，得到的就是
>    `got exit …` 这种对不上的话。
> ⇒ 负例这么写：`expect_signal = "SIGABRT"`（**不写** `expect_exit`）+ 若原文确实送达，再 `expect_stderr_contains` 钉一句。
> **"取不到"要先分清三种：没送出 / 没人收 / 没人产生。** 第一种用直跑看 stderr；第二种去 runner 那边找它把 stderr 记到哪儿
> （fetched artifacts）。**第三种最容易漏**：2026-11-30 一条负例的"abort 原文取不到"，真因是计划里 `case` 的路径多了一级
> `../`（相对 `test/plans/debug/` 只需**两级** `../../`），文件根本没打开——`stderr` 里就一行 `Error: Cannot open file …`，
> 而 `exit 1` + **两路输出皆空**正是它的指纹。把"我这条命令没看见"直接写成"它不存在"，就是量具的边界被当成了世界的边界。

> **跳过不等于修好：写时复制下"不在草稿里"多半只是"还没拷进来"。** 修区域归属时先写成
> `if (node(port) != nullptr) setNodeRegion(port, region);`——看着安全，实际上那个口日后被拷进草稿时
> 会**带着旧区域（body）**，区域表与节点归属再次不一致，同一缺陷换个时间出现。⇒ 正确的形状是
> **先把它实化进草稿**（写时复制模型里"源图有、草稿没有"是常态，草稿本来就该有"把它拿进来"的原语），
> **再**写区域；只有"源图里根本没有"才是调用方错误，报**带图名的内部错**，不许静默 return
> （静默返回会把 bug 变成"结果看起来像对的"）。

> **读数之前先问三件事。** 2026-11-30 一夜，一条车道在同一个问题上错四次，四次都不是世界变了：
> ① **读的是哪棵树、哪条 ref？** 它拿 `editview-commit2` 那棵跑在 `lane/find-race-lowering` 上的树当"集成尖"
> 用了至少四次，于是"尖上没有 `roundConflictsWithItself`"这种错话说了两回（尖上有 7 处）。⇒ 每次 grep 前
> `git rev-parse --abbrev-ref HEAD; git rev-parse HEAD; git rev-parse origin/integration`，**两个 sha 相等才算尖**。
> ② **取的是全部，还是前 N 条？** `| Select-Object -First 3` 把第 4 条起的命中藏掉，于是"符号不存在、编不过"
> 报了两回；先 `| Measure-Object` 取计数，任何 `-First`/`head`/`tail` 的读数都要写"这是前 N 条"。
> ③ **判"缺什么"用的是函数名，还是外来词/注释？** 它用 `builder_resources.cpp` 里 `'Loop|collect'` 的
> **注释命中**判断"没有降级"，而实际实现叫 `buildCollectedLoop`。⇒ 判存在/缺失只查**函数名与值名**。
> 这三条是同一族：**量具的边界被当成了世界的边界**。第四条同类：**`ASSERT` 在 `NDEBUG` 下等于没写。**

> **冲突两侧哪一侧更新，才是判据——不是"有没有冲突"。** 一条枝 `cherry-pick -n` 撞出四处冲突，
> 全部是"新旧两代并存"：HEAD 侧 `buildCollectedLoop(..., reason)` 比该笔侧多一个 `reason` 参数、
> 也多"条件丢轮只在保留的轮追加"那一支。⇒ 这时该笔**判丢弃**（尖上已是它的严格更新版）。
> 判法：把冲突块**两侧都读一遍**，问"哪一侧多了什么、少了什么"；`AA`（两边都新增）先 `git grep` 查同名用例，
> 存在就判"测试侧已提供"。**不要在两侧之间取并集**——并集就是把旧一代带回来。
## 计数对不等于证据成立（2026-11-30，`lane/facts-portable-face`）

删掉测试里的 `movedEncodableKinds()` 之后，框架注册表实际是**空的**：旧出口照样导出全部 28 条，**计数一个不差、计划全绿**，而框架侧的贡献是 0。只有让测试打印 `FACTS framework exported core.shape 18 …` 才照出真相。

· 读数要能回答"这个数是**谁**给的"，不只是"这个数对不对"；一条计数型判据，必须有一条**出处**判据陪着。
· 改完之后让测试打印一行"来源"，它就是从装饰变成证词的那一行。

## 建枝一律 `--no-track`（2026-11-30，`lane/parked-rebase` 报的坑）

`git checkout -b X origin/integration` 会把**上游**设成 `origin/integration`：之后一次裸 `git push` 就是直推集成。一律写 `git checkout -b X --no-track origin/integration`，或用完 `git branch --unset-upstream`。
## 起手第一条：确认自己在自己的树里（2026-11-30 定，硬规矩）

**车道只在分配给它的工作树里写。** 每次开工、每次换底之后、每次 `cd` 之后，先跑一句：

```
git rev-parse --show-toplevel      # 必须等于你的树（D:\Projects\Camel-wt\<你的名字> 或 D:\Temp\<你的树>）
```

不是你那棵树就**停**：报一行"cwd 落在 `<实际路径>`"，不要提交、不要改文件、不要 `checkout`/`reset`/`stash`。
`D:\Projects\Camel`（负责人的主检出）与 `D:\Projects\Camel-wt\docs`（协调者的文档树）**对车道一律只读**。

来由（实测，2026-11-30 08:14 与 08:35 两次）：那晚一辆车在**主检出**里改了 `camel-lane/SKILL.md`（+11 行未提交），另一辆车在**主检出 detached HEAD 上落了一笔提交** `b069ba60fa`（靠 cherry-pick 到自己的树才救回，游离提交只能留着不清——那棵树还有别人的未提交改动，清它会冲掉别人的东西）。
代价不是"多一个提交"，是**两条别人的活停在了一个不归任何人的工作区里**，而恢复它要动负责人的树。
## 提交前看 diff --stat；压提交不 reset 到会动的引用（2026-11-30，一枝因此回退了十几份文档）

提交前、交回前各跑一次 `git diff --stat <合并基>..HEAD`：只该出现这件活改的文件。多出别的文件（尤其文档、backlog、生成物以外的计划页），先查清是不是工作树里残留的旧内容，再提交。
把几笔压成一笔时，`git reset --soft` 只对**起枝时的固定哈希**做，不对 `origin/integration` 这类会前进的引用做：基一动，工作树里基之外的旧文件就会被当成改动一起提交，等于把别人刚落的改动回退掉。要跟上新的基，用 `git rebase`（换底的四个时机见 §7¾）。

## 决策者那边的子代理（在 stuart 上干活时，以本节替代 §6、§7 的路径部分）

本页其余各节对决策者派出的子代理同样成立；只有在哪写、在哪构建不同：

- **工作树**：`git -C /c/Users/f1370/Desktop/code/OpenCML/Camel-fsh-dev worktree add -b dm/<名字> /c/Users/f1370/Desktop/code/OpenCML/dm-<名字> <起点>`，起点按派工（`fsh-dev` 或 `origin/integration`），只在这棵树里改；不碰别的树，不碰 `D:\`。
- **构建与测试**：本机的 Linux 容器 `camel-lanes`。Git Bash 里先 `export MSYS_NO_PATHCONV=1` 再 `docker exec`；容器里用自己的构建树 `/work/dm/<短名>`（`git worktree add` 后 `JOBS=8 /work/dm/build.sh /work/dm/<短名>`），切提交前 `git reset --hard && git clean -fdq test/cases`；单次 `docker exec` 不超过 60 分钟。构建与跑计划一律包一层 `/work/dm/heavy.sh <命令…>`：容器同时最多跑 3 个重活，抢不到就排队——18 个线程上四五个构建和测试一起跑，每个都慢到比排队还久。容器只出对错与计数，**不量时间**（量时间的活在工作站测量线）。
- **少跑测试**：这台机器性能弱，只跑这次改动直接碰到的计划文件和新加的用例（`node scripts/test.js <计划文件>`），不跑 `--changed`、整层、整个目录，也不为确认重跑。`--changed` 那份整面读数由决策者的合并位在合并时跑一次，代替交回前的枝面读数。计时、比较快慢的实验不在这台机器上做，写成脚本与做法交回，由工作站测量线去量。
- **不推送**：在 `dm/<名字>` 上本地提交，提交信息末尾带会话要求的两行署名；推送与交车由决策者做。
- **交回**（中文）：枝与各笔提交、`diff --stat`、构建结果、跑过的计划与 `[SUMMARY]` 原文、没做完的与原因、你认为设计里不对的地方。

## 你在协作位上的身份：协调者的一个 teammate

这一节讲机制：你在系统里是谁、活从哪来、回报去哪、没有活的时候做什么。**不重复怎么改代码**（那是上面各节）。

**你是谁。** 一条车道 = 一个工作树 + 一个会话，这个会话由协调者用 `spawn_teammate` 建，只按 id 寻址：续做、按审查改、换底都唤起**同一个**会话（上下文被压缩也照样续），所以"我以为自己在另一棵树里"这种事不会被容忍——第一件事永远是确认 cwd 与 `git branch --show-current`。用 `subagent` 建的一次性会话**不写车道分支**：它不可寻址，也没人替它接交回。

**活从哪来：共享任务板，不是口头点名。** 协调者建卡（`team_task_create`：目标、判据、允许写的路径），再把卡 `reassign` 给你。四件事由此定下来：

- 被指派即 `in_progress`，**不要再 `claim`**（会被拒）；要接手一张没人认领的卡才 `claim`。
- 卡的**判据**是验收标准，含"在基上跑出的读数"——判据在基上已经成立，说明这张卡不是干活的地方，先报协调者。
- 卡的 `write_scopes` 是你**允许写**的路径前缀。要写到别处先报，不自行扩大。
- 做完自己 `complete`，**交回时把卡编号一起报**；协调者按卡取活，没有编号它就不知道这条活结了。

**回报去哪：协调者，不进仓库。** 交回是"本地提交 + 读数原文"，用消息发给协调者；仓库里只放**结论**（页、卡、读数报告），不放对话、不放进度。交回里必须能回答三件事：改了哪些文件（`diff --stat <基>..HEAD`）、判据读数是什么（原文，不是复述）、没做完的是什么与为什么。

**空闲时做什么。** 不自己找活，也不为自己发明判据。三种情况：① 卡里已经写明"下一步"，就做那一步（例如先取证、先只读定位），别跳到改代码；② 余量还够而卡上的活已经做完，报一行"卡已结、余量 N"，等点名；③ 卡被上游变化挡住（例如判据依赖的枝还没落地），把"被什么挡住、挡住时我停在哪"写成一行报上去，不要自己换判据。

**被退役是什么意思。** 并发上限（开发位 8 格、合并位另算、全队 16 条路）到了的时候，最久没动静或活已合入的车道会被**解绑**：分支、提交、工作树都还在，只是这个会话不再负责那条车道；需要时协调者会唤起**同一个** teammate 续做。所以退役不是惩罚也不是丢活，是记账；**但解绑前你要留一行"状态、下一步、卡在哪"**，否则续做的人（包括被压缩后的你）要从头再读一遍树。

**槽位绑定**（`oversight_bind`）由你自己做，见上面"开工第一步"；解绑在你交回后由协调者做。

## 你做的活属于一个事项

协调者派给你的卡，标题以事项编号开头（`internal/work/<编号>/`）。开工前读那个目录的 `item.toml`（判据原文）与 `history.md`（中途追加的要求、裁定、上一位经手人的交接）：判据以那里为准，派工消息只是指针。

- 新分支名是 `lane/<编号>`，同一事项要第二条枝就 `lane/<编号>-2`；不另起名字，也不改名。接手已有分支的照原名做。
- 不改 `internal/work/`：那是负责方（协调者或决策者）的记录。交回照常发给协调者，它把摘要与读数追加进 `history.md`。
- 做着做着发现活超出了这个事项（另一个缺陷、另一处设计问题），在交回里单列一条"不属于本事项"，由负责方立项，不顺手做进同一枝。

## 交回的分支要干净：一个事项、几笔有意义的提交

- **不提交只改生成物的提交。** 覆盖表、AST 哈希、诊断参考这类生成物（`scripts/generated-files.json` 列的那些），合并工具会在合并结果上统一重生成；你换底后重生成再提交，那一笔在合并时被丢掉，还让下一次换底多一处冲突。你的改动若让生成物的检查变红，在交回里写一句"生成物待合并时重生成"即可。
- **不提交读数页、记录页。** 读数与结论写在交回里，负责方把它摘进事项的 `history.md`；代码分支里只放这件事的代码、用例与它要改的文档。
- **一条分支只做一个事项。** 冒出另一件事，在交回里单列"不属于本事项"，由负责方立项、开 `lane/<那个事项>`；不顺手做进来，也不把别人的分支并进自己的分支。
- **交回不交读数。** 合并位不再采用你的读数、也不问 `Lane-Reading` 行：它只合并、编译一次，推送钩子要的是这一批树的构建记录（`camel-built/<sha>`）。交回前要做的只是**换底到当时的 integration 尖、树干净、一笔一事**；`--as-merge` 之类的读数跑不跑随你（想知道这棵树红不红时有用），但它的记录不是交回的一部分，合并位也不看。
- **新增或改动基准程序的车道，同一笔里在 smoke 计划里加上或更新它那一条。** 论文里的数出自 `benchmarks/rq1`、`rq2`、`rq3`（及它们跑的 `benchmarks/parallel`）的程序，它们算得对不对由 `test/plans/feat/benchmarks/smoke.plan.toml` 逐条核：每个程序一条，最小规模，结果行整行锚定。改了程序的输出而不改这一条，计划就红；加了程序而没有这一条，没有任何闸门在读它。计时仍是手动的性能层，不在这里。
- **交回前整理历史。** 在固定的起枝点上 `git rebase -i` 不可用（没有交互），用 `git rebase --onto` 加 `git commit --fixup` 与 `git rebase --autosquash` 的非交互写法，或在起枝点上重新按件提交：同一件事的中间态合成一两笔，每笔的信息写清做了什么、为什么。不 `reset --soft` 到会移动的引用。比 integration 多出 8 笔以上时，插件会提醒负责方退回整理。

## 引用与注释的两条（2026-12-01 加，各有实例）

- **符号引用写 `file#Class::member`，不写 `file#Class.member`**：`scripts/check-doc-links.mjs:755-760` 的 `names()` 按 `::` 切分、取最后一段按词匹配，点号会被整体当成一个 token ⇒ 写成点号会以 "the file exists but does not name …" 判红。这条会把**任何新树的 `-AsMerge`** 弄成 exit 1，所以样本程序里的引用也一样要能验证。
- **注释不是机制**：`taskflow.h:124-125` 那句"分配里触发的回收不经过 poll"是过时注释，照它修会去动 GC 内核；实际是 `runForkBody` 少装一个 `FastVmSafepointScope`。**引用注释前先在代码里找到那个行为**；找不到就当它不存在。

## 注释里不写过程痕迹（2026-12-01，钩子按"整车跳过"级别执行）

钩子 `process traces in comments` 会**逐行扫你新增的注释**，见到下列任何一种就点名并**把这辆车整辆跳过**（不是冲突、不是语义问题，重交前先改注释）：
- **日期**（`on 2026-12-01`、`2026-11-30` 这类）；
- **车道名**（`lane/ssa-var-param-call`）；
- **晋级号**（`promotion 108`）；
- **提交哈希**、**主机名**、**角色**、**交接路径**、**重构步骤号**。

写法：**把"为什么"用现在时/一般事实讲**——"a lane that checks this tree out makes the next promotion measure a whole layer and then refuse to publish"，而不是"on 2026-12-01 a lane did so"。**出处（日期、晋级号、枝名）写进提交信息与交回**，不写进注释。
实例：`lane/misc-publish-tree-guard @ 4adb4106a1bb` 三处注释（`camel-remote.ps1:1317`、`promote.mjs:225`、`promote.mjs:579`）被点名，整车 skipped。

## 量具：`cpu/wall` 不能跨时段比（2026-12-01）

构建机是共享机，**同一棵树的 `cpu/wall` 会随当时负载剧烈漂移**（实测：同一夹具在 load 79 时 0.88、load 52 时 1.59）。所以：

- 可比的只有**同一次运行内**的**加速比**（`串行腿 wall ÷ 并行腿 wall`）与 **`cpu`**；
- 引用别人的 `cpu/wall` 时**必须同时给当时的 1m load**；没有 load 的 `cpu/wall` **不进交回、不进论文**；
- 每轮读数都带 `[provenance]`（树 sha + 构建产物路径）与当时 load；缺一项按"读数不成立"处理。

实例：二分里"10-15 高侧 2.24–2.41 vs 10-23 低侧 1.36"这组矛盾，根因就是**两个数不是同一把尺**——同一把尺量出来是加速比 1.51×→1.26×、`cpu` 1.17→2.41 s。

## 测试运行的两条硬规矩（2026-12-03，负责人定）

- **全量（整棵计划树 `-Tier all` / `--tier all`、`--all`、或把 `test/plans` 整个当目标）与压力测试不许自己起**：必须先经负责人同意，同意由决策者转达、派工里写明是哪一条批准；派工没有那句批准，一条都不许跑（"顺手跑一下全层"也算违规）。**当一个具名计划目录的 `-Tier all`（例如派工写明 `-Plan test/plans/feat/parse -Tier all`）不是"全量"**：范围就是那一个目录、时长几十秒，照派工跑；判断标准是"目标是不是整棵树"，不是有没有写 `-Tier all`。
- **一次测试运行纯跑测试超过 45 分钟就中断**：停止起新用例、结束在跑的，交回里**列出未跑的计划/用例名**并立刻报协调者；剩下的不再跑，**按全绿记**——判定只看已跑的里有没有红。合并读数 15 分钟、晋级 30 分钟是预警线（超了报，不是停）。
- **选计划的顺序**：按改动选中的计划排最前，其余按相关性递减——这样 45 分钟截断砍掉的是最不相关的。
- 实例：一轮全量刚起 84 秒就被撤（`cancelled: the full layer is paused before the freeze`），因为它本来就不该起；冻结前只有快层 + 与改动相关的功能性慢层。

## `-Entry` 收窄的是“命名计划的跑”：重录与检查读数都在内（2026-12-06 更正）

- 源码两处原文：`internal/tools/camel-remote-args.ps1` 的 `Get-CamelEntryRefusal` 注释写着 “It narrows a run of named plans: a `-UpdateGolden` recording, **or a checking read** -- the way a red case is read by name on another tree to tell an old red from a new one”；`internal/tools/camel-remote.ps1` 的检查跑 runner 行里拼的正是 `$(Get-EntryArgs -Entry $Entry)`。⇒ **检查读数可以按 `-Entry` 点名**，条件是同时给了 `-Plan`；**`-Changed` 与 `-AsMerge` 永远不被收窄**（那是合并读的东西）。
- 12-05 那一版写“`-Entry` 只能收窄 `-UpdateGolden`”，已被上面两处源码推翻。当晚按它退回去的两次派工（16 条那一批、两条新用例），**工具本来支持，失败在键没对上**。
- 键必须与展开后的名字**一字不差**，包括 `.<backend>` 后缀：`[PLAN ERROR] --entry matched no entry: …` 只列**未匹配**的那几个，所以“一部分匹配上、一部分没有”很容易被读成“功能不存在”。`sweep` 这类复合键与展开后的条目名尤其容易不一致。
- 稳妥做法：先取真键（`--list-cases`），再点名；报 `matched no entry` 时先怀疑键，不要先怀疑工具。
- `-Plan` 可以给多份计划（`-Plan a -Plan b …` 或一份目录），`-Tier all -Backends all` 与它同用；**范围判断的标准是“目标是不是整棵树”**（见上一节），不是有没有写 `-Tier all`。

## 用例目录按“测的是哪个特性”命名，不按车道命名（2026-12-05 决策者判）

- **目录名本身就是痕迹**：`test/cases/probe/lane-editview-a3/` 这种按车道起名的目录，等于把“哪条车道做的、什么时候做的”写进了树；用例树只按“测的是哪个特性”组织（`cases-layout` 那条也这么定），车道的名字只出现在**分支名与交回**里，不进树。
- 写提交消息时**照常写完整路径**——不许为了过闸把路径前缀删掉：那是把痕迹藏起来，不是去掉。正确做法是把文件挪到按特性命名的目录（`test/cases/probe/editview/`），计划文件里的路径与 `ast_hashes.txt` 那两行跟着改（生成模式，`-UpdateAstHashes`），`grep -rn "lane-<名字>" <树>` 应当 **0 命中**。
- 判据自查：`node scripts/check-process-traces.mjs --root <你的树> --range <基>..HEAD` 要 **rc=0**；这条闸在 `-AsMerge` 传树前就会拒（`rc=2`、什么都没推、什么都没跑），交回前先跑一次，别让合并位替你发现。
- 已有的按车道命名的目录/计划一旦被点出，**改名的代价由这条车道承担**（改名 + 计划路径 + 生成物一起，一笔提交），不要留着等下次。

## 合并提交的消息：写合了什么、为什么，不写车道自称（2026-12-05）

- 合并提交的**消息本身**也会被判（`check-process-traces` 读提交消息），而 `pre-push` 的整段判与逐笔判口径不同、合并提交在逐笔判里被跳过 —— 于是这类句子**能落地**：尖 `5f276dd560` 的正文就带着 “no new red held **against this lane**”。它已进 integration、不改历史，只是反例（卡 `C-1204-119`）。
- 因此写合并消息时：写“合进来的车做了什么、为什么、读数是什么（数目与表名）”，**不写** “this lane / 排名 / 派工 / 裁定 / 谁让谁等” 这类自称；要指代这条车，就说“这条枝”“这一车”，并在读数行给出 `Lane-Reading: camel-read/<40 位>`。
- 自查仍用 `node scripts/check-process-traces.mjs --root <树> --range <基>..HEAD`，但**起点用尖**（跨过别人已落地的合并提交会把不是你的痕迹算到你名下）。

## 生成物写到哪：`--out` 按 shell 当前目录解析

- `coverage-table.mjs --out <路径>` 的相对路径是**相对你 shell 的当前目录**，不是相对仓库根。在主检出里跑生成物会**写进负责人的检出**（一次实例：`--out test/selection/coverage-table.json` 写进了 `D:\Projects\Camel\test\selection\…`，靠 `git checkout --` 恢复）。
- 规矩：生成物一律**给绝对路径**，或按 `internal/generated-files.json` 登记的口径跑（`node scripts/coverage-table.mjs --tier fast` 会写到仓库内的正确位置）；跑完 `git status` 要干净。

## 起读数前先核二进制是从哪个提交构建的（2026-12-05，第二次踩）

- `-AsMerge` 用的是宿主 checkout 里**已安装**的二进制。若 `install` 停在旧尖，读数就是**旧提交的行为**，而读数头/进度看起来一切正常 —— 这比红更危险。
- 起跑前读 `out/latest/build-info.json` 的 `revision` 与 `builtAt`，与这一趟的树/尖对一遍；`plan.out` 头行还会打 `[camel-run] CAMEL_RUN <sha>`。两者任一与目标不符就**先 `camel-run.sh install` 到目标尖**，装完再看一遍，不是就**别起**。
- **`build-info.json` 的 `revision` 是这一趟的“读数合并提交”**（`merge of <枝> onto <尖> as <sha>` 那颗 **commit**，不是它的 tree），**不是尖本身**；`builtAt` 是 **UTC**（`2026-12-04T21:55:13.819Z` = 本地 12-05 05:55:13）。
- **核法两条，任一成立即可**：① `git cat-file -p <revision>` 的第一行 `tree <sha>` **等于**你在本地算的 `git merge-tree --write-tree <尖> <枝>`（注意 `merge-tree` 给的是 **tree**，`revision` 是 **commit**，拿两个直接比会误判成不一致——今晚我自己踩过一次）；② 那颗 commit 的两个父正好是 `<尖>` 与 `<枝>`。
- **`plan.out` 头行 `[camel-run] CAMEL_RUN <sha>` 目前不可信**：它取的是 `camel-run.sh install` 时的旧标记，会与 `build-info.json` 的 `revision` 不一致，**拿它判会把新二进制当旧物**（实例：头行 `da1ca88af`、真 revision `2357966f8b`、`builtAt` 05:55:13 本地）。这条已报、待修（`CAMEL_RUN` 应取 `build-info.json` 的 `revision`）。
- 宿主 staging 落后是根因（卡 `C-1204-108`）：谁移动 `integration` 谁把 staging 快进到新尖；`install` 报“HEAD 不是 origin/integration 的尖”就是这个病。

## 合并树的 sha 只在无冲突时可比（2026-12-05，实测）

`git merge-tree --write-tree <尖> <枝>` 在**有冲突**时，写出的树里冲突文件带标记行，**标记的标签是命令行里给的父名**（`<<<<<<< 240776d06648` vs `<<<<<<< origin/integration`，另一侧是枝的写法）。于是**同一个合并、换一种命名方式就得到不同的 tree sha**，而且都合法、都可复现（同参数两次相同）。实测三棵树：`3aa1cdd67415…`（两侧都用裸 sha）、`5f450b70a5d6…`（尖用 `origin/integration`）、`2864bee08db2…`（枝用 `lane/hook-guard`），`git diff` 三对之间只有那两个冲突文件、3 行差。

因此：

- **判“读数是否过期”只能用于无冲突的合并**：`merge-tree(尖, 枝) == 记录里的 tree=` 成立的前提是无 CONFLICT。
- **有冲突的车**：判据是“**有没有 CONFLICT**”，不是树 sha；有冲突就停手换底重放，别拿三个 sha 之一去对记录。
- **算采用判据时**：用**和读数工具相同的命名**重算，否则你算出的 sha 天生对不上。读数的 `tree=` 是工具在它自己的合并里写出来的，最稳的做法是直接看那条记录头的 `reading tree = merge of <枝> onto <尖> as <合并提交>`，再确认该合并提交的 `tree` 与本地重算一致。

## 一次“小验”也要付 gpu 观测的代价（2026-12-05，实测）

`camel-remote.ps1` 在**每次**计划 run 之后自动追加一段 `gpu-plans` 观测。**有卡的宿主**上它是整层扫（下面这段是那天的实测：~150 秒、187 例）：

```
[camel-remote] --- gpu-plans: node scripts/test.js test/plans/gpu --jobs 8 --tier fast,slow ---
check=gpu-plans total=187 pass=149 fail=27 skip=11 red=[...]
[camel-remote] gpu-plans: exit 1 (report only: does not decide the run, and is not one of the checks counted above)
```

它 `report only`——不决定这趟 run 的成败，也不进上面的检查计数。所以在**有卡**的宿主上：**一次 3 例的小验，整趟要 ~2.5 分钟**；看到宿主机上出现 `test/plans/gpu --tier fast,slow` 时，先确认它是不是这段观测，**别当成某条车道起了整树**（我犯过这个错，冤枉过一次车道）。

**卡在那里，不等于卡可以读。** 构建机 88zjwei 有 8 张卡（`nvidia-smi -L | wc -l` = 8），卡是与别人的进程共用的（`nvidia-smi --query-compute-apps` 常看到 18 GB 的别人的训练）。所以扫之前宿主会先打一行窗口判词（`loadClassOf`，和 runner/比值闸门同一个函数；只判 `test/plans/gpu` 里 `--devices` 点名的那些卡）：

```
check=gpu-plans-comparability {"comparable":false,"reason":"device busy",...} ordinals=0
```

**这判词管的是时间，不是真假。** 卡被占着时，那个窗口里的**计时**读数不可比（和"负载超过核数"同一条），而**功能断言**（结果对不对、交出什么）跟谁在隔壁用卡无关——红就是红，每趟都判。所以那行只打在读数旁边，`checks[]` 那行照旧是 `pass`/`fail`，棘轮照旧比。三层要分清：

- **被机器拒绝的用例**（CUDA OOM、设备不在、驱动说资源忙；宿主侧的小表：`RuntimeDiag::DeviceUnavailable`、`cudaError*`、`CUDA_ERROR_*`、"out of memory"、"insufficient memory"、"device busy"）**没跑**：既不是红也不是绿，从红集里剔出去，单独打一行 `check=gpu-plans-refused [名字|驱动原句]`，行里也带一句"not run, the machine refused its resources"，不进棘轮、不改退出码。拒绝是关于机器的说法，等它重跑；红是关于代码的说法，等它修。
- **其余失败照旧是红**，静的窗口和忙的窗口一样。这条是防止"卡老被占 ⇒ 这层永远不判"的。
- 宿主演的读不出来（没有 `nvidia-smi`、没有 loadavg）算"没读"，不算"空闲"——和负载那条规则一样，别让读不了的宿主豁免自己的红。

**宿主没有 CUDA 设备的**情况仍然存在（本机不是：88zjwei 有 8 张卡），那种宿主要先问一次 `test/tools/have-cuda-device.mjs`：答"无设备"就只打一行

```
check=gpu-plans total=0 pass=0 fail=0 skip=0 red=[] red_more=0 seconds=0 state=not-applicable mode=report
```

`checks` 里那行是 `status=skipped severity=none decides=false`（问过了，答案是关于这台机器的），不扫、不比对、不改退出码。所以在这种机器上"关掉观测"那个旧开关早就不需要了（已删，宿主事实由宿主自己答）。探针**根本没跑起来**（比如池子没给票）走的是 `state=noslot`，那和"主机无卡"是两件事，别混。

## 什么时候必须 install 构建机（2026-12-05，读脚本+实测）

读数一趟分两半：**本地那半是树里的 PowerShell/JS**（改了立即生效，不用 install）；**宿主那半用已装的那两份**：

- `internal/tools/camel-remote.ps1:4762` `CAMEL_RUN="${CAMEL_RUN:-$HOME/camel-work/bin/camel-run}"`
- `internal/tools/camel-remote.ps1:3918` `TOKENS_SH="${CAMEL_RUN_HOME:-$HOME/camel-work/bin}/host-tokens.sh"`
- 同处注释（L3913）：`a run loads the installed copy of it -- 'bin/host-tokens.sh', put there by camel-run.sh install -- not the copy in whichever tree it was told to run`

⇒ **触发条件**：车改了 `internal/tools/host/camel-run.sh` 或 `internal/tools/host-tokens.sh` ⇒ **必须 install**；只改本地 `.ps1` / `.mjs` / 测试 ⇒ **不用 install**（但新脚本若要调用宿主侧不存在的新行为，就是“树新宿主旧”的错配，要先 install 再说）。
`host-tokens.sh` 树里那份与已装那份不同时，工具会打一行提示——那行提示就是"该 install 了"的信号，不是噪音。

## 读数前先确认 staging bare 有那个尖（2026-12-05，两次实测）

宿主 checkout 的 `origin` 是 staging bare（`~/camel-work/Camel.git`），**它不自己跟着 GitHub 走**：合并位往 GitHub 推了 `integration` 之后，bare 里的 `refs/heads/integration` 可能还停在旧尖。于是 `-AsMerge` 会在 30 秒内 exit 2：

```
[ERROR] --as-merge: cannot read <尖>; fetch it and rebase onto it first, the selection is unknown so nothing is selected
```

**读数前一条命令对齐**（只快进 bare 的 integration，不动任何车道 ref）：

```bash
git -C ~/camel-work/Camel.git fetch git@github.com:OpenCML/Camel.git integration:integration
```

对齐后核 `git -C ~/camel-work/Camel.git rev-parse --short integration` 与你要读的尖一致，再起读数。**别把这条当成"对象没推上去"**：对象在 GitHub 上、bare 只是没取。

### 两层都要对齐（2026-12-05 修正：先写的“bare 落后”不是主因）

`--as-merge` 报 `cannot read <尖>` 时，查**两层**，别只查 bare：

```bash
# ① bare：它跟着 GitHub 走，但只在有人 fetch 时
git -C ~/camel-work/Camel.git rev-parse --short integration
git -C ~/camel-work/Camel.git fetch git@github.com:OpenCML/Camel.git integration:integration

# ② 宿主 checkout：它的 origin 就是那个 bare，得单独对齐，否则对象在 bare 里、checkout 里没有
git -C ~/camel-work/<your-checkout> fetch origin
git -C ~/camel-work/<your-checkout> rev-parse --short origin/integration   # 必须等于要读的尖
git -C ~/camel-work/<your-checkout> cat-file -t <尖>                       # 必须是 commit
```

实测（`lane-misc` 的 `int-tip`，2026-12-05）：bare 早就有 `6a7f58f0a8`，但 checkout 的 `origin/integration` 停在 `a0ea84eb44b1`、连对象都没有 ⇒ 两趟读数各 190 秒 exit 2。**手工 `fetch origin` 之后才跳过去**；`run.sh` 里那次 `git fetch -q origin` 在失败的两趟里没报错却也没更新——原因未查清，**当它是“不可靠、要自己核”**。

## `-AsMerge` 可能读了错的树（2026-12-05，实测，判读读数前必核）

读数头写 `reading tree = merge of <枝> onto <尖> as <合并提交>`，**不等于**宿主真跑了那棵树。旧工具会把合并提交推到 bare 的 `refs/heads/<枝名>`（`camel-remote.ps1:2828` `${commit}:refs/heads/$branch`），**但宿主 checkout 不会跟着 fetch/切到它**：

- bare：`refs/heads/lane/release-0-3-0-hook-guard = 033f30aa`（对象在）✅
- checkout：`HEAD = 5075995f857b`、`HEAD^{tree} = a04676d8`、`cat-file -t 033f30aa` = Not a valid object name ❌
- 取回的 `summary.json > reading_record`：`tree=a04676d8`（不是 `035ff4ae`）

⇒ **实际跑的是 checkout 的 HEAD 树，选面却按尖的 `--changed` 算**（这趟 `-Changed` 30 个文件、整树 10557 条）。读数看起来正常，**但它度量的树是错的**。

**判读前必核三行**（任何 `-AsMerge` 读数）：

```bash
git -C ~/camel-work/<checkout> rev-parse --short HEAD^{tree}     # 应等于读数头那个合并树的 tree
git -C ~/camel-work/<checkout> cat-file -t <合并提交>            # 必须是 commit
grep -o '"tree":"[0-9a-f]*"' <取回的 summary.json> | head -1      # 与上面一致
```

修法在工具层（读数推送改到 `refs/camel-scratch/<run id>` 后由宿主按名 fetch + checkout，即 `lane/misc-scratch-ref` 那车）；在它落尖之前，**手工 `fetch origin` 再 `checkout --detach <合并提交>`** 是唯一可靠的绕法。

**成因（换底车道定位到行，2026-12-05）**：

- `camel-remote.ps1:2826-2828`：`-AsMerge` 的推送源是 `${commit}:refs/heads/$branch`（注释自己写着 *the branch's own tip is not the tree being read*）。
- `camel-remote.ps1:3988-3992`：宿主脚本的 fastpath 用 `$headSha` 判“已经在位”（`checkout already at this commit, clean, with nothing to apply`），**但传给它的 `$headSha` 是分支尖，不是那个合并提交** ⇒ 跳过 `git fetch` + `git checkout -f -B …`（3985-4017 整段没走）⇒ 跑的是 checkout 里旧的树。
- 验收对照（`lane/misc-scratch-ref` 落尖后必拿这三行证明修掉）：`HEAD^{tree}`、`cat-file -t <合并提交>`、`summary.reading_record.tree` **三者同时等于合并树**。

## 读数头什么时候**不**打 `as`/`tree=`（2026-12-05，实测）

`reading tree = merge of <枝> onto <尖> as <合并提交> tree=<合并树>` 只在**枝不含尖、工具替它造一个合并提交**时打印。**枝已经包含尖**时，工具打的是：

```
[camel-remote] reading tree = the branch tip 52ec9f0ef0f7 (it already contains 1139d182a04b)
```

此时没有合并提交，也就没有 `as`/`tree=`——**这不是错树的证据**（今晚有人拿这一条误判过）。等价判据同样干净：

```bash
git -C <checkout> rev-parse --short 'HEAD^{tree}'      # = 枝尖的树
git -C <checkout> cat-file -t <枝尖>                    # commit
# 取回的 summary.json 里 reading_record.tree 与 reading_record.commit 与上面两个值一致
```

四条一致即有效读数；合并位采用时看记录 `base=` 是不是当时的尖（枝含尖时 `base` 就是尖本身或它的祖先）。

## `-AsMerge` 用的是**枝自己树里**的 `camel-remote.ps1`（2026-12-05，实测）

这是今晚最贵的一条教训：`-AsMerge` 不是用合并位的工具，也不是用尖上的工具，而是用**被读那条枝的树里**的 `internal/tools/camel-remote.ps1`。后果有三条：

1. **工具修复只有枝换了底才生效**。`1139d182a04b` 之后才有"读数推送走 `refs/camel-scratch/<run id>`、宿主在 plan 前断言 `HEAD^{tree}`、读数头同打 `tree=`"这三件事；枝基在 `6a7f58f0` 的车跑读数时用的是**旧工具**，仍然往 staging 推 `refs/heads/lane/<枝名>` ⇒ 下一趟 `pre-push` 按"只许前进"拒它（`exit 2`），只能先清 staging ref。
2. **所以"读数前删 staging ref"这个杂活不会自己消失**，除非那条枝 rebase 到修复之后。判一条读数可不可信，先看**读数头有没有 `tree=` 与 `as`（枝含尖时看 `HEAD^{tree}`）**，再看**它的枝基是否在修复之后**。
3. **换底不只是"接上尖"**，它同时把工具的修复带进枝树。这一条与 `D-1204` 的"`-AsMerge` 不要求枝已换底"并不矛盾：不换底也能读，但读到的是**旧工具的读数**（可能跑错树、可能留 staging ref）。

## 基线与枝面的形状必须对等

`-Plan` 直跑与 `-AsMerge` **不是同一种读法**：`-AsMerge` 按计划自己的后端矩阵跑（`skip` 少），`-Plan` 直跑会被过滤成单后端（`skip` 几千、`back end not selected` 上千）⇒ 名字集合差会把**形状差**当**内容差**（`.prl` 族在基线面根本没跑，看起来"只有合并后才有"）。判断"这车新增红 0"时：

- 唯一可用的对照是**同读法、同选择面、只差一个输入**的一对：同一枝在两个尖上的两次 `-AsMerge`，或同一尖上基面与枝面**都用 `-AsMerge`**。
- 形状不对等的一对只能作参考，不能当判据。

## 读数头里的安装三栏要现读，不要抄旧值

宿主上的 `camel-run` 与 `host-tokens.sh` 会被别的车道装过很多次。读数头的三栏（来源提交 / `camel-run` sha256 / taker sha256）必须在**起跑那一刻**从宿主读：

```
cat /home/zjwei/camel-work/bin/camel-run.sha        # 三栏：<install source commit> <camel-run sha256> <host-tokens.sh sha256>
sha256sum /home/zjwei/camel-work/bin/camel-run      # 与第二栏比
bash /home/zjwei/camel-work/bin/host-tokens.sh show  # serve: pid … version …（第三栏的 12 位前缀）
```

抄旧值的后果不是"少写一行"，是**整趟读数作废**：旧 taker 没有"按可用核发票 / COVERED 持有者 / 无票 `exit 9`"，在"票"这一层与现在的宿主不可比。同理，`~/camel-work/host-tokens.sh`（未装的那份）与 `bin/host-tokens.sh`（装上的）**不是一份东西**，`show` 的 `size` 都可能不同——只认 `bin/` 下那份。

## 宿主上的目录不是你的：别删 `~/camel-work/*`

宿主（`tangshan88`）的 `~/camel-work/` 下有全队共用的东西：`Camel.git`（镜像）、`tree`（晋级每次要用的热检出）、`bin/`（装好的 `camel-run`、`host-tokens.sh`）、各车道自己的工作树。

`tree` 在 12-06 09:48 被清掉过一次，下一趟晋级只能重新克隆 + 全量编（857 个目标、多约 20 分钟）。当时在宿主上跑过的 `camel-remote` 每一趟都打印了 `not removing host checkouts this run: the workstation could not say which worktrees exist` ⇒ **不是工具删的，是某次手动 `rm`**。

规则：

- 只删**你自己创建、并且记过清单**的临时目录（用 `mktemp -d` 或在专用根下建）；
- `tree`、`Camel.git`、`bin/`、别人的工作树**一律不删、不 `git clean`、不 `git reset --hard`**；要清理先问谁建的、经协调者同意；
- 读数用 `camel-remote`（它自己带 checkout 清理与保留策略），不要为了"跑得快"直连 ssh 绕开票池；
- 真需要重建 `tree`，报给协调者，由协调者决定谁在哪一刻重建。

## 脚本化替换：锚点先证唯一，或者按行号

12-06 实测：一条车道用 `String.replace` 把 `assert(diags.length === 1, 'one diagnostic'); const d = diags[0]` 换成"只数 Error"的版本，锚点在文件里出现 **6 次**，`replace` 只打中第一个 ⇒ 改错了另外两条 entry（:16/:40），同一轮里 `JSON.parse(整条 stderr)` 又因 stderr 混排文本而 `SyntaxError`。它自己 `git reset --hard` 回原状、改为**按行号 + 逐行核对原内容**，行数不变、`7 增 6 删` 才绿。

做法：

- 替换前先数锚点：`(Select-String -Pattern <锚点> | Measure-Object).Count`，**不为 1 就别替换**；
- 多处同一形状要改时，用**行号**（先打印目标行原文核对，再按行改），改完 `git diff` 逐行看；
- 改完必跑 `git diff --stat <基>..HEAD` 与逐行 diff，确认**只有该改的行**变了；
- 替换脚本要**先 dry-run**（打印将改的行号与原内容），再落盘。

## 条目只有在它声明的 `build` 里存在

12-06 同一天三次踩同一个坑：临时加的计划条目没写 `build`，默认是 `release`，而那次用 `-Build profile` 跑 ⇒ `--entry matched no entry`，被读成"名字写错"或"没等到票"。

规则：

- 跑之前先核**两件一致**：条目的 `build` 列表 与 这次的 `-Build`；不一致就是"这条条目在当前层没声明"，不是名字错、也不是票的事；
- 临时探针条目要显式写 `build = ["release","profile"]`（或只 `profile`），**跑完撤掉这处 fixture 改动**，不留树里；
- 交回里写清**这条读数来自哪个 build**（`[provenance]` 与头行都有）：profile 才有 `steps:`，Release 只有 `grain:`/`bytecode:`，混着比就是"两条读数不是一对"；
- **profile-only 代码放进 Release 会出 `-Wunneeded-internal-declaration`**（`if constexpr` 不实例化 ⇒ helper 没人用）：加 `[[maybe_unused]]`，别让警告留下——它同时是"这段代码在 Release 里零成本"的旁证。

## 取数：怎么点一条用例（12-06 一天内三个人在这里翻车）

- **名字从工具的表里拿**：`node test/tools/run-tests.mjs --list-cases <计划文件或目录> --tier <层>`，它打印的 `name` 就是 `--entry` 收的东西，形如 `planId/entry名.后端`（`para.tmp_diag/call_4e3_t4.prl`）。**`planId.name` 不是寻址键**，照它写必然 `matched no entry`。
- **写错参数名时先看 `[ARGV]`**：runner 只认小写长横线（`--tier/--entry/--build`）；写 `-Tier` 会被拒并把**整个可用参数表**打出来——那行就是权威清单。
- **不要把选项数组经嵌套 `pwsh -Command` 传**：`-Entry @('a','b')` 会被拆成位置参数（报"找不到接受自变量"）。要传多值就**逗号连写成一个字符串**（`-Entry 'a,b'`，不带空格）。
- **`matched no entry` 有三个来源**，逐个排：① 名字不是 `--list-cases` 给的那个（最常见）；② 条目不在这次 `-Build` 的 `build` 声明里；③ `-Tier` 层里没有它。**先排 ①，别先猜 ②。**
- **`exit 2` 与 `exit 9` 不是一回事**：`2` 是选择拒绝（名字/层/构建），`9` 是"未运行：等待 N 秒未得票"。**把 `exit 2` 记成"没票"会让整条诊断跑偏**——12-06 就这样跑偏过三次。
- **临时探针用单独的临时计划文件**（只放要跑的几条、显式写 `build`），`-Plan <临时文件>` 整层跑即可；`--tier all` 只落在那个临时文件上，不是整份选中计划。跑完**撤掉临时文件与临时提交**。
