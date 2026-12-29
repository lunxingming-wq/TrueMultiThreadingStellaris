# 《群星》社区优化成果与测量方法

[项目首页](README.md) · [逐轮数据 CSV](benchmarks-462.csv) · [玩家工具](README.zh-CN.md) · [English summary](README.en.md)

**新档与原版的比较**　开发机原构建 1227c 跑三年平均少等 8.30 秒，过天快 21.3%。原作者插件 + G 平均多等 1.10 秒。新发布的预览包尚未重测这组对照。[六轮无插件对照与逐日数据](OBSERVER.zh-CN.md) 单独列出，以下 62 轮是历史测试。

同一个后期存档推进 360 天，距离排序实验版比早期插件配置平均少用 **22.48 秒**。在这台电脑上，过天速度高了 **43.9%**。这组数字覆盖多次构建和设置调整。这组历史测试没有无插件对照。另一次[后期四组对照](LATE-GAME.zh-CN.md)中，保留同一份 58 模组存档，无多线程插件用 125.73 秒，原作者默认版用 77.14 秒，原作者配 G 用 66.38 秒，公开 1227c 预览版 1 用 37.87 秒。

**测试环境**　Windows 11 Pro x64、Intel Core i5-13490F（6 大核、4 小核、16 线程）、32 GB 内存、RTX 3060。《群星》4.6.2（9281），后期单人存档的隔离副本，后台窗口，未启用 DLC。其他机器、不同存档、带 DLC 和联机环境的效果有待各自验证。

## 一、哪些是玩家今天能下载的？

| 公开内容 | 可以做什么 | 实测边界 |
| --- | --- | --- |
| [1227c 预览版 1](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/tag/community-1227c-preview.1) · [源码](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-1227c) | Windows x64 插件和设置一起下载，按 CPU 自动选线程数。[安装教程](README.md) | 58 模组后期副本读档并快进至 2858.03.01，正常退出。[验证范围](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-1227c/VERIFICATION.md) |
| [六套配置](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/presets-120-13490f) | 给上游 v1.2.0 选择快进与画面更新设置 | 另一组 180 天测试中，旧版 v1.1.0 本机配置用时 32.72 秒、方案 F 用时 27.08 秒，推进速度约高 20.9%。插件版本也有变化。 |
| [多核配置助手](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/multicore-462) 与 [启动对照](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/boot-sim-462) | 比较自动调度与不同线程设置 | 一组 180 天对照里，改由系统调度后，平均启动从 195.03 降到 151.10 秒，但合并两轮的画面间隔 P99 从 130.1 增到 146.2 毫秒。 |
| [卡顿对照](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/stall-check) 与 [舰队检查](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/fleet-462) | 离线检查慢日、画面停顿或自动任务 | 测量与排查工具，不会自动修改游戏、任务或存档。 |
| [批量界面清理组件](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/ui-cleanup) | C++17 源码、测试和清理算法 | 默认关闭，需要开发者接入。1227c 预览版未集成这项批量清理实验。 |

下面各节公开历史测量与方法。[1227c 预览版 1](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/tag/community-1227c-preview.1) 现已内置下方二至四节的运行期、读档与读档闪退修复（界面列表裁剪与批量界面清理两项独立实验除外）；单独的配置预设与离线分析工具不包含插件代码改动。所有百分比都只和各自对应的基准比较，不能跨表相加。

## 二、同档推进速度

每轮取 2857.02.01 与 2858.02.01 的高精度时间戳相减，排除读档和首月。对照与实验均按轮求算术平均，再算比例。各阶段选用固定测试组内的全部轮次，表中记录了每一组的样本量和范围。

| 阶段 | CSV 分组 | 轮数 | 360 天范围（秒） | 均值（秒） | 相对最早基准的推进速度 |
| --- | --- | ---: | ---: | ---: | ---: |
| 上游 v1.2.0 加本机配置 | `baseline` | 3 | 73.28–73.89 | 73.65 | 基准 |
| 12 月 25 日组合优化 | `dec25` | 2 | 56.07–56.27 | 56.17 | +31.1% |
| 减少重复渲染检查 | `render_check` | 2 | 53.10–54.20 | 53.65 | +37.3% |
| 再加入距离排序 | `distance_sort` | 2 | 51.05–51.29 | 51.17 | +43.9% |

