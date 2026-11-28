# fannkuch-redux（RQ1 用）

本目录是评估用的基准程序，不是产品代码：`benchmarks/` 不进 `src/`，不改变任何产品行为（决策者
`D-1128-207` ②）。

## 程序与参数

`model.cml` 把 CLBG fannkuch-redux 写成语言自己的写法：`perm1`/`perm`/`count` 三个 `int` 数组原地改，
置换的生成顺序照 CLBG 的增量生成器（把 `perm1` 的前 `r` 个左移一位、被挤出的放回 `perm1[r]`，`r`
逐级升），**不是**字典序——checksum 按下标奇偶加减每个置换的翻面数，顺序就是答案的一部分。`n`
从命令行读：

```
camel benchmarks/rq1/fannkuch-redux/model.cml std::fvm --arg n=9
```

- 参数名：`n`，默认 `9`。
- 输出与参照同一格式：第一行 checksum，第二行 `Pfannkuchen(<n>) = <flips>`。

## 外部参照

| 语言 | 变体 | 来源 | sha256 |
|---|---|---|---|
| python3 | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-python3-8.html | `15F39EE91E6DABF43B7B204BC875DB3359FCBF03F665C3AE70D2C86863F42D53` |
| gpp | 7 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-gpp-7.html | `DFD33D2CB275D501B9F7CC42AE3CF999C75630764EA0C902097A43EC635ABB3B` |
| node | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/fannkuchredux-node-8.html | `65B32CC0EFB26E5F391BE898813513628665C070FFC4B7E76967C0EF14423A9C` |

- 编译（C++ 变体，工作站 `clang++ 22.1.0-rc3`）：v7 用了 `register` 与 SSSE3 intrinsic，所以要
  ```
  clang++ -O3 -std=c++14 -mssse3 -o fannkuchredux.exe gpp-7.cpp
  ```
  运行：`./fannkuchredux.exe 9`。

## 对拍（程序写对了的证据，不是计时）

`n=7` 的参照答案（官方 python3-8 与 gpp-7 逐字相同）：

```
228
Pfannkuchen(7) = 16
```

本程序 `std::nvm --arg n=7` 的输出与之逐字相同（`n=3` 也同，参照是 `2` / `Pfannkuchen(3) = 2`）。
这是纯计算的对拍，不是计时，所以不需要安静窗口。

两条教训记在这里：

1. **顺序是答案的一部分**：先前用字典序 `next_permutation` 的写法在 `n=7` 上得到 `-502`，参照是
   `228`，差的就是置换顺序（checksum 按下标奇偶加减）。不要改回字典序。
2. **状态别写在循环外面**：更早的一版把 `r`/`nperm`/`checksum` 声明在 `loop` 外面、在循环体里赋值，
   那版**永不终止**（`n=7` 跑过 300 s 被我掐掉）。改成把每一轮会变的数都放进 `loop` 自己的状态元组、
   数组仍原地写，就对了（`n=7` 0.5 s）。这是"从循环体里写外部 `var`、再在循环条件里读回来"这个形状
   不被承诺可读的现成例子。

**三后端逐字节相同（已实测，正确性层，不受负载影响）**：同一命令 `--arg n=7` 在 `std::nvm`/`std::fvm`/`std::jit` 上输出相同 —— sha256 `9E7ECB2C495FEF6E1BFFB0675857346B16B2F592532C07814C30853F001D3DD9`，23 字节（15 条 run 全部 `exit=0`）。

**记法**：上面这个 sha256 与字节数都按「输出**去掉末尾一个换行**（`0x0A`）」计；直接对整份输出文件算哈希会多一个字节（24）、与这里的记录对不上。

**两次复核分开记**：上一条是既有安装 `out/latest`（revision `d054ae0a4b`，`builtAt 2026-11-28T14:30Z`）上的读数。**尖构建复核（2026-11-29）**用的是 integration 尖 `8f4f068885` 的源码（本笔在其上只改 `benchmarks/` 与 `.gitattributes`，`src/` 一字未改；`out/latest/build-info.json` 的 `revision` 记的是本笔所在的提交）：同一命令 `--arg n=7` 在三个后端上**仍逐字节相同**，且与上一次**同值** —— sha256 `9E7ECB2C495FEF6E1BFFB0675857346B16B2F592532C07814C30853F001D3DD9`，23 字节（15 条 run 全部 `exit=0`）。两次数值是两次读数，不合并；取数命令见 `benchmarks/rq1/README.cn.md`。
