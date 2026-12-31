# 线与卡

调度只有两层：**线**是一个方向，说得清做完是什么样；**卡**是一件具体的活，必须属于一条线。
没有第三层：派工、交回、换底、读数都是卡上的事件，不另立单位。能算的不手填，写不对的当场拒绝。

## 一个线一个目录

```
internal/work/lines/<线>/
  line.toml    这条线现在的样子
  cards.toml   这条线没做完的卡
  history.md   只追加的日志
```

线用短的英文连字符名（`frontend-dedup`），立项后不改；卡按线放在一个文件里，不一卡一文件。
`internal/work/lines/policy.toml` 的 `mode` 决定拒绝的力度：`refuse` 真的拒绝，`watch` 只报告
本该拒绝什么；现在是 `refuse`。

### 线

```toml
title = "前端去重：建图器只读检查器的记录"
kind  = "standing"        # standing 常驻；defect 缺陷；normal 一般
seats = 2                 # 名额：standing 是下限，defect 是上限，normal 不写
rank  = 1                 # 一般线之间的先后
done  = ["建图器里没有推类型、选重载、查名字的代码", "同一条诊断只在一处报"]
next  = "列出 gir/ 里仍在推断的函数，各写明由检查器的哪条记录回答"
pause = ""                # 非空即暂停：等什么、等到什么为止
```

`title`、`kind`、`done`、`next` 必填；`next` 至多 120 字；`standing`、`defect` 要写 `seats`
（至少 1），`normal` 不写 `seats`。常驻线的 `pause` 只有决策者能写，每次汇报都列出来，直到解除。

### 卡

```toml
[[card]]
id    = "C-1216-482"
do    = "选重载只在检查器里做，删掉建图器的那条路"
done  = "图与诊断逐例比快照，不同的逐条归因；建图器里没有选重载的函数"
after = []                # 先要做完的卡
hold  = ""                # 非空即搁置，写理由
page  = ""                # 长的规格或读数放在哪一页
```

`id`、`do`、`done` 必填；`do` 与 `done` 各至多 200 字。编号写成 `C-<四位数>-<序号>`，已有的卡不改号。
过程、读数、归因写进 `history.md`，不写进卡。`after` 只能指向未关或已关的卡；指向不存在的卡、
绕回自己或循环都拒绝。

## 状态是算出来的

卡的状态不写进文件，由 `internal/tools/camel-oversight/lines.js` 从 git 与绑定表算出，按下面的
次序取第一个成立的：

1. **搁置**：`hold` 非空。
2. **等前面的**：`after` 里还有没关的卡，而且没有人在做、也没有交回。
3. **已合入**：integration 的合并记录里有这张卡的分支，且没有更新的未合分支，也没有车道在它的
   另一支分支上做。
4. **已交回**：日志里有这支分支的交回行（`- 交回：<分支>@<提交> …`），写的就是分支现在的尖，
   还没合入。
5. **在做**：有车道绑在这张卡上。
6. **没人做**：以上都不是。

绑定行的 `card` 是卡号，线由卡得出；分支名以 `lane/<卡号>` 或 `lane/<卡号>-<描述>` 开头
（`dm/` 分支同理），两个卡号互为前缀时归更长的那个。一张卡可以分几支合入，所以合入不等于做完：
关卡用 `node scripts/lines.mjs close <卡> --commit <提交> --result "<一句话>"`，工具核对提交确实在
integration 上，把卡从 `cards.toml` 移走，并在 `history.md` 追加一条。不做了用
`--drop "<理由>"`，走同一条路。已经关掉的卡只在日志和 git 历史里，不留在卡文件里等人清。

交回时，运行被取消或没跑完的，**已经出来的红也要在交回里单列**并写明“未跑完”（红名/读数、
停在哪一步）；合并位编批前看到“有取消的运行、没列已出的红”就退回。只靠交回文字，不加检查工具
（D-1231-145）。

## 名额

- **常驻线**：`seats` 是下限。绑在上面的车道不能改绑走，除非换另一条车道顶上。
- **缺陷线**：`seats` 是上限。满了就排队，由协调者排先后。
- **一般线**：分剩下的车道，按 `rank`。

挡住发布或合并的缺陷可以超出缺陷名额，多出来的位置从一般线里借，**不从常驻线借**。合并位不占
名额，不属于任何线。

## 三处拒绝

