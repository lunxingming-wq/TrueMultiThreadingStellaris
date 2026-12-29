# 《群星》真·多核与主线程引擎级优化（社区强化版 1227c）

![Stellaris v4.6.2 (9281)](https://img.shields.io/badge/Stellaris-v4.6.2%20(9281)-blue)
![Platform Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0078D6)
![Engine 35+ C++20/AVX2 Modules](https://img.shields.io/badge/Engine-35%2B%20C%2B%2B20%20%2F%20AVX2%20Modules-success)
![Tests 54/54 Suites PASS](https://img.shields.io/badge/Tests-54%2F54%20Suites%20PASS-brightgreen)
[![License MIT](https://img.shields.io/badge/License-MIT-blue)](LICENSE)

> **不删一个人口、不砍一点 AI 智商、不关科研船自动探索、不改任何游戏规则与存档。**
>
> 市面上的“性能优化 Mod”大多靠阉割游戏内容换速度；本项目是直接作用于 Clausewitz 引擎底层的**原生 C++20 / AVX2 / MASM64 运行时二进制优化补丁**。社区强化版 **`1227c`** 在完整继承原作者 [tom63001][up] **Stage 3A–9 多核并行底座**（5,000 星大银河读档 **`11.6×`**、周年推演 **`3.33×`**）的基础上，进一步针对玩家最痛的 **“后期一核有难八核围观”、“月初 `.01` 剧烈顿卡”、“几十个 Mod 黑屏读档三分钟”** 以及 **“4.6.2 原版引擎读档随机闪退”** 完成了 **16 项全新底层突破**——核心算子累计通过**数亿次实机逐字节影子对拍 `0` 误差验证**，仅需放入 **2 个文件**即插即用，移走即 100% 无痕还原。

**[⬇ 立即下载 1227c 预览版 1（Windows 64 位一键包 ZIP）][previewzip]** · [发布说明与 SHA-256][preview] · [四步保姆级安装教程](#第一次安装跟着这四步走) · [1227c 完整开源代码][source1227] · [构建与验证报告][verify1227] · [English](README.en.md)

## 58 个模组的后期存档，快进一年能省多久？

在 **i5-13490F、32 GB、RTX 3060、Windows 11** 上，用《群星》4.6.2（9281）同一份 2857 年存档，每组测两次。**原作者默认版每年平均省 48.58 秒，社区 1227c 预览版 1 省 87.86 秒。** 这里测的是上面能直接下载的包。四组都保留 58 个模组，基准只移除多线程插件。

| 方案 | 推进 360 天平均用时 ↓ | 过天速度相对无插件 | 每年超过 150 毫秒的画面间隔 ↓ |
| --- | ---: | ---: | ---: |
| 无多线程插件 | 125.73 秒 | 基准 | 98.5 次 |
| 原作者 v1.2.0 默认 | 77.14 秒 | +63.0% | 19.5 次 |
| 原作者 v1.2.0 + 社区 G | 66.38 秒 | +89.4% | 22 次 |
| **社区 1227c 预览版 1** | **37.87 秒** | **+232.0%（3.32 倍）** | **6.5 次** |

相对原作者默认设置，社区版过天速度为 **2.04 倍**。按现实时间算，每分钟超过 150 毫秒的画面间隔从 15.7 次降到 10.0 次。社区版长停顿较少，但平时更新画面的间隔更长。两轮各有 2 次和 11 次长间隔，体感可能不同。

本次用后台窗口快进，不能代表前台操作、其他硬件或所有存档。下文千星新档的 −2.3% 来自开局的 G 组合，不能代表原作者默认版的后期表现。不同测试的提速不能相加。[查看逐轮记录、启动与读档、月初耗时](LATE-GAME.zh-CN.md) · [对照数据 CSV](late-game-1227c/trials.csv)

## 其他场景与历史测试

`1227c` 实现的是 **“双层叠加式引擎加速”**：底层完整内置原作者的多核并行框架，顶层再叠加 **16 项主线程单核榨干、月初削峰与重度 Mod 专项突破**。以下每一项数据均对应各自实测基准与平台：

| 玩家痛点场景 | 实测战绩 | 对照基准与测试环境 |
| --- | --- | --- |
| **5,000 星大银河后期推演与读档**<br>（内置上游 Stage 3A–9 多核底座） | 读档 **`483.4 秒 → 41.6 秒`（`11.62×` 暴涨）**<br>过完 1 年 **`371.7 秒 → 111.7 秒`（`3.33×` 提速）** | 对比**无插件纯原版** `v4.6.2 (9281)`（2300 年、2.1 万舰船，`5800X3D + RTX 4080`）[上游详表](UPSTREAM.zh-CN.md) |
| **2857 年 + 58 个 Mod 终局过天**<br>（`1227c` 在多线程底座上**二段榨干**） | 360 天 **`73.65 秒 → 51.17 秒`（再提速 `+43.9%`）**<br>同批叠加界面降频再快 **`+8.4%`**、舰队汇总压至 **`37.78 秒`** | 对比**已安装上游 v1.2.0** 的同档基线（在多核底座之上再砍单核瓶颈，`i5-13490F`）[累计详表](RESULTS.zh-CN.md) |
| **后期月初 `.01` 顿卡与长停顿削峰**<br>（`1227c` 修正树与经济锁重构） | `>200ms` 重度顿卡 **`20.33 次 → 9.00 次`（腰斩 `−55.7%`）**<br>月初 `.01` 峰值 **`−23.8%`**，`>150ms` 累计卡顿总时长 **`−59.5%`** | 58 模组 2857 年后期档同构建开关交替实测（Wave 1–3 月初峰 28 胜 0 负，`i5-13490F`） |
| **千星开局新档快进 3 年（1,080 天）**<br>（彻底攻克前期“多线程负优化”） | **`47.26 秒 → 38.95 秒`（反超纯原版 `+21.3%`）**<br>`>100ms` 慢日 **`5.5 天 → 0 天` 清零**，内部启动 **`29.48 → 19.74 秒`** | 对比**无插件纯原版** `v4.6.2`（同场测试中上游 `v1.2.0+G` 为 `48.35 秒 / −2.3%`，`i5-13490F`）[六轮详情](OBSERVER.zh-CN.md) |
| **58 个重度 Mod 启动与读档黑屏**<br>（目录负缓存 + O(1) 查表 + 4 线程预热） | 连续启动至进档 **`181.39 秒 → 97.00 秒`（立砍 `−46.5%`）**<br>清缓存后 4 线程预读 **`103.72 → 76.22 秒`（再省 `26.5%`）** | 58 模组后期档交替实测（日志换行单遍写出另省约 `8 秒`；正式盘热缓存二次进档实测低至 **`27.4 秒`**） |
| **《群星》4.6.2 原版读档随机闪退**<br>（反汇编定位原版引擎内存越界写） | **26 次读档 `0` 闪退** + 58 Mod 大档连跑 **10 年（120 个月）`0` 崩溃**、`0` Windows 事件错误 | 精准拦截原版引擎 `0x001DD898` 悬垂 `modifier` 回填坏写（16 轮计数中 15 轮当场抓获并无损拦截） |

## 六大底层黑科技：为什么不改游戏规则，却能快这么多？

### 1．正面硬刚“一核有难、八核围观”——主线程单核定点减负

通过追踪 Windows 100 万次线程切换发现：即便开了传统多线程，后期主线程仍有 **`95.7%`** 时间跑满、**`43.5%`** 时间只有 1 颗核心孤军奋战。`1227c` 不再盲目拆分细碎外层任务，而是直接砍掉主线程上的海量空转：

- **每日战斗与空闲舰队跳过**（`opt_combat_sweep` + `opt_idle_fleet`）：每日战斗扫描从 `11.6 ms → 3.9 ms`；无战斗且无指令的舰队直接跳过无效轮询——120 个月实机跳过 **`2.15 亿次`（`215,159,575` 次）**，逐字节比对原算法 **`0` 误差**。
- **国家每日舰队汇总一次算完**（`opt_fleet_totals`）：单步从 `0.38 → 0.04 ms`，主线程等待舰队工作线程的时间从 `2.6 → 0.6 ms` 直降 **77%**。
- **距离排序与舰船设计权重复用**（`opt_distance_sort` + `opt_design_memo`）：复用舰船组件评估权重，2 月大批次日更新从 `176.2 → 77.0 ms`，经 **`283.8 万次`** 逐次重算核对 **`0` 差异**。

### 2．月初 `.01` 顿卡粉碎机——`ModNode` 惰性求值 + AVX2 + 5.71 亿次原子锁零跳过

- 扫描补齐引擎全部 5 个虚表入口（100% 覆盖），揪出占修正节点更新 **98.5%** 耗时的 6 大核心类，改为按需惰性物化 + AVX2 向量化合并（`opt_modnode_lazy` + `opt_modnode_fast`），6 类累计 CPU 耗时从 **`41.90s → 16.03s`（直降 `61.8%` / `2.61×`）**，UI 悬停查看 Tooltip 时自动无损展开，**`143.3 万次`** 实机影子比对 **`0` 差异**。
- 重构经济日结/月结热点（`opt_wave3`），将 **`99.990%`（实机 `5.71 亿次`）** 零值 `lock xadd` 总线原子锁争用直接无损跳过，月初 `.01` 停顿单步削减 **`23.8%`**（28 个月对比 28 胜 0 负）。

### 3．99.97% 命中的科研船与 AI 寻标缓存——告别“为了流畅被迫关自动探索”

传统后期防卡攻略总让玩家手动关掉科研船和工程船自动化。`1227c` 内置无损寻标与 AI 临时舰船作用域缓存（`opt_auto_survey`），实机命中率高达 **`99.972%`**，累计 **`423.2 万次`** 严苛对拍实现**舰船字节差异 `0`、随机数种子漂移 `0`**——放心开满自动探索与自动研究！

### 4．“无感级”智能 UI 节流与极速快进——看海省算力，鼠标一动 0 延迟满帧

- 右侧大纲列表与 Mod 新增的 **1,297 个界面按钮**原本每帧/每 0.1 秒反复重算；`opt_ui_refresh` 在后台看海时智能降频，每帧立省约 **`4.6 ms`**（整局推进提速 **`+8.4%`**，450 万次校验 `0` 漏显）；**一旦鼠标移入屏幕右侧 35% 或点击任意位置，0 延迟瞬间恢复原生满速刷新**。
- 5 速快进时自动在帧间隔内快速回绝每日数百万次窗口/鼠标重绘询问（`MTS_MIDTICK_FAST_DENY = 1` + `MTS_MIDTICK_RENDER_HZ = 15`；仅在原作者 `v1.2.0 + G` 上单开该限频即可快 **`+8.1%`**，详见[挂机快进单项实测](FAST-FORWARD.zh-CN.md)）。

### 5．重度 Mod 读档加速引擎——720 万次无效查盘内存秒回 + 4 线程后台预热

- 装了五六十个 Mod 后，游戏找文件要挨个敲遍所有 Mod 目录的门。`opt_file_index` 启动时先扫描一次目录建好内存负缓存，实机 **`720 万次`** “无此文件”直接内存秒回（系统复核 **`0` 误判**，9 局 `setup.log` 14,109 行逐行一致）；配合两张 13.5 万次读档长表 O(1) 索引（`opt_load_lookup`）及 587 万字超长日志单遍换行写出（`opt_log_lines`，直接抹平主线程 `6.5 秒` 内存搬移），58 模组启动立砍近半。
- 首次启动自动记录本机实际读取的约 2.57 万个文件清单，**第二次启动起**由 4 个低优先级后台线程提前顺序预热入内存，连系统杀毒扫描等待都一并提前消化。

### 6．替官方修掉 4.6.2 原版读档闪退 Bug + 全自动跨平台多核底座

- 通过两份完整崩溃转储逐指令溯源，证实困扰许多玩家的“进档 2–4 秒随机闪退”源于 **《群星》4.6.2 原版引擎 Bug**：启动读脚本时记下未定义 `modifier` 的裸地址，数组扩容搬家后在 `0x001DD898` 盲写 `对象+0x1A8`（如编号 `0xFC39`），直接踩坏新对象内存。`fix_stale_modifier_refs` 在回填前逐条校验对象合法性并保留原版逆序列表兼容，彻底根除这一隐患。
- 完整包含上游 Stage 3A–9 的 **35+ 个运行时模块**（16 线程 CSR 银河距离矩阵、`<220 KB` L2 驻留双向 Dijkstra 解除 512 星门上限、无锁 `TaskSlab` 与 `WakeFix`、并行 AI/日结/微更新/舰队移动/光环/殖民地/陆军/武器索敌/渲染），采用 **`MTS_SMT_THREADS = 0` 全自动线程策略 + Windows 原生调度**（通过 **1,112 项** Intel 大小核与 AMD 单/双 CCD、X3D 拓扑断言），默认关闭多占约 600 MB 内存的插件分配器，开箱即用。

## 分项实测详表与科学口径说明

### 一、千星新档 vs 无插件纯原版 六轮正反交替对照

| 测试版本与配置 | 第一轮 | 第二轮 | 平均用时 ↓ | 相对无插件原版过天速度 | 单日 >0.1 秒慢日 | 程序内部启动阶段 (`Startup real time`) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 原版《群星》，未装插件 | 49.31 秒 | 45.21 秒 | **47.26 秒** | 基准 | 平均 5.5 天 | 29.48 秒 |
| 原作者插件 v1.2.0 + 社区 G 配置 | 48.31 秒 | 48.39 秒 | **48.35 秒** | −2.3%（+2.1% / −6.6%） | 平均 3.0 天 | 38.69 秒 |
| **社区优化版 1227c（开发机同源构建）** | 38.74 秒 | 39.16 秒 | **38.95 秒** | **+21.3%**（+27.3% / +15.4%） | **0 天** | **19.74 秒** |

1,000 恒星、27 个电脑国家观战新档，无模组、无 DLC，后台太阳系视角最高速度，每次读同一存档先预热 60 天再连续计 1,080 天。一个游戏日内可能绘制多帧，“慢日”不等于画面掉帧次数；内部启动阶段取自游戏 `time.log`，不含完整进档等待。[六轮测法与逐日数据说明](OBSERVER.zh-CN.md) · [逐日微秒原始表](observer-days.csv)

### 二、58 个模组后期大档分阶段推进、读档与独立前沿实验

| 优化方向 | 同档实测结果 | 对比基准与测试轮数 | 1227c 下载包状态 |
| --- | --- | --- | --- |
| **后期推进 360 天（跨阶段累计）** | **73.65 秒 → 51.17 秒**（少等 22.48 秒，**过天提速 +43.9%** / 耗时缩短 30.5%）；>200ms 明显长卡顿从每轮 **20.33 次降至 9.00 次** | 已安装原作者 v1.2.0 本机基线（4 阶段共 9 轮；其中减少重复渲染检查同批约 +6.0%，距离排序同批约 +3.8%） | ✅ 已内置并启用 |
| **界面列表与按钮智能降频** | 360 天 **45.12 秒 → 41.63 秒**（**推进提速约 +8.4%**） | 更换显示环境后的同构建开关对照（6 关 / 6 开交替） | ✅ 已内置并启用 |
| **国家舰队每日汇总 + 减少空循环** | 360 天 **41.77 秒 → 37.78 秒**（同批帧提交数 999.3 → 808.0 共同影响） | 同构建多项组合开关对照（3 关 / 3 开交替） | ✅ 已内置并启用 |
| **58 模组连续启动至进档** | **181.39 秒 → 115.65 秒 → 97.00 秒**（**耗时降低 46.5%**）；日志大文本单遍换行另省约 **8 秒** | 同构建依次开启 Mod 目录文件索引、读档长表加速（3/3/3 轮交替） | ✅ 已内置并启用 |
| **清空文件缓存后的 4 线程预读** | **103.72 秒 → 76.22 秒**（平均少等 27.50 秒，**耗时降低 26.5%**；文件仍在热缓存时约 33.3 秒无额外差异） | 已开文件索引基础上切换 4 线程后台预读（6 关 / 6 开交替） | ✅ 已内置（第 2 次启动起生效） |
| **4.6.2 原版读档随机闪退修复** | 拦截启动回填 `modifier` 时的悬垂引用内存写坏；连续跑满 **120 个月（10 年）** 0 闪退、0 Windows 事件错误 | 针对《群星》4.6.2 原版引擎自身回填隐患（26 次开修复读档 0 闪退） | ✅ 已内置并启用 |
| **独立专项实验（未放入 1227c DLL）** | ① 界面列表裁剪多核+去重：每千项 **2.425 → 0.637 ms（局部 −74%）**；② [批量界面清理组件][ui]：1,174 对象清理 **180.19 → 3.99 ms（局部 −97.8%）**，但 28 个月总用时正反两组一快一慢（平均 85.33 → 90.92 秒） | 独立实验构建，用于专项瓶颈研究 | 🔬 独立开源源码，未合入下载包 |

完整计算公式、样本范围与原始数据见 [累计成果与测量方法](RESULTS.zh-CN.md) · [62 轮历史实测 CSV](benchmarks-462.csv)。

> [!NOTE]
> **科学口径与适用边界**
> - **不同基准百分比不可相加**：后期 58 模组档各组均在已安装插件的基础上分段或同批开关对照（未测该 58 模组档的无插件裸原版耗时），显示环境与缓存起点各异，严禁将 `+21.3%`、`+43.9%`、`+8.4%`、`−46.5%` 或上游 `3.33×` 直接相加串算。
> - **下载包与开发机实测包的一致性**：千星新档 `38.95 秒` 测自开发机同源构建（提交 `5771eea`）；当前发布的 **[1227c 预览版 1][preview]** 清理了编译与测试脚本中的本机盘符后干净重编译，**PE `.text` 可执行代码段 SHA-256 与实测版逐字节完全一致**（`ff1d45b2...`），64 项配置值完全相同，已通过 **54/54 套自动化测试** 并在 **58 模组后期档（2857.01 → 2858.03，共 15 个月）** 实机读档快进验证正常退出（尚未用重编译包单独重跑千星开局对照）。
> - **硬件与验证边界**：本仓库新增实测机为 `i5-13490F（6P+4E/16T）+ 32 GB + RTX 3060 + Windows 11`，上游 5,000 星/百年的基准测自 `Ryzen 7 5800X3D + RTX 4080`。其他 CPU 的多核拓扑已通过 1,112 项模拟测试，实机收益因存档、Mod 与硬件而异。预览版当前面向 Windows 64 位（`C:\Windows`）、Steam《群星》`4.6.2 (9281)` 普通单人局副本。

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
