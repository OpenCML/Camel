# binary-trees（RQ1 用）

本目录是评估用的基准程序，不是产品代码：`benchmarks/` 不进 `src/`，不改变任何产品行为（决策者
`D-1128-207` ②）。

## 程序与参数

`model.cml` 把 CLBG binary-trees 的工作量写成语言自己的写法：递归枚举类型建树、逐节点 `check`。
树深从**命令行**读，不是编译期常量：

```
camel benchmarks/rq1/binary-trees/model.cml std::fvm --arg max_depth=16
```

- 参数名：`max_depth`，默认 `16`（与 CLBG 的常用规模一致；`std::nvm` 在该深度上约 17 s，窗口内若
  嫌长改用 `14`，三个后端与外部参照必须用**同一个**深度）。
- 输出与参照同一格式：`stretch tree of depth <D>\t check: <N>`、`<I>\t trees of depth <D>\t
  check: <N>`、`long lived tree of depth <D>\t check: <N>`。

## 外部参照

| 语言 | 变体 | 来源 | sha256 |
|---|---|---|---|
| python3 | 2 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/binarytrees-python3-2.html | `F572D918B747A26911EF650A62E18B20536D62FF46301DC038D7AFA79C8E2331` |
| gpp | 2 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/binarytrees-gpp-2.html | `1ADC5C8B46F70D87198B7AAB7A50726BCC6ADFEA0B19084CC63C1D873ED08C81` |
| node | 7 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/binarytrees-node-7.html | `D56FA32A36C77413C7238894C20B39D2441F8571D19FF16E5960642D16F8AE4E` |

- 为什么是 v2 而不是最新：binary-trees 最新的三语官方程序都是**多线程**（Python 用
  `multiprocessing.Pool`、C++ 用 `std::thread`、Node 用 worker），与单线程的对照不是一回事，所以
  Python 与 C++ 取最近一版单线程程序（v2）。
- Node 没有单线程官方变体，只有 v7（多线程）；它的读数**不与单线程列同表比较**，页上单列。
- 编译（C++ 变体，工作站 `clang++ 22.1.0-rc3`）：
  ```
  clang++ -O3 -std=c++20 -o binarytrees.st2 gpp-2.cpp
  ```
  运行：`./binarytrees.st2 16`。CLBG 更新的 C++ 变体在工作站上编不过（v9 缺 `apr_pools.h`，
  v7/v6 缺 boost 头文件），因此 C++ 列以 v2 为准，且这一限制让 C++ 列偏慢——写进报告页。

## 对拍（程序写对了的证据，不是计时）

`max_depth=8` 时**参照侧**（官方 python3-2 与 gpp-2，两者逐字相同）的输出：

```
stretch tree of depth 9	 check: 1023
256	 trees of depth 4	 check: 7936
64	 trees of depth 6	 check: 8128
16	 trees of depth 8	 check: 8176
long lived tree of depth 8	 check: 511
```

注意第一行的深度是 **9**（`maxDepth + 1`），不是 8：参照程序的 stretch 树比 long-lived 树深一层。
本目录的第一版漏了这个 `+1`（写成 depth 8 / check 511），是对拍时对着参照输出抓出来的——所以本行
以参照侧为准，Camel 侧的同一条命令要在窗口内复核。

**三后端逐字节相同（已实测，正确性层，不受负载影响）**：同一命令 `--arg max_depth=8` 在 `std::nvm`/`std::fvm`/`std::jit` 上输出相同 —— sha256 `2E1F5C064D8E613AD0650971C24FA5E1CF64B6F82EDA1C9A15E958B356CCDAE7`，178 字节（15 条 run 全部 `exit=0`）。

**记法**：上面这个 sha256 与字节数都按「输出**去掉末尾一个换行**（`0x0A`）」计；直接对整份输出文件算哈希会多一个字节（179）、与这里的记录对不上。

**两次复核分开记**：上一条是既有安装 `out/latest`（revision `d054ae0a4b`，`builtAt 2026-11-28T14:30Z`）上的读数。**尖构建复核（2026-11-29）**用的是 integration 尖 `8f4f068885` 的源码（本笔在其上只改 `benchmarks/` 与 `.gitattributes`，`src/` 一字未改；`out/latest/build-info.json` 的 `revision` 记的是本笔所在的提交）：同一命令 `--arg max_depth=8` 在三个后端上**仍逐字节相同**，且与上一次**同值** —— sha256 `2E1F5C064D8E613AD0650971C24FA5E1CF64B6F82EDA1C9A15E958B356CCDAE7`，178 字节（15 条 run 全部 `exit=0`）。两次数值是两次读数，不合并；取数命令见 `benchmarks/rq1/README.cn.md`。