# 《群星》多核优化｜装了能快多少？怎么装？

## 同一个新档，快进 3 年要等多久？

**装上多线程插件和公开配置 G，开局三年平均比原版多等 1.10 秒。两次结果一快一慢。** 这里测的是游戏里过完 1,080 天，现实中要等多少秒。公开组两次过天速度相对原版分别为 +2.1% 和 −6.6%。本机实验版平均少等 8.30 秒，两次都快，尚未开放下载。

| 游戏版本和配置 | 第一次 | 第二次 | 平均用时 ↓ | 相对原版的过天速度 |
| --- | ---: | ---: | ---: | ---: |
| 原版，未装插件 | 49.31 秒 | 45.21 秒 | **47.26 秒** | 基准 |
| **玩家能下载** · 插件 v1.2.0 + G | 48.31 秒 | 48.39 秒 | **48.35 秒** | −2.3% |
| 本机实验版 1227c，未发布 | 38.74 秒 | 39.16 秒 | **38.95 秒** | +21.3% |

**哪些天要等得久？** 每轮平均有 5.5 天（原版）、3 天（公开 G）、0 天（本机实验版）用时超过 0.1 秒。一个游戏日里可能画了好几帧，这个数字不能当作画面卡顿次数。

本机是 **i5-13490F、32 GB 内存、RTX 3060、Windows 11**。用《群星》4.6.2（9281）新建一个 1,000 恒星的银河，观战者列表有 27 个电脑国家。没有模组和 DLC，后台太阳系视角，最高速度。每次从同一份存档开始，先跑 60 天再计时。**这是开局样本，不能推算你后期大档的提速。** [看每轮数据、启动耗时和测法](OBSERVER.zh-CN.md) · [English](README.en.md)

### 只想挂机快进，还能再快点吗？

可以试试[只改一行设置](FAST-FORWARD.zh-CN.md)。另做的四轮都装了公开插件，只调低快进运算过程中更新画面的频率。相对同期的 G 原设置，跑三年从 **45.47 秒降到 42.05 秒**，过天快 **8.1%**。代价是画面偶尔要等得更久。每轮取 25 秒，超过 50 毫秒的画面提交间隔从平均 0 次增加到 5.5 次。

**经常移动镜头、在意画面流畅的玩家，保留 G 原设置即可。** 这四轮的基准已经装了插件，不能把 8.1% 和上表的数字相加。

### 玩到后期呢？

- **现在就能试**　另一个装有 58 个模组的后期档，跑 180 天，旧插件 v1.1.0 用了 32.72 秒，换 v1.2.0 搭配 G 用了 31.47 秒，搭配 F 用了 27.08 秒。两套配置各测两次，F 更快，但超过 150 毫秒的画面停顿平均每轮多 1 次。[六套配置的详细比较][presets]
- **还在研究**　同一个后期档跑一年，早期插件配置用时 73.65 秒，本地实验版用时 51.17 秒，少等 22.48 秒。两边都装了插件。另一次实验把一处界面清理从 180 毫秒降到 4 毫秒，但整段 28 个月平均反而更慢。**下载下面的配置不会获得这些实验改动。** [累计成果](RESULTS.zh-CN.md) · [62 轮历史数据](benchmarks-462.csv)

## 第一次安装，跟着这四步走

适用于 **Windows 64 位，单人游戏，《群星》4.6.2（9281）**。下面以本次测试的 G 为例。插件由 [tom63001][up] 提供，这里提供配套设置和实测。G 让插件自动选线程，沿用游戏自身的内存分配方式。

### 1．核对版本，留好退路

1. 启动《群星》，看主菜单的版本号和括号里的四位数字。对不上 `4.6.2 (9281)` 就先停在这里，去看[插件支持的版本][plugin]。游戏刚更新，也要重新核对。
2. 给要玩的进度另存一份，退出游戏和启动器。铁人档、联机和带 DLC 的环境没做这轮测试，建议先拿普通单人新档试。
3. Steam 库里右键《群星》→ **管理 → 浏览本地文件**。找到 `stellaris.exe`，留着这个窗口。看不到文件后缀时，在 Windows 11 文件夹上方点 **查看 → 显示 → 文件扩展名**。
4. 检查同一层有没有 `version.dll` 和 `stellaris_mt.ini`。已有这个插件就把旧文件复制到游戏目录外的备份文件夹。**如果已有的 DLL 来自其他工具或你不清楚来源，先别覆盖或改名。** 从未装过且两个文件都没有，可以直接继续。

