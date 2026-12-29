# 《群星》多核与主线程优化 1227c｜装了能快多少？怎么装？

面向 **Steam《群星》`4.6.2 (9281)` · Windows 64 位单人游戏** 的开源性能优化补丁（基于 [tom63001 / TrueMultiThreadingStellaris v1.2.0][up] 深度改进并完整开源）。**自动按 CPU 识别线程数**，**完整保留科研船自动探索与研究**，不修改 `stellaris.exe` 与存档；压缩包内已配好插件和设置，**解压放入 2 个文件即生效，移走即无损恢复原版**。

**[⬇ 下载 1227c 预览版 1（Windows 64 位 ZIP）][previewzip]** · [发布说明与校验值][preview] · [四步保姆级安装教程](#第一次安装跟着这四步走) · [1227c 开源代码][source1227] · [构建与验证记录][verify1227] · [English](README.en.md)

## 装上到底能快多少？（实测收益总览）

### 一、对比无插件纯原版：同一个千星新档，快进 3 年要等多久？

**在测试机 i5-13490F 上，同一份千星新档快进 3 年（1,080 个游戏日），开发机同源构建的 1227c 比无插件原版平均少等 8.30 秒，过天推进速度快了 21.3%，单日超过 0.1 秒的“慢日”从平均 5.5 天降到 0 天。**

| 测试版本与配置 | 第一轮 | 第二轮 | 平均用时 ↓ | 相对无插件原版过天速度 | 单日 >0.1 秒慢日 | 程序内部启动阶段 (`Startup real time`) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 原版《群星》，未装插件 | 49.31 秒 | 45.21 秒 | **47.26 秒** | 基准 | 平均 5.5 天 | 29.48 秒 |
| 原作者插件 v1.2.0 + 社区 G 配置 | 48.31 秒 | 48.39 秒 | **48.35 秒** | −2.3%（+2.1% / −6.6%） | 平均 3.0 天 | 38.69 秒 |
| **社区优化版 1227c（开发机同源构建）** | 38.74 秒 | 39.16 秒 | **38.95 秒** | **+21.3%**（+27.3% / +15.4%） | **0 天** | **19.74 秒** |

- **测法与环境**：`i5-13490F（6 大核 + 4 小核 / 16 线程）、32 GB 内存、RTX 3060、Windows 11 Pro x64`，《群星》`4.6.2 (9281)`，1,000 恒星、27 个电脑国家观战新档，无模组、无 DLC，后台太阳系视角最高速度，每次读同一存档先预热 60 天再连续计 1,080 天。一个游戏日内可能绘制多帧，“慢日”不等于画面掉帧次数；内部启动阶段取自游戏 `time.log`，不含完整进档等待。[六轮测法与逐日数据说明](OBSERVER.zh-CN.md) · [逐日微秒原始表](observer-days.csv)
- **公开下载包与上表实测版的关系**：上表 `38.95 秒` 测自开发机同源构建（源码提交 `5771eea`）。今天开放下载的 **[1227c 预览版 1][preview]** 是清理构建与测试脚本中的本机盘符后独立重编译的通用包——**可执行代码段（PE `.text`）SHA-256 与实测版逐字节一致**，64 项配置值完全相同，已通过 **54/54 套自动化测试** 并在 **58 个模组的后期存档副本（2857.01.01 → 2858.03.01，共 15 个月）** 上完成实机读档与快进验证，尚未用重编译包单独重跑一遍上表的千星开局无插件对照。开局成绩不能直接推算后期大档或其他电脑的提速幅度。

### 二、玩到后期重度 Mod 大档呢？（累计优化成果汇总）

以下是针对 **58 个模组的后期大档（2857–2858 年）** 所做的分阶段与同批开关实测，列出核心成果、对比基准以及是否已内置于 `1227c` 下载包中：

| 优化方向 | 同档实测结果 | 对比基准与测试轮数 | 1227c 下载包状态 |
| --- | --- | --- | --- |
| **后期推进 360 天（跨阶段累计）** | **73.65 秒 → 51.17 秒**（少等 22.48 秒，**过天提速 +43.9%** / 耗时缩短 30.5%）；>200ms 明显长卡顿从每轮 **20.33 次降至 9.00 次** | 已安装原作者 v1.2.0 本机基线（4 阶段共 9 轮；其中减少重复渲染检查同批约 +6.0%，距离排序同批约 +3.8%） | ✅ 已内置并启用 |
| **界面列表与按钮智能降频** | 360 天 **45.12 秒 → 41.63 秒**（**推进提速约 +8.4%**） | 更换显示环境后的同构建开关对照（6 关 / 6 开交替） | ✅ 已内置并启用 |
| **国家舰队每日汇总 + 减少空循环** | 360 天 **41.77 秒 → 37.78 秒**（同批帧提交数 999.3 → 808.0 共同影响） | 同构建多项组合开关对照（3 关 / 3 开交替） | ✅ 已内置并启用 |
| **58 模组连续启动至进档** | **181.39 秒 → 115.65 秒 → 97.00 秒**（**耗时降低 46.5%**）；日志大文本单遍换行另省约 **8 秒** | 同构建依次开启 Mod 目录文件索引、读档长表加速（3/3/3 轮交替） | ✅ 已内置并启用 |
| **清空文件缓存后的 4 线程预读** | **103.72 秒 → 76.22 秒**（平均少等 27.50 秒，**耗时降低 26.5%**；文件仍在热缓存时约 33.3 秒无额外差异） | 已开文件索引基础上切换 4 线程后台预读（6 关 / 6 开交替） | ✅ 已内置（第 2 次启动起生效） |
| **4.6.2 原版读档随机闪退修复** | 拦截启动回填 `modifier` 时的悬垂引用内存写坏；连续跑满 **120 个月（10 年）** 0 闪退、0 Windows 事件错误 | 针对《群星》4.6.2 原版引擎自身回填隐患（26 次开修复读档 0 闪退） | ✅ 已内置并启用 |
| **独立专项实验（未放入 1227c DLL）** | ① 界面列表裁剪多核+去重：每千项 **2.425 → 0.637 ms（局部 −74%）**；② [批量界面清理组件][ui]：1,174 对象清理 **180.19 → 3.99 ms（局部 −97.8%）**，但 28 个月总用时正反两组一快一慢（平均 85.33 → 90.92 秒） | 独立实验构建，用于专项瓶颈研究 | 🔬 独立开源源码，未合入下载包 |

> **必读口径说明**：**不同表格的百分比不能相加！** 上面 58 模组后期档的测试基准**已经安装了多线程插件**（该后期档未做无插件原版对照），且不同批次的显示环境、文件缓存起点不同，不能把 `+21.3%`、`+43.9%`、`+8.4%`、`−46.5%` 串算或叠加。完整计算公式与限制见 [累计成果与测量方法](RESULTS.zh-CN.md) · [62 轮历史实测 CSV](benchmarks-462.csv)。

### 三、用大白话讲：为什么《群星》后期会卡？1227c 改了哪里？

大家常说的“一核有难、八核围观”是真实存在的：实测后期对局中主线程 `95.7%` 的时间跑满，超过 `43%` 的时间只有 1 个核心独自干活。光把零碎计算往多核分收益有限，**核心思路是帮主线程砍掉重复劳动**：

1. **自动适配 CPU，不绑死硬件**：`MTS_SMT_THREADS = 0` 自动选择辅助线程数并交由 Windows 原生调度（1,112 项代码测试覆盖 Intel 大小核与 AMD 单/双 CCD、X3D 模拟拓扑，实机游戏验证目前仅限上述 `i5-13490F`），默认关闭会多占约 600 MB 内存的插件分配器。
2. **砍掉每日舰队与寻路空转，保留科研船自动化**：跳过无战斗和无指令舰队的每日无效检查、一次算完国家舰队每日汇总、加速距离排序、舰船设计权重复用与自动寻标缓存，**无需为了帧率忍痛关掉科研船自动探索与自动研究**。
3. **快进与界面智能省力，操作时立即恢复原速**：最高速快进时减少运算中途多余画面刷新（`MTS_MIDTICK_RENDER_HZ = 15`；此前在原作者 v1.2.0 + G 配置上单独打开这一行，3 年过天快 **8.1%**，详见 [挂机快进单项实测](FAST-FORWARD.zh-CN.md)）；右侧大纲列表和上千个 Mod 按钮闲时降低重算频率，鼠标移近右侧或点击时瞬间恢复原速，不改任何游戏数值。
4. **Mod 文件目录清单 + 二次启动后台预读**：先给各个 Mod 目录建索引，找不到的文件直接跳过不再反复查盘；读档长表改为快速索引；并在第一次启动时记下打开过的文件名单，从**第二次启动起**用 4 个后台低优先级线程提前预读。
5. **顺手拦住原版 4.6.2 的读档闪退隐患**：在游戏启动回填加成编号前检查目标地址有效性，防止写坏内存导致进档几秒后闪退。

## 第一次安装，跟着这四步走

> **适用范围**：**仅限 Windows 10/11 64 位（系统目录为 `C:\Windows`，游戏装在任意盘均可） · Steam《群星》`4.6.2 (9281)` · 普通单人游戏**。本包为未签名的社区预览版，请先用存档副本体验；未验证旧版（如 3.14）、联机、铁人档、带 DLC 的全组合或非标准系统目录。

### 1．核对游戏版本，给存档和旧插件留好备份

1. 启动游戏，看主菜单显示的版本号与括号内四位校验码，必须严格对应 `4.6.2 (9281)`（游戏刚更新或版本不符请勿安装）。把要玩的存档另存一份副本，然后完全退出游戏和启动器。
2. 在 Steam 库右键《群星》→ **管理 → 浏览本地文件**，找到 `stellaris.exe` 并留着这个文件夹窗口。若看不到 `.exe` / `.dll` 后缀，在 Windows 11 文件夹顶部点 **查看 → 显示 → 勾选「文件扩展名」**。
3. **检查同一层有没有现成的 `version.dll`**：
   - 从未装过、目录里没有 `version.dll` 和 `stellaris_mt.ini` → 直接进第 2 步。
   - 确定是以前装过的多线程插件 → 把旧 `version.dll`、`stellaris_mt.ini`（以及可能存在的 `stellaris_mt_files.txt`）一起**剪切移到游戏目录以外**的备份文件夹。
   - **如果已有的 `version.dll` 来自其他补丁/工具，或者你不确定来源 → 先停下，切勿覆盖、改名或混装！**

### 2．下载 1 个压缩包，解压后只放 2 个文件

点击下载 **[Stellaris-MT-1227c-preview1-win64.zip][previewzip]**（若直链较慢，可打开[预览版发布页][preview]在下方 **Assets** 下载同名文件）。

- **防踩坑提醒**：① **不要**点 GitHub 页面右上角绿色的 `Code → Download ZIP`（那是开发源码，直接放进游戏无效）；② 本包已经配好专属设置，**不要**与原作者 v1.2.0 的文件或社区 `G`/`F` 等旧预设混装；③ 不要复制包里的 `stellaris_mt.ini.example`。

右键下载好的 ZIP → **全部解压**，只复制里面的 **`version.dll`** 和 **`stellaris_mt.ini`** 两个文件，粘贴到 `stellaris.exe` 所在文件夹：

```text
Stellaris（游戏根目录）
├── stellaris.exe          游戏原有程序（不用改）
├── version.dll            从 1227c 安装包复制进来
└── stellaris_mt.ini       从 1227c 安装包复制进来
```

### 3．照常启动游戏，30 秒看日志确认生效

像平时一样从 Steam 启动游戏（**不需要**在启动器的「播放集 / 模组」里勾选任何东西）。

进入游戏主菜单后，切回刚才的游戏根目录，用**记事本**打开**修改时间是刚刚这次启动**的 `stellaris_mt.log`，按 `Ctrl + F` 搜索核对以下 4 项：

| 搜索关键词 | 看到什么说明正常生效 |
| --- | --- |
| `is_stellaris=1` | 同行带有 `v4.6.2 (9281)`，说明插件已识别游戏（注：基础版本号仍显示 `v1.2.0`，属正常现象） |
| `CONFIG: loaded 64 keys` | 配套的 64 项优化设置已完整读入（留意同行不应出现环境变量覆盖提示） |
| `opt_file_index` / `opt_ui_refresh` | 在这两个模块的 `OPT MODULE` 行看到 `installed=1` 且 `hooks_failed=0` |
| `smt=`、`auto=1` | 插件已按你的 CPU 自动分配线程数（不同电脑数字不同，不必是测试机的 12） |

- **小提示**：① 若没生成新日志，检查是否多套了一层解压文件夹或文件名变成了 `stellaris_mt.ini.txt`；② 启动后目录里可能会自动多出一个 `stellaris_mt_files.txt`（记录本机读过的文件清单，供**第二次启动起**后台预读加速；可随时删除，因内含本地路径**请勿公开发到网上**）；③ 核对无误后先开新局试试快进、暂停、存读档，再用常用存档副本游玩。

### 4．按个人手感微调，或随时退回纯原版

- **最高速快进时拖动镜头觉得不够丝滑**：完全退出游戏 → 记事本打开 `stellaris_mt.ini` → 找到生效的 `MTS_MIDTICK_RENDER_HZ = 15`，在最前面加上 `# ` 改成 `# MTS_MIDTICK_RENDER_HZ = 15` → 保存重启（只调运算中途刷新频率，别改 `MTS_RENDER_FAST_HZ`）。
- **觉得右侧大纲列表或 Mod 按钮刷新稍慢**：退出游戏 → 把 `MTS_OPT_UI_REFRESH_MASK = 3` 改成 `0` → 保存重启。
- **启动时硬盘读写过忙**：退出游戏 → 把 `MTS_OPT_FILE_INDEX_MASK = 7` 改成 `1`（仅保留目录索引，关闭后台预读）。
- **想彻底卸载退回原版 / 游戏刚更新 / 遇到闪退**：完全退出游戏，直接把放进去的 `version.dll`、`stellaris_mt.ini` 以及生成的 `stellaris_mt_files.txt` 移走或删除即可（之前备份过旧版插件的，把旧文件成对放回），对游戏本体零残留。请从[官方预览发布页][preview]核对文件 SHA-256（改过 INI 后 INI 哈希变化属正常）。

<details>
<summary>想使用原作者正式版 v1.2.0 + 社区 G / F 配置（或玩 3.14 旧版）？点此展开</summary>

先完全退出游戏，按第 4 步移出 1227c 的 `version.dll`、`stellaris_mt.ini` 与 `stellaris_mt_files.txt`。分别从[原作者 v1.2.0 Windows 包][winzip]取 `version.dll`，从[社区配置 G][gzip] 解压后的 `G-smooth-auto` 文件夹取 `stellaris_mt.ini`，放到 `stellaris.exe` 旁边。两套方案只能选一套，切勿混装。

相关入口：[原作者 v1.2.0 发布页（含其他版本说明）][plugin] · [六套实测预设对比与下载][presets] · [G 配置单改一行快进提速 8.1% 教程](FAST-FORWARD.zh-CN.md)

</details>

## 想用自己的存档测一遍快了多少？（可选）

1. 想对比原版，先在无插件状态下测一遍（或按上方第 4 步暂时移出插件）。在 Steam 右键《群星》→ **属性 → 通用 → 启动选项**，保留原有参数并在末尾用空格隔开添上 `-gamestatetimer`。
2. 读入同一份手动存档（例如从 `2500.01.01` 开始），保持视角不动、开最高速跑到 `2501.03.01` 后正常退出。对比前后请保持相同的模组、DLC、自动保存设置和后台程序。
3. 到 **文档 → Paradox Interactive → Stellaris → logs** 找到刚生成的 `gametimer_*.tsv`，复制到桌面并命名为 `A.tsv`。再装回 1227c 读同一份存档重跑一遍，新记录存为 `B.tsv`。
4. 下载并解压[卡顿对照工具][stallzip]，双击打开 `Stellaris-Stall-Check.html`。分别选择 `A.tsv` 和 `B.tsv`，开始日期填 `2500.03.01`、结束日期填 `2501.03.01`（跳过前两个月，正好比满 360 天），点「比较记录」；日期请按自己的存档调整。
5. 如果差距很小，把先后顺序反过来（先跑 B 再跑 A）再测一组；若两次结论相反，先别急着认定提速。测完记得删掉启动选项里刚加的 `-gamestatetimer`。

## 辅助工具箱、开源代码与实测数据（按需选用）

**只想玩游戏的玩家，装完上面的两个文件就大功告成了，不需要下载下面的工具。** 所有工具均为本地离线运行，不联网、不改存档。

### 玩家离线排查与配置工具

| 我想做什么 | 工具与适用范围 | 下载 / 入口 |
| --- | --- | --- |
| 找出最慢的几天，或对比画面提交间隔 | [卡顿对照][stall] · 独立运行，不需装插件 | [离线 ZIP][stallzip] |
| 排查静止的自动科研船和工程船 | [舰队自动任务检查][fleet] · 只读本地单人存档 | [离线 ZIP][fleetzip] |
| 安装前/后只读校验游戏版本、冲突文件与哈希 | 只读 PowerShell 环境校验脚本 | [Test-1227c.ps1][testscript1227] |
| 用自己的存档测试辅助线程数 | [多核配置实测助手][multi] · 面向已装原作者 v1.2.0 | [离线 ZIP][multizip] |
| 比较启动用时和两种核心调度方式 | [启动与多核对照][boot] · 面向已装原作者 v1.2.0 | [离线 ZIP][bootzip] |
| 从六套实测 INI 配置中选择起点 | [逐套说明与单独下载][presets] · 面向已装原作者 v1.2.0 | [配置合集 ZIP][presetszip] |

### 开源源码、校验记录与原始测试数据

| 内容 | 说明 | 入口 |
| --- | --- | --- |
| 1227c 完整 Windows 插件源码与 54 套测试 | 含可移植 MSVC 构建与测试运行器 | [community-1227c 分支][source1227] |
| 1227c 构建环境、代码段与包 SHA-256 明细 | 说明本次预览包实机校验范围与待验证项 | [VERIFICATION.md][verify1227] |
| 批量界面清理独立 C++17 组件（未合入 1227c） | 通用算法、测试与 4 轮正反实测数据 | [源码目录][ui] · [源码 ZIP][uizip] · [四轮数据 CSV][data] |
| 千星新档无插件对照详情与逐日数据 | 六轮原始记录、启动阶段计时与复算公式 | [OBSERVER.zh-CN.md](OBSERVER.zh-CN.md) · [observer-days.csv](observer-days.csv) |
| 挂机快进 8.1% 单项实测 | 原作者 v1.2.0 + G 单改一行的速度/卡顿权衡 | [FAST-FORWARD.zh-CN.md](FAST-FORWARD.zh-CN.md) · [fast-forward-days.csv](fast-forward-days.csv) |
| 后期累计成果与 62 轮历史数据 | 分阶段测法、单项贡献与读档实验明细 | [RESULTS.zh-CN.md](RESULTS.zh-CN.md) · [benchmarks-462.csv](benchmarks-462.csv) |
| 社区工具详细用法与早期研究 | 离线工具完整说明与前期定位笔记 | [README.zh-CN.md](README.zh-CN.md) · [RESEARCH.md][research] |

## 项目来源与致谢

本仓库是 [tom63001 / TrueMultiThreadingStellaris][up] 的非官方社区分支，衷心感谢原作者提供核心多线程框架与开源代码。仓库分支结构如下：

- **[community-1227c][source1227]**：存放社区优化版 `1227c` 完整 Windows 源码、配套 INI、只读校验脚本与 54 套测试。
- **[community-tools-462][community]**：存放离线网页分析工具、上游 `v1.2.0` 六套预设包与独立实验组件。
- **`main`（当前默认分支）**：提供玩家首页、实测数据、保姆级教程及上游 `v1.1.0` 历史归档。

[上游原版中文说明](UPSTREAM.zh-CN.md) · [Upstream English Docs](UPSTREAM.md) · [MIT 许可证](LICENSE) · [第三方开源声明](THIRD_PARTY_NOTICES.md) · 非官方社区开源项目，与 Paradox Interactive 无隶属关系。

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
[testscript1227]: https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-1227c/tools/Test-1227c.ps1
