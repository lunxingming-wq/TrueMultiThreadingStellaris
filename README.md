# 《群星》多核优化 1227c｜装了能快多少？怎么装？

## 同一个千星新档，快进 3 年能省几秒？

**在这台 i5-13490F 上，开发时测试的 1227c 比无插件原版平均少等 8.30 秒，过天速度快了 21.3%。** 下面是早前的六轮对照。今天能下载的预览版重新编译过，已通过后期读档和快进测试，尚未单独复测这组提速。

**[下载 1227c 预览版 1（Windows 64 位 ZIP）][previewzip]** · [发布说明和校验值][preview] · [完整源码][source1227] · [验证记录][verify1227] · [English](README.en.md)

适用于 **Steam《群星》4.6.2（9281），普通单人游戏**。插件会按处理器自动选线程数，保留科研船自动探索和研究。这个压缩包已带配套设置，只需下载一次。首次使用请先看下方安装步骤。

| 游戏版本和配置 | 第一次 | 第二次 | 平均用时 ↓ | 相对原版的过天速度 |
| --- | ---: | ---: | ---: | ---: |
| 原版，未装插件 | 49.31 秒 | 45.21 秒 | **47.26 秒** | 基准 |
| 原作者插件 v1.2.0 + G | 48.31 秒 | 48.39 秒 | **48.35 秒** | −2.3% |
| 1227c 开发机原构建 | 38.74 秒 | 39.16 秒 | **38.95 秒** | +21.3% |

**哪些天要等得久？** 每轮平均有 5.5 天（原版）、3 天（原作者插件 + G）、0 天（1227c 开发机原构建）用时超过 0.1 秒。一个游戏日里可能画了好几帧，这个数字不能当作画面卡顿次数。

本机是 **i5-13490F、32 GB 内存、RTX 3060、Windows 11**。用《群星》4.6.2（9281）新建一个 1,000 恒星的银河，观战者列表有 27 个电脑国家。没有模组和 DLC，后台太阳系视角，最高速度。每次从同一份存档开始，先跑 60 天再计时。**这是开局样本，不能推算你后期大档的提速。** [看每轮数据、启动耗时和测法](OBSERVER.zh-CN.md)

### 下载包实际跑过哪些场景？

预览版用带 **58 个模组** 的后期存档副本，从 2857.01.01 快进到 2858.03.01，正常退出。日志里仍有模组或脚本报错。这个测试检查能否读档和推进，未对照无插件原版。其他 Intel 和 AMD 核心布局做过调度代码测试，实机跑游戏的只有上面这一台。

快进时，预览版会减少运算中途的画面更新。日期可能走得更快，拖镜头却可能感觉不够顺。下面有单独恢复这项设置的办法。[此前在原作者插件 + G 上测得的 8.1%](FAST-FORWARD.zh-CN.md) 有自己的对照组，不能再加到上表里。

<details>
<summary>展开看后期旧版对照与实验结果</summary>

- **原作者插件与社区配置**　一个装有 58 个模组的后期档，跑 180 天，旧插件 v1.1.0 用了 32.72 秒，换 v1.2.0 搭配 G 用了 31.47 秒，搭配 F 用了 27.08 秒。两套配置各测两次，F 更快，但超过 150 毫秒的画面停顿平均每轮多 1 次。[六套配置的详细比较][presets]
- **早期实验**　同一个后期档跑一年，早期插件配置用时 73.65 秒，本地实验版用时 51.17 秒，少等 22.48 秒。两边都装了插件。另一次实验把一处界面清理从 180 毫秒降到 4 毫秒，但整段 28 个月平均反而更慢。这次批量清理实验没有集成到 1227c，以上数字也不能当成预览包的提速。 [累计成果](RESULTS.zh-CN.md) · [62 轮历史数据](benchmarks-462.csv)

</details>

## 第一次装 1227c，跟着这四步走

先确认 Windows 为 **64 位，系统目录为 `C:\Windows`**。游戏可以装在任意盘。这是未签名的社区预览包，建议使用普通单人局副本。

### 1．确认版本，备份进度和旧插件

