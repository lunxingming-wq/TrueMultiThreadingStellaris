# 《群星》社区修正与逐日计时

**[卡顿对照工具](stall-check/) · [下载离线 ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/stall-check/Stellaris-Stall-Check.zip)**　比较同档过天速度、慢日或画面间隔。无需安装插件。

**[批量界面清理优化](ui-cleanup/) · [下载 C++17 源码与测试](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/ui-cleanup/Stellaris-UI-Cleanup-Source.zip)**　针对大批界面对象移除时的重复搜索。供开发者接入，附 i5-13490F 实测范围，不含游戏 DLL。

**[多核配置实测助手](multicore-462/) · [下载离线工具包](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/multicore-462/Stellaris-Multicore-462.zip)**　用自己的存档对比工作线程数，另附只读 CPU 计时和插件文件检查。

**[舰队自动任务检查器](fleet-462/) · [下载离线工具包](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/fleet-462/Stellaris-Fleet-462.zip)**　只读检查单人存档中仍有自动任务的静止工程船和科研船，无需安装插件。

**[v1.2.0 选配置 · 六套单独下载](presets-120-13490f/) · [下载全部配置 ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-all.zip)**　《群星》4.6.2，i5-13490F 后期实测。仅含配置和说明数据，插件请用[上游 v1.2.0](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0)。

**适用范围为 Windows x64、《群星》4.6.2（9281）。** 此分支提供可直接用的离线工具和 C++ 候选修复。使用工具无需替换 DLL。下载后请先解压整个目录，以下命令在 `community` 目录的 PowerShell 7 中运行。

[下载本分支 ZIP](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/archive/refs/heads/community-tools-462.zip) · [English](USAGE.md) · [实测和限制](BENCHMARKS.md)

## 1　按需修复创意工坊脚本

只运行下面一行，工具会查找 Steam 库并列出三个受支持的项目。此步骤只读，不会扫描存档或改动播放集。

```powershell
.\WorkshopFixes.ps1
```

| 选择项 | 必须已安装的模组 | 修正内容 |
|---|---|---|
| Jutta | [jutta2.0](https://steamcommunity.com/sharedfiles/filedetails/?id=3482003950) | 六处判断先检查舰队领袖是否存在，其中两处先筛选正在交战的舰队。 |
| Scope | [新大类：萝莉](https://steamcommunity.com/sharedfiles/filedetails/?id=3361400863) | 移除舰船受击回调中作用域错误的国家事件调用，保留每月及其他调用。 |
| MECR | [MECR](https://steamcommunity.com/sharedfiles/filedetails/?id=2652578379) | 只移除已知决议脚本开头的 UTF-8 BOM，修复菜单中的 ai_weight、effect 等异常条目。 |

- **Ready** 表示文件 SHA-256 与实测版本一致。只选择自己启用的模组。
- **Missing** 表示没有找到该脚本。**Changed** 表示文件已变，旧修正可能遮住更新。先关闭对应修正，等待复核。
- 自动查找失败或有多个 Steam 库时，在每条命令末尾指定 `-WorkshopRoot 'D:\SteamLibrary\steamapps\workshop\content\281990'`。请替换为自己的路径。
- 工具仅核对给定文件，无法判断全部模组的加载顺序和覆盖冲突。游戏更新后也要重新确认兼容性。

例如只给 Jutta 和 MECR 生成修正。单独生成时改成 `-Include Jutta` 或 `-Include MECR`，受击事件修正用 `-Include Scope`。

```powershell
.\WorkshopFixes.ps1 -Action Generate -Include Jutta,MECR
.\WorkshopFixes.ps1 -Action Verify   -Include Jutta,MECR
```

1. 默认输出到本目录下的 `build`。脚本先检查全部所选输入和预期输出哈希，不覆盖同名项目。Verify 只读核对本工具生成的文件。生成中断时检查输出目录并换一个空的 `-Destination` 重试。
2. 退出游戏和启动器。把 `build` 内每项的 `.mod` 文件和同名文件夹一起复制到系统“文档”下的 `Paradox Interactive\Stellaris\mod`。遇到重名先停下，确认旧版本和备份。保留原模组，并把本地修正排在原模组及其他相同脚本覆盖项之后。若有冲突，请先核对脚本内容。
3. 在启动器的播放集中启用所需项目。建议用存档副本验证。要回退，在启动器中关闭对应的本地修正，再重启游戏。工坊更新后重跑检查，工具不会自动更新或禁用旧修正。

脚本使用本机已有的工坊输入，在本机生成个人使用的覆盖文件。请勿把生成的第三方脚本提交到仓库。上游插件及本仓库新增工具沿用 [MIT](../LICENSE)，各原模组仍由各自作者维护。

## 2　分析过天速度与长耗时结算

用浏览器打开解压后的 [day-timings.html](day-timings.html)，保留同目录的 `game-time.js`。在游戏启动参数中临时加 `-gamestatetimer`，运行一段时间后正常退出，在游戏用户目录的 `logs` 中选择 `gametimer_*.tsv`。测完可以移除启动参数。没有现成记录时，先选 [小型合成示例](example.txt) 并留空日期。

- 只使用 `Day` 行。引擎把上一天计时写在次日，输入开始与结束日期分别对应左开、右闭的记录范围。建议先预热，再留出额外时间让日志写完。缺日、重日或边界不全会提示错误。
- 每次对比都要重读同一存档，保持版本、DLC、模组、画面设置和计时区间一致。最好交替测试顺序。文件只在浏览器本地解析。
- 工具按日耗时之和计算每秒推进天数，百分位使用最近秩。它测量模拟结算，不测显示器帧率或实际输入延迟。

命令行方式可用 Node.js 18 或更高版本，无需安装依赖。

```powershell
node .\game-time.js 2499.12.29 2500.01.02 .\example.txt
node .\test-time.js
```

## 3　给维护者

舰队可见性修正见 [visible_handles.h](../mt/src/visible_handles.h) 和 [S5 测试](../mt/test/test_s5_daily.cpp)。旧逻辑在跨日比较时忽略编号高 8 位，槽位复用可能漏记新舰队。候选改动按完整 32 位编号比较，并在校验模式中统计差异。此分支没有发布新 DLL。原仓库的发行版链接仍指向上游构建。

```powershell
.\Test-WorkshopFixes.ps1 -Scratch (Join-Path $env:TEMP ([guid]::NewGuid().ToString()))
..\.github\Scripts\build_isolated_test.ps1 -Test test_s5_daily
```

第一项在新的临时目录测试缺少输入、文件变动、输出边界等拒绝逻辑。加 `-WorkshopRoot` 可在临时目录测试实际已匹配模组的生成、防覆盖、篡改检测。测试会故意修改一份临时描述文件，请勿安装测试输出。第二项需要 Visual Studio x64 C++ 工具链。
