# 《群星》后期卡顿与多核调优

[中文使用指南](README.zh-CN.md) · [English](README.en.md) · [全部社区工具][community] · [原作者 tom63001][up]

想知道后期卡在哪一天，或者调整线程数后到底有没有变快？用同一个存档跑两次，分别比较**过天速度**和**画面停顿**。

**[下载卡顿对照工具 ZIP][stallzip]**　解压后用浏览器打开 `Stellaris-Stall-Check.html`。无需安装插件，记录只在本机读取。还没有记录时，点「看合成示例」熟悉界面。

## 按需下载

| 我想做什么 | 工具与用法 | 下载 |
| --- | --- | --- |
| 找出最慢的几天，或比较画面间隔 | [卡顿对照][stall] · 可独立运行 | [离线 ZIP][stallzip] |
| 排查静止的自动科研船和工程船 | [舰队自动任务检查][fleet] · 只读存档 | [离线 ZIP][fleetzip] |
| 用自己的存档测试辅助线程数 | [多核配置实测助手][multi] · 需上游 v1.2.0 | [离线 ZIP][multizip] |
| 比较启动用时和两种核心调度方式 | [启动与多核对照][boot] · 需上游 v1.2.0 | [离线 ZIP][bootzip] |
| 从六套实测配置中选择起点 | [逐套说明与单独下载][presets] · 需上游 v1.2.0 | [配置合集 ZIP][presetszip] |

插件相关配置面向 Windows x64、《群星》4.6.2（9281）。需要插件时请到 [上游 v1.2.0 发布页][plugin] 下载。替换配置前先备份原文件。各工具页均提供校验值。

## 最新实测 · 批量关闭界面时的停顿

这次追到了一批连续移除的 **1,174 个界面对象**。原流程每次从表头查找，许多目标却在表尾。实验版临时建立索引，从表尾就近核对，条件不满足时沿用原流程。独立校验轮中 1,173 次走了快速路径，逐次核对剩余顺序和连接，未发现差异。

| 同一实验构建，按关、开、开、关各跑一轮 | 关闭均值 | 开启均值 |
| --- | ---: | ---: |
| 这一批对象的清理耗时 | 180.19 ms | 3.99 ms |
| 目标月界附近最长画面提交间隔 | 282.52 ms | 100.50 ms |
| 推进 28 个游戏月的总耗时 | 85.33 s | 90.92 s |

**局部清理耗时减少约 97.8%，整段用时平均增加约 6.5%。** 第一对多用 14.64 秒，反向复测少用 3.47 秒。四轮各只触发一次目标清理，后台负载和画面提交量也有差异。现有样本无法确认整局提速。对照组同样装有实验插件。

实测设备为 Intel Core i5-13490F（6 大核 + 4 小核、16 线程）、32 GB、RTX 3060、Windows 11 Pro x64。《群星》4.6.2（9281），同一个后期存档，58 个模组，未启用 DLC。其他 CPU、存档和联机环境尚未实测这项优化。

### 开发者入口

**[清理算法与四轮实测][ui] · [下载 C++17 源码和测试][uizip] · [逐轮数据 CSV][data]**

该组件默认关闭，需要开发者接入。**本次没有发布新版游戏 DLL**，将源码包放进游戏目录不会生效。玩家可以直接使用上面的离线工具。

## 项目来源

本仓库是 [tom63001 / TrueMultiThreadingStellaris][up] 的社区分支。感谢原作者提供多线程插件与源码。社区工具和测量数据维护在 [`community-tools-462`][community]，早期调度实验见 [研究记录][research]。GitHub 的「Code → Download ZIP」下载当前分支，单独使用工具请选上表中的 ZIP。

`main` 保留上游 v1.1.0 源码。原版构建和基准说明见 [上游中文文档](UPSTREAM.zh-CN.md) 和 [upstream English documentation](UPSTREAM.md)。上游基准与本页四轮实测使用不同的对照条件。

[MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md) · 非官方社区项目，与 Paradox Interactive 无隶属关系。

[community]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community
[stall]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/stall-check
[stallzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/stall-check/Stellaris-Stall-Check.zip
[ui]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/ui-cleanup
[uizip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/ui-cleanup/Stellaris-UI-Cleanup-Source.zip
[data]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/ui-cleanup/measurements.csv
[multi]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/multicore-462
[multizip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/multicore-462/Stellaris-Multicore-462.zip
[fleet]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/fleet-462
[fleetzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/fleet-462/Stellaris-Fleet-462.zip
[boot]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/boot-sim-462
[bootzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/boot-sim-462/Stellaris-Boot-Sim-462.zip
[presets]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/presets-120-13490f
[presetszip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-all.zip
[up]: https://github.com/tom63001/TrueMultiThreadingStellaris
[plugin]: https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0
[research]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/research-462/RESEARCH.md
