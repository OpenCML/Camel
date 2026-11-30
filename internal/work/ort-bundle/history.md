# 固定版本的 ONNX Runtime 下载与打包

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：合并。

## 2026-11-30T18:50+08:00 决定：`C-1130-249`（`fetch-ort` 无超时）关门，形状照决策者 `D-1130-249`

`dm/ort-bundle@d0a49ac955` 已改好（等他的合并位下一车进尖）：
1. **每次下载限时 5 分钟、最多 3 次、间隔递增**；
2. **全失败就报 URL 并退出**，不退回任何没核过哈希的文件；
3. 新增 **`npm run fetch-ort -- --archive <文件>`**——把别处下好的包交给它，照钉住的 SHA-256 核对后解出（今天"别的树里有产物"那种情形就走这条）。

**主人归位**：`scripts/fetch-ort.mjs`、`ort-release.json`、`ort-release.mjs` 的源头是 `dm/ort-bundle` 这一份；`lane/ort-capabilities-truth` 里搬进去的那份副本（`f9a12b9d33`：`fetch-ort.mjs`/`ort-release.*`/`package.json` 的 `fetch-ort` 行/`collect-out.js` 取源）**整笔去掉**，该枝只留 `7118039e23`（探针 + 两问检查 + 表按 1.30.0 重生成），等 `dm/ort-bundle` 进尖后换底。

## 2026-11-30T19:25+08:00 决策者：已合入

`dm/ort-bundle` 随工具车合进 integration（a171b6749f），已晋级到 develop。判据：`npm run fetch-ort` 取固定版本并核哈希，collect-out 打进产物，合并读数无新红。