1. 先开游戏，看主菜单版本号和四位校验码。版本有变化时请等对应版本的验证。先把重要存档另存一份，退出游戏和启动器。此预览没有验证联机、铁人、带 DLC 的组合或非标准 Windows 系统目录。
2. Steam 库里右键《群星》→ **管理 → 浏览本地文件**。找到 `stellaris.exe`。在 Windows 11 的「查看 → 显示」里勾选「文件扩展名」。
3. **先看同一层有没有 `version.dll`。** 如果已有 DLL 来自其他工具，或不知道它的来源，先停下，不要覆盖、改名或混装。如果确定是以前安装的本插件，把旧 `version.dll`、`stellaris_mt.ini` 一起移到游戏目录外的备份文件夹。原有的 `stellaris_mt_files.txt` 也请一并备份移出。

### 2．解压后只复制两个文件

[下载 Stellaris-MT-1227c-preview1-win64.zip][previewzip]。若链接打不开，请到[发布页][preview]的 **Assets** 找同名文件。绿色 Code 按钮下的 Download ZIP 是源码。不要混用原作者插件或 G 等其他预设。

对下载的 ZIP 右键 → **全部解压**。从解压出的文件夹中只复制 `version.dll` 和 `stellaris_mt.ini`，粘贴到能看到 `stellaris.exe` 的位置。不要改游戏程序，不用动 Windows 系统文件。不要复制 `stellaris_mt.ini.example`。

```text
Stellaris
├── stellaris.exe        原游戏
├── version.dll          本包
└── stellaris_mt.ini     本包
```

### 3．启动后确认已生效

照常启动，不用在启动器模组列表里勾选。进主菜单后看游戏目录有没有本次启动时间的 `stellaris_mt.log`。用记事本打开，按 Ctrl + F 查找下表内容。

| 要找的字样 | 怎么判断 |
| --- | --- |
| `is_stellaris=1`、`v4.6.2 (9281)` | 已识别本次目标。日志仍显示基础版本 v1.2.0，单看这一行分不出社区版 |
| `CONFIG: loaded 64 keys` | 配套设置已载入。检查同一行有没有其他环境设置覆盖它 |
| `opt_file_index` 和 `opt_ui_refresh` | 找到两项各自的 `OPT MODULE` 行，核对 `installed=1` 和 `hooks_failed=0` |
| `smt=`、`auto=1` | 插件按 CPU 自动选择线程数。不同机器的数字可以不同，不要照抄测试机的 12 |

没有新日志时，检查是否多套了一层文件夹、扩展名是否重复。确认生效后，先开新局，试试快进、暂停、切换视角和存读档。再试常用存档副本。处理器总占用率高低不能直接证明提速。用同一份存档、同样速度和视角测完一个游戏年，再看要等多少秒。

### 4．调整体验或恢复原版

- **快进时画面不够顺**　退出后用记事本打开本包的 INI。在 `MTS_MIDTICK_RENDER_HZ = 15` 这个生效行前加上 `# `，保存并重启。这里调的是快进运算中途的更新频率。不要顺手改 `MTS_RENDER_FAST_HZ`。
- **右侧列表或模组按钮更新不及时**　把 `MTS_OPT_UI_REFRESH_MASK = 3` 改为 `0`，退出后保存再启动。
- **启动时磁盘忙**　先退出，试把 `MTS_OPT_FILE_INDEX_MASK = 7` 改成 `1`，仅保留文件索引。原设置可能在游戏文件夹写入 `stellaris_mt_files.txt`，其中会有本地文件名或路径，请勿公开。第一次启动和后续启动效果可能不同。
- **闪退、插件未识别、出现加载失败或游戏刚更新**　退出游戏，移走自己装的两个文件，及本次生成的文件列表。之前用其他版本的，把旧 DLL、INI 和原有列表一起放回去。先用存档副本检查。不要删除其他工具的 DLL，不要用当前测试覆盖唯一存档。
- 此包没有签名。请从[本仓库的预览发布页](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/tag/community-1227c-preview.1)核对下载及校验值。设置文件改过后哈希会变化。只用于普通单人测试，不保证所有 CPU 和模组组合都能加速。

