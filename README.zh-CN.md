# 《群星》社区工具使用指南

[返回首页和最新实测](README.md) · [English](README.en.md) · [完整社区目录][community] · [上游插件原说明](UPSTREAM.zh-CN.md)

**[下载 1227c 预览版和四步安装教程](README.md)** · [无插件对照和六轮结果](OBSERVER.zh-CN.md)

[社区版 1227c](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/tag/community-1227c-preview.1) 已含 DLL 与配套 INI，会按 CPU 自动选择线程数。下面的工具可按需下载。G 等预设和配置生成工具面向原作者的 v1.2.0，安装社区版时请保留包内的设置。

**[累计成果与实测条件](RESULTS.zh-CN.md)** · [62 轮历史数据](benchmarks-462.csv)

同档 360 天从 73.65 秒降至 51.17 秒的成绩来自本地实验构建，基准已安装上游 v1.2.0。想知道下载的配置表现如何，请看[六套 INI 的独立对照][presets]，或按下方步骤在自己的电脑上测量。

## 我该先下载什么？

- **只想看看卡在哪**　[卡顿对照 ZIP][stallzip] 能比较两份逐日计时或画面间隔。独立运行，不用改游戏文件。
- **想看看哪些舰队仍挂着自动任务**　[舰队检查 ZIP][fleetzip] 只读本地单人存档。静止也可能在施工或等待通行，请先回游戏核实。[使用说明][fleet]
- **已经安装上游 v1.2.0**　[多核助手 ZIP][multizip] 用于测试辅助线程数，[启动对照 ZIP][bootzip] 用于比较调度方式。两者按需选用。
- **想给原作者 v1.2.0 选一个配置**　[六套配置的适用范围与单独下载][presets]。这些配置在 i5-13490F 上做过对照，建议用自己的存档验证。

## 第一次测过天速度

1. 解压 [卡顿对照工具][stallzip]，用浏览器打开 `Stellaris-Stall-Check.html`。没有现成记录时，可以先看页面里的合成示例。
2. 在游戏启动参数中临时加入 `-gamestatetimer`。读入一个固定存档，预热后快进，正常退出。将游戏用户目录 `logs` 中对应的 `gametimer_*.tsv` 另存为 A。
3. 一次只改一项，重新读入同一存档，保持游戏版本、模组、DLC、视角和速度一致。重复上一步，另存为 B。测完移除临时启动参数。
4. 在网页里分别选择 A 和 B，填入两份记录都覆盖的日期。例如从 `2500.01.01` 到 `2501.01.01`，开始日不计入，结束日计入，应有 360 条连续的 Day 记录。
5. 点「比较记录」。先看推进速度，再看慢日和超限总时长。将测试顺序反过来再测一对，保留两次结果。

### 画面卡一下，怎么量？

游戏的单日计时可能包含多帧。比较画面停顿时，用同一游戏时段的两份画面提交间隔记录，日期框留空。每份文件第一行写 `frame_ms`，之后每行一个毫秒数。工具不负责采集画面。具体格式见 [记录示例和指标解释][stall]。

默认阈值是 150 ms。一次 220 ms 的间隔计为 1 次超限，贡献 70 ms 超限时长。可以再看 200 ms 阈值，判断特别长的停顿是否减少。

## 已有插件，怎么试多核设置？

仅针对 Windows x64、《群星》4.6.2（9281）和 [上游 v1.2.0][plugin]。退出游戏，把原配置备份到游戏目录以外。若现有 `version.dll` 来自其他工具，先核实来源，避免覆盖。

| 对照目标 | 解压后打开 | 保持不变 |
| --- | --- | --- |
| [辅助线程数量][multi] | `Stellaris-Multicore.html` | 调度方式、分配器和渲染上限 |
| [插件与 Windows 调度][boot] | `Stellaris-Boot-Sim.html` | 自动线程数、分配器和渲染上限 |

曾经启动闪退的机器可先从 G 配置尝试，它关闭插件内存分配器。I 配置在一次读档完成前出现过访问冲突，随后复测通过，原因未定。遇到问题先退出游戏，恢复备份的配置。[配置与稳定性记录][presets]

## 最新清理优化能直接安装吗？

目前公开的是 [C++17 清理组件和测试][ui]，需要开发者接入，本次没有发行集成该功能的 DLL。上面的 INI 也不会替游戏加入这段代码。

同一后期档四轮实测，每轮各处理一批 1,174 个对象。局部清理平均从 **180.19 ms 降到 3.99 ms**，28 个月总耗时平均从 **85.33 s 增至 90.92 s**。整段两对结果方向相反。实测平台为 i5-13490F、32 GB、RTX 3060，其他机器的表现仍需验证。[查看逐轮结果][data]

[原作者 tom63001][up] · [MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md)

[community]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community
[stall]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/stall-check
[stallzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/stall-check/Stellaris-Stall-Check.zip
[ui]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/ui-cleanup
[data]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/ui-cleanup/measurements.csv
[multi]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/multicore-462
[multizip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/multicore-462/Stellaris-Multicore-462.zip
[fleet]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/fleet-462
[fleetzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/fleet-462/Stellaris-Fleet-462.zip
[boot]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/boot-sim-462
[bootzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/boot-sim-462/Stellaris-Boot-Sim-462.zip
[presets]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/presets-120-13490f
[up]: https://github.com/tom63001/TrueMultiThreadingStellaris
[plugin]: https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0
