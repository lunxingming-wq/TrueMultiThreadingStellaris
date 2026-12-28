# 《群星》卡顿对照 · Stellaris Stall Check

[下载离线 ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/stall-check/Stellaris-Stall-Check.zip) · [SHA-256](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/stall-check/SHA256SUMS.txt)

解压后用浏览器打开 `Stellaris-Stall-Check.html`。点“看合成示例”可以先熟悉结果。工具只在浏览器内比较两份记录，无需安装插件、上传文件或输入 CPU 型号。它用于测量，打开页面不会改变游戏性能。

## 比较过天速度

1. 临时给游戏添加启动参数 `-gamestatetimer`，读取固定存档，预热后快进一段时间，正常退出。另存游戏用户目录 `logs` 下对应的 `gametimer_*.tsv`。
2. 每轮只改一个选项。重新读取同一存档，保持模组、游戏版本、DLC、视角、速度、帧率设置和后台负载一致。保留第二份记录。测完可移除启动参数。
3. A 选基准，B 选改动后。如果记录长度不同，填入相同的游戏日期区间。开始日不计，结束日计入。例如 `2500.01.01` 至 `2501.01.01` 要有连续的 360 条 Day 记录。游戏在次日记录上一天的耗时。缺日、重日、倒序或范围不全会报错。
4. 看推进速度、超过阈值的次数、超限总时长和变化最大的八个超限日。绿色表示该指标改善。换顺序再测，例如 A、B、B、A。读取相同日期不能证明存档和运行条件相同。

## 比较画面卡顿

使用已有的画面提交计时，先各自取出同一游戏时段、同一进程、单个提交链的连续间隔。第一行写 `frame_ms` 或 `MsBetweenPresents`，之后每行一个正数，单位毫秒、小数点用英文句点。只接受单列，完整的多列捕获文件要先导出这一列。不要加入第一帧没有前值的占位零，也不要人为删掉慢帧。日期框留空。

```text
frame_ms
23.61
152.04
41.10
```

画面提交间隔和显示器实际显示时长可能不同。游戏单日耗时还会跨多帧，两种数据分开比较。没有画面数据时只能判断慢日。阈值默认 150 ms，只统计严格大于阈值的记录。一次 220 ms 间隔贡献 70 ms 超限总时长。P99 使用向上取整的最近秩。推进速度变化按 A 总日耗时除以 B 总日耗时再减一计算。若画面样本数量不同，应同时看峰值、超限次数和每分钟超限次数。

## 范围与复核

兼容性由输入格式决定。用 Windows x64、《群星》4.6.2（9281）、i5-13490F、32 GB、RTX 3060 上的两组各 3,570 天记录复核过逐日解析。两次画面测量分别含 12,472 和 12,286 个有效间隔，重新计算的 P99、峰值、150 ms 超限次数和超时合计均与原分析相符。其他版本和硬件尚无实机数据。单文件上限 32 MiB。页面无网络依赖。

源码在本分支 `community/stall-check`，共用上一层的 `game-time.js`。在仓库根目录用 Node.js 运行 `node community/stall-check/test.js` 和 `node community/stall-check/build.js`。运行 `pwsh -File community/build-latency.ps1` 可重建两份社区包并逐项核验内容。

## English

Open the extracted HTML offline in a modern browser. The UI is in Simplified Chinese. Select baseline A and candidate B from the same save. Compare consecutive Day rows from two `-gamestatetimer` TSVs over the same (start, end] game dates, or two single-column `frame_ms` files already trimmed to matching play windows. Never mix days and frame intervals. The report counts strict threshold crossings and sums only the excess time. It does not install an optimizer. The 32 MiB input limit applies per file. MIT licensed.
