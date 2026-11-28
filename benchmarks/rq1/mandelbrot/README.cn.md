# mandelbrot（RQ1 用）

本目录是评估用的基准程序，不是产品代码：`benchmarks/` 不进 `src/`，不改变任何产品行为（决策者
`D-1128-207` ②）。

## 程序与参数

`model.cml` 把 CLBG mandelbrot 写成语言自己的写法：每像素 50 步逃逸迭代，逐行输出图像。边长从
命令行读：

```
camel benchmarks/rq1/mandelbrot/model.cml std::fvm --arg size=500
```

- 参数名：`size`，默认 `500`（宽 = 高 = `size`）。
- 输出是 **P1（ASCII PBM）**，见下"偏差"。

## 偏差：P1 代替 P4，且默认规模不是 CLBG 的 16000

**输出格式与参照不同**：参照程序写 P4（二进制 PBM），Camel 侧**没有写裸字节的面**——查过的原文
（`git grep -n -E "write_bytes|ofstream|\bwrite\b" -- src/stdlib`，2026-11-28）里唯一的字节出口是
`src/stdlib/fs.cml#write_bytes` 的 `write_bytes(content: Bytes) => void!`（写**文件路径**），标准输出一侧
只有文本的 `print`/`println`/`eprintln`（`src/stdlib/prelude.cml#println`），没有"往 stdout 写
Bytes"的算子。按决策者 `D-1128-207` ② 的口径：**不为此改 `src/`、不给 stdlib 加函数**，本程序写
**P1**，图像内容与迭代与参照相同，只是像素用 ASCII `0`/`1` 而不是位打包。

因此**不能**与参照做逐字节比对；**P1 与 P4 只能比解码后的位图**——同一 `size` 下把两侧都解成
`size x size` 的位图，逐像素比较，应 0 个不同。

**默认规模的选择**：CLBG 的常用规模是 `16000`（P4 输出约 32 MB）。同样边长的 P1 是
`size*size` 个 `0`/`1` 加分隔符，16000 时约 **512 MB 的文本**，输出本身会主导读数；所以本目录
默认 `500`。

**矩阵口径**：报告页的矩阵里，**Camel 列与外部参照列必须用同一个 `size`**——三语言同一规模，倍率才
有意义。若窗口里发现 P1 让 mandelbrot 这一列的可比性差到不能用，**报负责人由他判"这一列只报正确性、
不报计时"**；本目录不自行把这一列挪出表。

## 外部参照

| 语言 | 变体 | 来源 | sha256 |
|---|---|---|---|
| python3 | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/mandelbrot-python3-8.html | `7762F7BCC7D6B3187A00DB158F1D40B512E66466EE30E6EC4940DCD864257050` |
| gpp | 9 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/mandelbrot-gpp-9.html | `E57AF45E7D4B81DCBCE5C2F0A7679E464D6DAB620EAF3FA0927D280985A70E19` |
| node | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/mandelbrot-node-8.html | `0CB2DA23E2E3145A2F4A90A7A40A24B17D911A9774A7947B36C8ABE71B84C46C` |

- 编译（C++ 变体，工作站 `clang++ 22.1.0-rc3`）：
  ```
  clang++ -O3 -std=c++20 -o mandelbrot.exe gpp-9.cpp
  ```
  运行：`./mandelbrot.exe 500 > out.pbm`。

## 对拍（程序写对了的证据，不是计时）

**P1 ↔ P4 只比解码后的位图**（格式不同，逐字节不可比）。已实测（`size=500`，Camel `std::nvm` vs
python3-8）：两边都是 500×500，**不同像素数 0**，集合内像素数两边都是 **99274**；`size=8` 也 0 差。
比较脚本是 `benchmarks/rq1/tools/compare_mandelbrot.py`（P1 按 ASCII、P4 按每行 `ceil(w/8)` 字节
MSB 优先解码），参照侧的 P4 文件在 `benchmarks/rq1/mandelbrot/reference/` 下。

复现对拍（本次读数用的正是这两份文件）：

```
python benchmarks/rq1/tools/compare_mandelbrot.py <camel 的 P1 输出文件> benchmarks/rq1/mandelbrot/reference/ref-mandelbrot-500.pbm
```

**留白已经补上**：这一条的参照侧资产原先只在说话人的临时目录里，**现在进仓**——三个文件合计
34085 字节，逐个的体积、sha256，以及"重新生成必须逐字节等于哪个 sha256"写在
`benchmarks/rq1/README.cn.md` 第三节。仓库里唯一还缺的是外部三语言列的源程序与读数 CSV，记在
同一页第四节。

**进仓后当场复核过一次（2026-11-29）**：用仓库里的比较脚本与 `reference/` 下的两份 P4 文件跑，
Camel 侧用的是 2026-11-28 那次读数留下的 P1 输出文件（不是尖构建现跑的 P1；尖上重取只需
`camel benchmarks/rq1/mandelbrot/model.cml std::nvm --arg size=500 > out.pbm` 一条命令）：

```
size=500   camel P1: 500x500  reference P4: 500x500   pixels: 250000  differing: 0
           pixels inside the set (camel): 99274  (reference): 99274        exit 0
size=8     camel P1: 8x8      reference P4: 8x8       pixels: 64      differing: 0
           pixels inside the set (camel): 27  (reference): 27              exit 0
```

一个坑记在这里：第一次比较报 **11672** 个像素不同，**不是图不同，是比较脚本错**——参照程序在 Windows
上写的 P4 头是 `P4<CR><LF>500 500<CR><LF>`，两个空白字符，脚本只跳了一个空白，于是整个位图错位一行
多几个像素。修好跳空白后就是 0。**读数的工具也要对拍**。

**三后端逐字节相同（已实测，正确性层，不受负载影响）**：同一命令 `--arg size=500` 在 `std::nvm`/`std::fvm`/`std::jit` 上输出相同 —— sha256 `D9A2E10F6E6129399FC981E32A6F409B238086676F8D2B37D5A5486353750362`，500010 字节（15 条 run 全部 `exit=0`）。

**记法**：上面这个 sha256 与字节数都按「输出**去掉末尾一个换行**（`0x0A`）」计；直接对整份输出文件算哈希会多一个字节（500011）、与这里的记录对不上。

**两次复核分开记**：上一条是既有安装 `out/latest`（revision `d054ae0a4b`，`builtAt 2026-11-28T14:30Z`）上的读数。**尖构建复核（2026-11-29）**用的是 integration 尖 `8f4f068885` 的源码（本笔在其上只改 `benchmarks/` 与 `.gitattributes`，`src/` 一字未改；`out/latest/build-info.json` 的 `revision` 记的是本笔所在的提交）：同一命令 `--arg size=500` 在三个后端上**仍逐字节相同**，且与上一次**同值** —— sha256 `D9A2E10F6E6129399FC981E32A6F409B238086676F8D2B37D5A5486353750362`，500010 字节（15 条 run 全部 `exit=0`）。两次数值是两次读数，不合并；取数命令见 `benchmarks/rq1/README.cn.md`。
