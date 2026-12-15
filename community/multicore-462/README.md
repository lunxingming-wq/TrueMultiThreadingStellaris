# 群星多核配置实测助手 · Stellaris Multicore Lab

**Windows x64 · Stellaris 4.6.2 (9281) · TrueMultiThreadingStellaris v1.2.0**

[下载离线工具包 / Download ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/multicore-462/Stellaris-Multicore-462.zip) · [上游插件](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0) · [六套固定配置](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/presets-120-13490f) · [English](#english)

不同的处理器和存档可能适合不同的线程数。这个工具保留插件的大小核和缓存调度，让你用自己的存档检验辅助线程池是否值得缩小。**解压后双击 `Stellaris-Multicore.html` 即可运行。** 界面为中文，无需安装 Node.js、运行后台服务或联网。它只读取你选的本地文件，配置通过浏览器下载，游戏目录由你控制。

## 快速使用

1. 退出游戏。在游戏目录外备份原插件和配置。确认已经安装[上游 v1.2.0 Windows x64 发行版](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0)。遇到来源不明的 `version.dll` 请先检查文件归属，避免覆盖其他插件。
2. 在助手里选静置快进上限和内存分配器。默认 G 为 40 Hz、关闭分配器。I 改为开启分配器。E 和 F 对应 30 Hz。四种起点都使用自动调度，下载内容与社区配置包里的同名方案一致。
3. 只放一份 `stellaris_mt.ini` 到 `stellaris.exe` 和上游 `version.dll` 旁边。浏览器若给文件名加了序号，请恢复原名。启动游戏即可。只需要基础方案时到这里就可以了。
4. 遇到问题时退出游戏，恢复备份的 INI。更换过插件版本的玩家应一并恢复配套的 DLL。包内没有游戏、模组、存档或 DLL。

## 在自己的 CPU 上做对照

- 加入游戏启动参数 `-gamestatetimer`。先用上面的基础方案启动。把新生成的 `stellaris_mt.log` 导入助手第 2 步。只用原样的自动方案日志，避免把自定义的线程数当成基准。MTS 环境变量优先于 INI。版本错误、日志里出现失败模块或配置覆盖时，请先排查。
- 助手从日志中读取 3 个每日计算池和 1 个渲染池的实际大小。每个测试池从 4 条线程起才尝试减半，奇数向上取整，最多取 8。每轮保持主调度为 Auto，不改超线程、核心亲和性、AI 规则或事件脚本。重复方案会合并。
- 先挑一个候选。每次退出游戏、换入对应 INI、重新启动、加载同一存档，在相同速度、视角、模组、DLC、分辨率和后台负载下运行。建议按 **自动 → 候选 → 候选 → 自动** 交错测试。每次从月初起跑满 9 个月，避免自动保存、暂停和镜头操作。核对每轮日志中的 `threads`、`thr` 与卡片一致。把每轮的 `文档/Paradox Interactive/Stellaris/logs/gametimer_*.tsv` 分开保存到游戏目录外。完成后移除启动参数。
- 在每张卡片一次选中同组的全部 TSV。空组不参与。每组须有 2 至 10 份独立记录且轮数相同。单文件上限 16 MiB，合计 96 MiB。助手会检查起始日期、连续性、有效耗时、重复计时和共同区间。存档、暂停、视角、模组和设置是否一致仍需玩家确认。
- 第一次记录所在的起始月份和次月用于预热，再取共同的 3 至 6 个完整月。单日计时由游戏的 Day 记录提供，日期标注为这段时间结束的那一天。跨月取 1 日记录。每轮计算日耗时 P99 后求平均。若跨月每次都有 10 个 Micro 步骤、合计与当天用时相差不超过 0.02 毫秒，还会显示最后一步的平均耗时。
- 筛选条件为平均过天速度提升至少 3%，候选最慢的一轮也快过基准最快的一轮，日 P99 和跨月均值恶化各不超过 5%，最慢日恶化不超过 10%。取满足条件的最快候选，否则保留自动。这些是保守的筛选条件，仍需在自己的常用存档上复核。**日结算耗时无法替代屏幕帧间隔，移动镜头或会战不流畅时可恢复原配置。**

## 两个 DLL 是否冲突

压缩包附带可选的只读检查脚本，使用 PowerShell 7.2 或更高版本。按实际位置替换路径。第二个参数可以省略，若提供，应指向另一插件解压后准备复制到游戏目录的那一层。

```powershell
.\Test-PluginLayout.ps1 -GameDirectory 'D:\Games\Stellaris' -OtherPackageDirectory 'D:\Downloads\Plugin'
```

- 脚本只查所选目录顶层。它核对本项目已验证的两个 Windows DLL 哈希，比较 `version.dll` 和 `stellaris_mt.ini` 的重名与内容差异，区分配置开关、最近可核对的模块日志及其他分配器文件。它不加载 DLL、不运行游戏、不改写文件，也不联网。可加 `-AsJson`。
- `ConflictingNames` 列出**同名且内容不同**的文件。遇到同名 DLL 时先停止覆盖，核对两个项目支持的并用方式。任意改名可能导致某一方没有加载。未知哈希只表示超出已核对的样本。仅发现其他分配器文件也不能证明同时运行。
- 版本或时间不匹配的日志会显示 `Unconfirmed`。`VersionAndTimeMatch` 只表示版本和文件时间相符。空冲突列表无法排除运行中的冲突。可在各自支持的环境里单独测试，比较启动日志。若怀疑内存分配器，可只比较 G 与 I 或 E 与 F。不要把其他工具、个人路径、存档或崩溃转储直接公开。


## 一颗核心很忙，整机利用率却很低

任务管理器的“性能”页显示整机负载。要看游戏自己消耗了多少 CPU 时间，可以在 Windows 的 PowerShell 7.2+ 里运行以下可选脚本。先启动一个《群星》进程，等进入对局、取消暂停，再在相同视角和速度下采样。

```powershell
.\Measure-StellarisCpu.ps1 -Seconds 30
```

脚本每秒只读取一次进程和线程的累计 CPU 时间。它不会改变亲和性、优先级或游戏文件。结果不会输出用户名、进程 ID、线程 ID 或路径。没有游戏或发现多个同名进程时会停止。

| 字段 | 怎么理解 |
|---|---|
| `LogicalCpuEquivalents` | 进程累计 CPU 秒除以经过的秒数。例如 30 秒测试消耗 120 CPU 秒，相当于平均有 4 个逻辑处理器在运行游戏线程。不能将它当作物理核心数。 |
| `BusiestThreadPctOfOneCpu` | 整段里消耗 CPU 时间最多的同一条可跟踪线程，相对于一个逻辑处理器的占用比例。迁移到另一核心仍算同一线程。 |
| `BusiestThreadShareOfProcessPct` | 这条线程占整个游戏进程 CPU 时间的比例。它可能是主线程、渲染线程或工作线程，仅靠计时无法确定。 |
| `PeakOneIntervalThreadPct` | 所有采样区间里单条线程的最高比例。计时粒度和读取时间差可能让短区间略高于 100%。 |
| `TrackedToProcessPct`、`SkippedThreadReads` | 线程合计与进程 CPU 时间的比值和读取失败次数。短命线程、系统权限或取样时差会造成误差，覆盖不足时避免下结论。 |

`-AsJson` 输出汇总，`-Samples` 则输出每个区间的计数器，二者只能选一个。每个区间的最忙线程可能不同。`LocalLeader` 是每次运行从 1 开始的临时序号，便于判断最忙的是否总是同一线程。0 表示没有记录到忙线程。序号不能跨游戏启动或采样批次比较。若某一条线程长期接近满载而其他线程有空闲，优先对照跨月和日常推进耗时。要判断任务依赖、等待或迁移，还需要单独的调度分析。提高总占用率本身不算提速。

## 真实存档对照 · 2026-12-15

**本机上值得复测的是每日结算线程池。** 开启分配器时，Daily 两次用时接近，代价是画面提交间隔 P99 上升。自动基准两次相差 7.27 秒，平均值受较慢的一轮明显影响。不要将这里的百分比当作换一台电脑后的预期增幅。

| 分配器 | 方案 | 两轮 180 天用时 / 秒 | 均值 / 秒 ↓ | 同组过天速度 | 画面间隔 P99 / ms ↓ | 长帧 / 轮 ↓ | 跨月 / ms ↓ |
|:---|:---|---:|---:|---:|---:|---:|---:|
| 开 | Auto | 31.24 / 38.51 | 34.88 | 基准 | 126.5 | 6.5 | 678 |
| 开 | Render | 28.88 / 33.99 | 31.43 | +11.0% | 151.9 | 9.5 | 655 |
| 开 | Daily | 30.79 / 31.17 | 30.98 | +12.6% | 142.5 | 7.5 | 651 |
| 开 | Both | 28.85 / 34.53 | 31.69 | +10.1% | 143.9 | 7.5 | 688 |
| 关 | Auto | 30.23 / 30.87 | 30.55 | 基准 | 155.8 | 8.5 | 677 |
| 关 | Render | 34.32 / 30.21 | 32.26 | −5.3% | 149.1 | 7.5 | 686 |
| 关 | Daily | 32.90 / 34.58 | 33.74 | −9.5% | 143.9 | 8.0 | 714 |

**复测提示**　保持分配器关闭时，助手选择保留 Auto。开启分配器时，助手依照游戏日耗时筛选出 Daily。这里的两种建议都基于本机存档。画面提交节奏与过天速度可能朝不同方向变化，建议亲自检查实际操作时的流畅度。

### 测量条件

在同一台 Intel Core i5-13490F（6 大核、4 小核、16 个逻辑处理器）、32 GB 内存、RTX 3060、Windows 11 专业版 x64 上测量。离线无 DLC，58 项模组，DX11，1280 × 720 置底窗口。每轮重新加载同一后期存档，预热两个月，再在银河图静置快进 180 天。上游 v1.2.0 的自动调度在这台机器上选择 12 线程，渲染上限 40 Hz。本页的 Auto 是指定静置上限的测试基准。

- Auto 的三个每日辅助池与渲染辅助池均为 8。Render 只将渲染池改成 4。Daily 只将三个每日辅助池改为 4。Both 将这四个池都改成 4。MTS 主调度始终使用 Auto，未改动操作系统核心设置。
- 表中推进时间是月初标记之间的外部计时。速度按同组 Auto 平均用时除以候选平均用时再减 1。助手使用游戏计时文件的 Day 合计，两种方法会有毫秒级差异。每种配置有两轮计入，单轮数据见 [timings.csv](timings.csv)。P99 为同一方案两轮合并的成功 DXGI 画面提交间隔的最近秩分位数。它与助手显示的单日计算 P99 含义不同。长帧是超过 150 毫秒的提交间隔，按每轮平均统计。
- 置底只规定窗口层级。开启分配器时，前四轮计时期间系统焦点在游戏窗口，后四轮焦点在别处。各方案在两个条件中分别测了一次。关闭分配器时另行测量并采集进程 CPU 时间。比较使用各自的基准，避免把两组之差全归因于分配器。
- 此次测量针对一段后期存档，不能说明大规模战斗、全 DLC、其他电脑或长时间游玩的表现。内置测试还用 12 种**模拟**核心数检查了配置生成和错误处理，未在对应的 12 台电脑上跑游戏。

- 关闭分配器组按 Auto、Render、Render、Auto 顺序测量，再追加两轮 Daily。后两轮没有交错，时间顺序可能影响结果。没有测试关闭分配器的 Both。游戏计时与外部计时分列在 CSV，`focus_pct` 是计时段内游戏获操作系统焦点的采样占比。

### CPU 时间去了哪里

在关闭分配器的 6 轮中，从同一段 180 天内截取完整的约 1 秒采样窗口，单轮覆盖率为 94.7% 至 98.0%。[cpu.csv](cpu.csv) 的 `order` 对应 [timings.csv](timings.csv) 中 `allocator=0` 的同序号记录。按采样秒数加权，游戏进程消耗约 3.94 个逻辑处理器的时间，每个区间最忙线程的平均占用约为一个逻辑处理器的 94.1%。

首轮没有记录线程序号，标记为 NA。其余 5 轮共 154 个完整区间，每轮内部排第一的始终是同一条线程。日志无法确定它的职责，也无法据此推断它一直在同一个核心上运行。要分辨串行计算和等待，还需要进一步的调度分析。请不要把这些数字外推到其他处理器。

### 稳定性和取舍

- 开启分配器时共尝试 10 次，完成 8 次。Auto 和 Daily 各有一次在读档完成前发生访问冲突，随后用同一配置重试成功。两次都排除在速度表之外。发生问题时其中一次窗口曾最小化，另一次没有。两次异常的调用栈高度相似。
- 关闭分配器的 6 轮均完成。各种条件下测试次数很少，不能据此认定分配器导致闪退，也不能承诺关掉就能修复。
- 只改渲染池在两组呈现相反方向，两个池一起改也没有显示一致优势。助手保留自动调度，候选需要用自己的存档检验。挑选时还应复查长帧、会战、拖动镜头与启动情况。

## English

Extract the [offline ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/multicore-462/Stellaris-Multicore-462.zip) and open **Stellaris-Multicore.html** locally. The interface is in Chinese. Windows x64, Stellaris 4.6.2 (9281) and the [upstream v1.2.0 plugin](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0) are required for testing. Back up existing files with the game closed. The ZIP contains no game binaries or DLLs.

1. Pick 40 or 30 Hz and choose allocator off or on. The default G preset uses 40 Hz and allocator off. Download one `stellaris_mt.ini` beside the matching plugin. Keep scheduler auto-detection on. Restore the original INI to revert.
2. Run with `-gamestatetimer`. Select the stock preset's fresh `stellaris_mt.log`. The tool uses the reported worker counts to compare smaller auxiliary pools for rendering, daily simulation, or both. It never locks the game to a CPU or runs in the background.
3. Relaunch and load the same save each time. Run at least two rounds per group in alternating order. Keep conditions identical and avoid pauses. From a month start, run for nine months. Preserve the `gametimer_*.tsv` files separately. Select all runs per card together, check the confirmation box, then compare. Remove the launch option afterwards.
4. The tool skips the initial month and the following month, then compares up to six common full months. A candidate must gain at least 3% in simulation speed, beat the fastest baseline in every run, and limit regressions in daily P99, average month-end and the worst day to 5%, 5% and 10%. Otherwise keep Auto. Test camera movement and battles separately. The game timer measures simulation rather than presentation.
5. Run `./Measure-StellarisCpu.ps1 -Seconds 30` in PowerShell 7.2+ during play to compare game process CPU time and the busiest thread. CPU equivalents measure CPU seconds per elapsed second. They do not identify the main thread or explain waits. Use `-Samples` for per-interval counters or `-AsJson` for a summary.
6. Optional PowerShell 7.2+ layout check above. It compares same-name plugin files, flags stale logs and lists possible allocator components without loading or changing them. Empty findings cannot prove compatibility. Do not blindly overwrite or rename another plugin's DLL.

The test machine was a Core i5-13490F with 32 GB RAM and an RTX 3060 on Windows 11. The study used a 58-mod late-game save and no DLC. It recorded 14 completed runs of 180 days. Two additional launches with the allocator enabled crashed before loading completed. All six allocator-off runs completed. These are short observations and do not establish the cause of either crash. The timer selected smaller daily pools with the allocator on and retained Auto with it off. Performance on other CPUs is unverified.

## 源码与复核 / Development

[源码 / Source](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/multicore-462) · [许可 / License](LICENSE) · [逐轮数据 / Timings](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/multicore-462/timings.csv)

在仓库本目录使用 Node.js 18+ 和 PowerShell 7.2+。助手复用同一分支的 `community/game-time.js` 和四份实测配置模板。自动化单元测试使用合成数据和临时文本样本。原始游戏文件和真机日志不随仓库分发。

```powershell
node test-tuner.js
.\Test-LayoutFixtures.ps1
.\Build-Bundle.ps1
```

MIT. The four configuration templates are derived from tom63001's v1.2.0 Windows distribution. See LICENSE for the original notice.