拒绝写在工具里，不靠人记得。绑定与派工可以带理由强行通过（`force`，急件用 `blocks` 写明挡住
什么）；强行通过会记进日志、当场告诉决策者，并出现在下一次给负责人的汇报里。写卡与推送前检查
则是直接拒绝。

1. **绑定**（`oversight_bind`）。必须写卡号，线由卡得出。拒绝：卡不存在；会让常驻线的人手低于
   名额；会让缺陷线超过名额。
2. **派工**（`/oversee/say`，`about` 写卡号或线名）。有常驻线停着时，只收三种：派给常驻线的、
   答复协调者提问的（`reply`）、写明挡住什么的急件（`blocks`）。`about` 写不出卡或线、或没有
   卡/线可写，都拒绝。
3. **写卡**（`lines.mjs add` 与推送前的 `lines.mjs check`）。拒绝：字段缺失或超长；不属于任何线；
   编号重复；`after` 指向不存在的卡或成环；`kind`、`seats` 不合规矩。

常驻线**停着**指下面任一条，且没有 `pause`：

- 人手低于名额，持续 30 分钟；
- 绑着人，但它的卡的分支 3 小时没有新提交、也没有合入，也没有构建或测试在跑。

## 查得出绕路

绑着常驻线却在做别的活，绑定表看不出来，所以每次心跳再对一遍：车道工作树当前的分支属于哪张卡、
哪条线。与绑定不符就提醒协调者并告诉决策者；在跑却没绑定、或绑的卡和实际分支不一致，都记在
`stray` 里。

答复不设拒绝，它可以被拿来夹带派工。这一处拦不住，只能数：汇报里写出这半小时答复几条、急件
几条。

## 进展看结果

忙不等于推进。常驻线的进展只认关掉的卡，`--result` 写明哪件事从两处变成了一处，或者哪条旧路
没有了。24 小时没有关掉一张卡的常驻线，在汇报里单独点名。代码行数不进这张表。

## 命令行

```
node scripts/lines.mjs                       一屏汇报，每条线一行
node scripts/lines.mjs cards [<线>]          每张未关的卡与算出来的状态
node scripts/lines.mjs check                 文件不合写作规矩时退出 1
node scripts/lines.mjs read <提交>           那个提交上的线读不通时退出 1
node scripts/lines.mjs add <线> <卡> --do "<做>" --done "<做完>" [--after <卡>,<卡>]
node scripts/lines.mjs move <卡> <线> [--do "<做>"] [--done "<做完>"]   把卡移到另一条线
node scripts/lines.mjs close <卡> --commit <提交> --result "<结果>"
node scripts/lines.mjs close <卡> --drop "<理由>"
node scripts/lines.mjs merge <base> <ours> <theirs>   cards.toml 的合并驱动
```

选项：`--root <目录>` 换一个检出；`--remote <名字>` 换读取的远端跟踪引用（默认 `gh`，没有则
`origin`；这里不 fetch）；`--state <文件>` 读通道状态（`coord.sh state`），不给就数不出谁在做、
也看不出停着；`--now <ISO 时间>` 换判定的当下。

推送前的检查在推送的树上跑 `node scripts/lines.mjs check`：文件读不通或不合规矩，推送等待修好。
`merge` 是 `cards.toml` 的 git 合并驱动（`.gitattributes` 的 `merge=cards`）：两边各开或各关一张
卡不会冲突；同一张卡被两边改成不同样子是冲突，文件留给 git 自己的文本合并，退出码 1。

## 插件与通道

- 绑定：`oversight_bind({ slot, lane?, worktree?, card?, blocks?, force?, agent? })`；`dev` 与
  `misc` 必须写 `card`（或分支名已带卡号）。绑定表是车道与卡的唯一对应，`oversight_unbind`
  移除。`/oversee/state` 的 `lines` 带着本次读到的线、卡、`hands`、`stray`、`halted` 与最近的
  `gates`。
- 派工：`/oversee/say` 的 `about` 写卡号或线名；前缀带上它，拒绝与强行通过都记进日志。
- 心跳：`lines-below` 在开发槽没满而卡在等人时提醒；`lines` 报停着的常驻线、读不通的线文件和
  绕路的绑定；`coordinator-idle` 在协调者空闲而卡在等人时提醒。绑定不符与没绑定的在跑车道由
  `lanes-unbound` 和心跳里的绕路检查报出。
- 计划与报点引用卡号；提交里的 `internal/work/lines/` 改动只动数据，走 `Lane-Reading: docs-only`
  合并。
