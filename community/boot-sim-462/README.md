# 群星 · 启动与多核对照

[下载离线工具 ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/boot-sim-462/Stellaris-Boot-Sim-462.zip) · [校验值](SHA256SUMS.txt) · [逐轮数据](runs.csv) · [上游 v1.2.0](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0) · [辅助线程池测试](../multicore-462/)

适用于 Windows x64、《群星》4.6.2（9281）和已安装的上游插件 v1.2.0。解压后双击 `Stellaris-Boot-Sim.html`。无需联网、管理员权限、常驻服务或安装 Node.js。工具只读取你选择的文件，点击下载会生成 INI。压缩包不含 DLL、游戏文件或个人日志。

## 要测试什么

两份配置的静置银河图极速渲染上限都是 40 Hz，线程数量都交给插件自动选择。A 使用插件的核心分配策略，B 仅将 `MTS_OPT_AFFINITY` 从 1 改为 0。两份配置的其他参数完全相同。页面默认关闭插件内存分配器，对应此前的 G 起点。开启分配器时以 I 为起点。两组选项不能混测。

不将一台处理器的核心数复制到别的机器上。混合核心、对称多核和多 CCD 处理器都要用本机存档验证。尤其是有不同缓存容量的 CCD，放开分配可能降低性能。

## 操作和回退

1. 关闭游戏。将原来的 `stellaris_mt.ini` 备份到游戏目录外。先不要改变已有的模组和启动参数，另行记录原有参数以便还原。
2. 选择同一分配器开关，分别下载 A 和 B。一次只将一份配置改名为 `stellaris_mt.ini` 放在 `stellaris.exe` 旁。两份文件都会使用完整模板，原有的自定义调参不会自动保留。
3. 加上 `-loadtimes -gamestatetimer`。先单独预热，随后按 A、B、B、A 顺序重新启动四次。每次读取同一月初存档，保持电源模式、DLC、模组列表、前后台状态和视角一致。在银河图静置极速推进，建议跑到第 10 个月初。若出现暂停或闪退，另外记录该轮并重测。
4. 每次退出后单独建目录，存放游戏目录中的 `stellaris_mt.log` 和用户数据目录 `logs` 中的 `time.log`、本轮 `gametimer_*.tsv`。一些文件在下次启动时会覆盖。每格一次选中该轮的三份文件。
5. 对照结果后再决定是否保留。需要恢复时退出游戏，换回备份并撤销测试启动参数即可。画面停顿、会战体验和长时间稳定性仍要独立验证。

页面检查游戏及插件版本、调度开关、分配器状态、自动线程数、启动线程编号、起始日期、连续天数和重复样本。它无法从这些日志证明四次用了同一份存档、同一套模组或相同焦点，需手动确认。启动时间取游戏自己的 `Startup real time`，初始化包含在内。读档缓存重算单列，不能当作完整读档时间。计时跳过头两个月，读取接下来的 180 个连续 Day 记录。跨月统计每个新月 1 日上报的六次结算。单日 P99 采用最近秩法。

页面只依据启动及模拟时间给出复测建议。更改后，至少一项须满足所有候选轮次都快于所有基准轮次，且启动用时平均降低至少 5% 或过天速度平均增加至少 3%。同时启动耗时增加、过天速度下降不能超过 3%，平均单日 P99 和跨月结算各允许增加 5%，最慢日允许增加 10%。这些门槛是试验选择，不提供统计显著性保证。

## 2026-12-16 本机对照

**启动差距较明显。过天快慢有重叠，画面长帧未减少。** i5-13490F（6P + 4E，16 个逻辑处理器）、32 GB、RTX 3060、Windows 11、DX11、1280×720。离线副本，58 项模组，不加载 DLC。测试期间窗口置底，计时段无焦点，未最小化。四轮均从同一后期存档开始，头两个月预热，测量 3 月 1 日到 9 月 1 日。两组分配器均关闭，插件实际选择 12 线程。

| 指标 | A 插件分配 | B 系统分配 |
|---|---:|---:|
| 两轮启动 / 秒 | 193.08、196.98 | 144.62、157.59 |
| 平均启动 / 秒 | 195.03 | 151.10 |
| 首条数据库初始化记录之前 / 约秒 | 91.02 | 50.44 |
| 前段等效逻辑处理器 | 2.83 | 3.35 |
| 180 天外部计时均值 / 秒 | 36.73 | 35.29 |
| 180 天游戏计时均值 / 秒 | 36.73 | 35.28 |
| 跨月日均值 / ms | 730.5 | 713.1 |
| 合并两轮画面提交间隔 P99 / ms | 130.1 | 146.2 |
| 每轮超过 150 ms 的画面提交间隔 | 9 | 9 |
| 游戏进程等效逻辑处理器 | 3.91 | 3.98 |

- B 启动平均节省 43.93 秒，约 22.5%。首条数据库初始化记录之前约占 40.58 秒的差距。该分段用秒级日志与约一秒一次的 CPU 和进程 I/O 采样对齐，时间是近似值。进程读取量包含缓存命中，不能由此推断物理磁盘吞吐。
- 过天速度按照 A 平均用时除以 B 平均用时再减一，约提高 4.1%。第二对回测中 A 略快。窗口焦点、存档、电源和模组变化都会影响结果。两次独立启动的 P99 差异较大。不要用启动提速推算游戏内收益。
- 外部计时按照月初日志标记取时间差，画面提交间隔由本地 DXGI 观测得到。表中的画面 P99 是两轮原始间隔合并后取最近秩，逐轮 P99 单独列在 CSV 中。网页只用游戏计时与启动日志，无法从这些文件得到画面间隔。
- CPU 以完整区间内进程累计 CPU 秒除以经过的秒数，组内按区间时长加权。150 个完整模拟采样区间中，最忙线程均与当轮的启动、窗口和画面提交线程相同。该线程还可能执行别的工作，线程计时不能区分渲染、模拟和同步成本。
- 有效对照前，采集器曾因旧路径中止一次。随后另一次使用开启分配器的配置，在载入完成前发生访问冲突。两次均未计入结果，未证实闪退原因。四轮有效样本均正常退出。仅在 i5-13490F 上测过。24 核 24 线程为合成输入测试，未在 285HX 上验证。
- 本工具只更改插件现有配置，未实现引擎数据持久化、动态切换调度或拆分月结算。

## English

Offline A/B test for Stellaris 4.6.2 (9281), Windows x64 and upstream TMTS v1.2.0. Extract the ZIP and open the HTML. The two presets retain auto worker count and 40 Hz idle fast-forward, changing only plugin affinity. Keep the same allocator setting. Back up your INI before testing. Use the same month-start save and playset for A–B–B–A runs with `-loadtimes -gamestatetimer`. Supply the plugin log, time.log and one timer TSV per run. The page ignores the first two months and checks the next 180 days. Restore your backup and launch options afterwards. Only the i5-13490F was physically tested. Startup time improved in this sample. Simulation times overlapped and long-frame counts stayed the same.

## 构建

在仓库内使用 Node.js 18+ 运行 `node test.js` 和 `node build.js`。使用 Windows PowerShell 7.2+ 运行 `./Build-Bundle.ps1` 重建并校验 ZIP。测试使用合成数据。构建复用相邻目录中的计时解析器、G 和 I 模板及其校验值。