## 用自己的档测一遍（可选）

1. 想比原版，先在未安装插件时测量，或按上面的方法还原到无插件状态。Steam 右键游戏 → **属性 → 通用 → 启动选项**。保留原有内容，末尾用空格隔开，添上 `-gamestatetimer`。
2. 读同一份手动存档，例如从 2500 年 1 月 1 日开始。保持视角不动，调到最快，跑过 2501 年 3 月 1 日再正常退出。两次都保持相同的模组、DLC、自动保存和后台程序。
3. 在 **文档 → Paradox Interactive → Stellaris → logs** 找到这次生成的 `gametimer_*.tsv`，复制到桌面，命名为 `A.tsv`。安装 1227c 预览版，重新读原来的档，重复第 2 步，把新记录另存为 `B.tsv`。
4. [下载卡顿对照工具][stallzip]，解压并双击 `Stellaris-Stall-Check.html`。分别选 A 和 B，开始填 `2500.03.01`，结束填 `2501.03.01`，点「比较记录」。这样跳过头两个月，正好比较 360 天。日期请按自己的存档改。
5. 如果差距很小，换成先跑 B 再跑 A。只要前后两次结论相反，就先别急着认定提速。测完删掉刚加的启动选项，保留其他参数。

## 其他工具，按需选用

下面是本地分析工具和配置包。**只想玩游戏，装完上面的两个文件就可以了。** 打开分析网页不会改变游戏速度。

| 我想做什么 | 工具与用法 | 下载 |
| --- | --- | --- |
| 找出最慢的几天，或比较画面间隔 | [卡顿对照][stall] · 可独立运行 | [离线 ZIP][stallzip] |
| 排查静止的自动科研船和工程船 | [舰队自动任务检查][fleet] · 只读存档 | [离线 ZIP][fleetzip] |
| 用自己的存档测试辅助线程数 | [多核配置实测助手][multi] · 需上游 v1.2.0 | [离线 ZIP][multizip] |
| 比较启动用时和两种核心调度方式 | [启动与多核对照][boot] · 需上游 v1.2.0 | [离线 ZIP][bootzip] |
| 从六套实测配置中选择起点 | [逐套说明与单独下载][presets] · 需上游 v1.2.0 | [配置合集 ZIP][presetszip] |

[完整工具用法](README.zh-CN.md) · [全部社区项目][community] · [界面清理实验源码][ui] · [C++ 源码与测试 ZIP][uizip] · [四轮数据][data] · [早期研究][research]

<details>
<summary>想复测表里的原作者 v1.2.0 + G？</summary>

先退出游戏，按上面的还原步骤移出社区版。分别从[原作者 v1.2.0 Windows 包][winzip]取 `version.dll`，从[配置 G][gzip]的 `G-smooth-auto` 文件夹取 `stellaris_mt.ini`，放到游戏程序旁边。两套方案只能选一套。[原作者发布说明][plugin] · [G 方案可选调整](FAST-FORWARD.zh-CN.md)

</details>

## 项目来源

本仓库是 [tom63001 / TrueMultiThreadingStellaris][up] 的非官方社区分支。感谢原作者提供插件和源码。1227c 基于上游 v1.2.0，完整 Windows 源码和构建说明见 [community-1227c][source1227]。`main` 保留上游 v1.1.0 历史源码和玩家指南，工具维护在 [community-tools-462][community]。

[上游中文文档](UPSTREAM.zh-CN.md) · [Upstream English](UPSTREAM.md) · [MIT 许可证](LICENSE) · [第三方声明](THIRD_PARTY_NOTICES.md) · 与 Paradox Interactive 无隶属关系。

[winzip]: https://github.com/tom63001/TrueMultiThreadingStellaris/releases/download/v1.2.0/stellaris_mt_universal_win64.zip
[gzip]: https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-G-smooth-auto.zip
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
[previewzip]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/download/community-1227c-preview.1/Stellaris-MT-1227c-preview1-win64.zip
[preview]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/tag/community-1227c-preview.1
[source1227]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-1227c
[verify1227]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-1227c/VERIFICATION.md