### 2．下两个压缩包，各取一个文件

| 点这里下载 | 解压后打开哪里 | 只拿这个文件 |
| --- | --- | --- |
| [① 多线程插件 v1.2.0，Windows 版][winzip] | `stellaris_mt_universal_win64.zip` 解压后的第一层 | `version.dll` |
| [② 社区配置 G][gzip] | `TMTS-1.2.0-G-smooth-auto.zip` 解压后进入 `G-smooth-auto` | `stellaris_mt.ini` |

右键压缩包 → **全部解压**。第一个包里也有同名设置文件，本次用第二个包里的。已经装好上游 v1.2.0 的玩家只需下载②，备份后换设置。下载按钮打不开时可到[原作者发布页的 Assets][plugin]和[配置列表][presets]按文件名找。不要点本仓库的绿色 **Code → Download ZIP**，那是源码。

### 3．放在一起，启动检查

把上表两个文件放到第 1 步打开的窗口里。装好后应能在同一层看到这三个文件，游戏程序本身不用改。

```text
Stellaris
├── stellaris.exe       游戏原有的程序
├── version.dll         来自插件包
└── stellaris_mt.ini    来自 G 配置包
```

照常从 Steam 启动。启动器的模组列表里不用勾选它。进入主菜单后，回到上面的文件夹，找到**修改时间是这次启动**的 `stellaris_mt.log`。用记事本打开，按 Ctrl + F 逐个查找。

| 搜索内容 | 看到什么才对 |
| --- | --- |
| `is_stellaris=1` | 同行有 `v1.2.0` 和 `v4.6.2 (9281)`，插件识别到了游戏 |
| `CONFIG: loaded` | 这一行的文件名是 `stellaris_mt.ini` |
| `fast_hz=40` | G 的静止银河图快进设置已读入。40 是该场景的画面刷新上限，不是加速 40% |
| `allocator` | 在 `OPT MODULE allocator` 这一行看到 `enabled=0` |

找不到新日志，先检查是否多套了一层解压文件夹、扩展名是否重复。日志里的设置对不上，检查是否误用了第一个包的 INI。核对通过后先开普通新局，试试暂停、快进、保存和重读，再用常用存档的副本试玩。

### 4．想退回去，怎么做？

- **首次安装后想恢复原版**　完全退出游戏，只移走第 3 步自己放进去的两个文件。保留 `stellaris.exe` 和存档。旧日志可以留着，注意看修改时间。
- **从旧插件升级**　退出后把备份的 DLL 和 INI 成对放回。只换过同版本的配置，就只放回原来的 INI。
- **遇到闪退、存档打不开或游戏更新**　先按上面的方法还原，用备份存档验证。不要覆盖唯一的存档，也不要删除其他插件的同名文件。

## 用自己的档测一遍（可选）

1. 想比原版，先在未安装插件时测量，或按上面的方法还原到无插件状态。Steam 右键游戏 → **属性 → 通用 → 启动选项**。保留原有内容，末尾用空格隔开，添上 `-gamestatetimer`。
2. 读同一份手动存档，例如从 2500 年 1 月 1 日开始。保持视角不动，调到最快，跑过 2501 年 3 月 1 日再正常退出。两次都保持相同的模组、DLC、自动保存和后台程序。
3. 在 **文档 → Paradox Interactive → Stellaris → logs** 找到这次生成的 `gametimer_*.tsv`，复制到桌面，命名为 `A.tsv`。装上插件和 G，重新读原来的档，重复第 2 步，把新记录另存为 `B.tsv`。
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

## 项目来源

本仓库是 [tom63001 / TrueMultiThreadingStellaris][up] 的非官方社区分支。感谢原作者提供插件和源码。`main` 保留上游 v1.1.0 源码，工具维护在 [community-tools-462][community]。上面的安装教程使用原作者发布的 v1.2.0。研究版本尚未提供可安装的 DLL。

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