- **速度与耗时**　固定 360 天，速度变化按「基准平均秒数 ÷ 实验平均秒数 − 1」计算。耗时降幅按「1 − 实验平均秒数 ÷ 基准平均秒数」计算。因此同一结果可以同时是推进速度提高 43.9% 和耗时下降 30.5%。
- **单项贡献**　减少重复渲染检查与同批 `render_control` 对照，56.86 → 53.65 秒，速度约提高 6.0%。距离排序与同批重新编译的 `sort_control` 对照，53.09 → 51.17 秒，约提高 3.8%。跨阶段差距包含其他改动和运行环境的影响。
- **重卡次数**　同一 360 天窗口，`baseline` 与 `distance_sort` 每轮平均超过 200 毫秒的画面提交间隔分别为 20.33 和 9.00 次。平均提交数也由 2,541 降至 2,124.5。过天耗时、画面更新量和长间隔应一起看。
- **为什么与早期笔记差几百分之一秒**　这次全部按月界计时重新计算。部分轮次的逐日日志缺少最后一个记录日。数据表保留微秒精度，正文显示到小数点后两位。

## 三、后续界面和舰队优化

后续显示环境改变，画面提交频率也有变化。这些测试只在同批开关之间比较。不能把后面的 37.78 秒接在前面的 73.65 秒下计算累计提速。

| 同批对照 | 轮数（关 / 开） | 360 天用时（关 → 开） | 解读 |
| --- | ---: | --- | --- |
| 降低部分列表及按钮的重复刷新频率 | 6 / 6 | 45.12 → 41.63 秒 | 推进速度约提高 8.4%。界面更新频率也有变化。 |
| 舰队汇总、减少界面空循环等组合 | 3 / 3 | 41.77 → 37.78 秒 | 平均提交数 999.3 → 808.0，少画的帧也会节省时间，不能全归于舰队计算。 |

CSV 对应 `refresh_control / refresh_interval` 和 `fleet_control / fleet_ui`。后者为多项组合，不能分离出某一项的独立贡献。

**主线程上的界面裁剪**　把部分列表的裁剪计算分给多个核心，并省去会被覆盖的重复写入。原流程 4 轮，组合优化 2 轮，平均每千项从 2.425 降至 0.637 毫秒，局部耗时减少约 74%。这是裁剪步骤的模块计时。CSV 中对每轮取 `clip_total_us / clip_items`，其数值等于每千项用时的毫秒数，再分别对 `clip_control` 与 `clip_parallel` 求平均。

## 四、启动、读档和缓存

这些实验使用游戏日志的 `Startup real time`，覆盖从启动到加载存档的过程。它与已经进入游戏后点击读档的耗时不同。隔离副本的磁盘读取、后台负载和缓存状态影响较大。

| 测量条件 | CSV 分组 | 各组轮数 | 平均耗时 | 观察 |
| --- | --- | --- | --- | --- |
| 58 个模组，连续启动，三种配置交替 | `startup_control / file_index / index_lookup` | 3 / 3 / 3 | 181.39 → 115.65 → 97.00 秒 | 分别为两项关闭、建立文件索引、再加快读档时的表查找。首尾耗时下降约 46.5%。 |
| 每轮清理文件缓存 | `cold_control / cold_prefetch_4` | 6 / 6 | 103.72 → 76.22 秒 | 在文件索引基础上，四线程预读平均少用 27.50 秒，个别轮次收益很小。 |
| 文件仍在缓存中 | `warm_control / warm_prefetch_4` | 2 / 2 | 33.28 → 33.42 秒 | 未观察到提速。 |

三行起点不同。不能将 181.39 与 76.22 秒直接比较，也不能据此承诺首次冷启动用时。未取得可用于宣传的独立内存节省比例。

## 五、稳定性与最新公开组件

- 读档稳定性工作针对一类失效引用导致的闪退。后续一份本地候选构建完成 5 次读档和两轮各 120 个游戏月的运行。其中一轮开启额外校验，记录约 8,470 万次界面裁剪写入、9,895 份图标列表、188,787 次舰队汇总和 145,555 段日志处理，各自记录的差异数均为零。这些计数只覆盖指定检查，无法保证任意模组组合都不闪退。
- 后续公开的界面清理组件另测四轮，每轮一批 1,174 个对象。清理平均从 180.19 降至 3.99 毫秒，28 个月总耗时平均从 85.33 增至 90.92 秒。两对结果方向相反。详见[组件的独立实测表](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/ui-cleanup/measurements.csv)。

## 数据范围

[历史数据 CSV](benchmarks-462.csv) 含 31 轮模拟、25 轮启动和 6 轮裁剪计时。公开配置对照、稳定性检查和最新清理组件的数据另列，不计入这 62 轮。`sample` 为组内编号，空字段表示该组未测。模拟组的 `present_count` 为计时窗口内的提交数，`over_150ms` 和 `over_200ms` 按相邻提交严格超过对应阈值计数。每轮只计算首尾均落在同一窗口的间隔。数据不含存档、个人路径或原始日志。
