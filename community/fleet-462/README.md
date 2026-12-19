# 舰队自动任务检查器 / Fleet automation check

[下载离线工具包 / Download ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/fleet-462/Stellaris-Fleet-462.zip) · [SHA-256](SHA256SUMS.txt)

解压后双击 **Survey-Check.html**，选择一份已经写完的本地 `.sav` 存档。只需浏览器，界面为简体中文。页面只在本地读取选择的文件，不写回存档，不需要安装插件，也不联网。

- 按玩家舰队归属筛选，列出处于静止状态且仍有自动建站命令的工程船队、开启自动调查的科研船队。优先提示同一星系内已识别任务相同的多支静止工程船队。星系名称使用存档里的名称或内部标识。
- 静止只代表存档时的移动状态。正在施工、等待通行、处理项目的船也可能静止。路径日期来自存档的移动记录，无法推算闲置时长。相同设置不保证这些船在做同一件事。
- 到游戏里确认任务。若确有多支工程船空等，可先另存，再试着只保留一支自动建造。取消自动命令会改变后续行为，可能延后施工或特殊项目。需要时重新启用，或读回原档。使用同一存档、视角和游戏速度，分别比较过天时间与画面长停顿。
- 本工具不修改游戏规则，不测 CPU 或耗时，不自动选择要停的船。不能仅凭检测数量推算性能收益。

## 实测范围

Windows x64，i5-13490F / 32 GB / RTX 3060。按《群星》4.6.2（9281）单人文本存档格式验证。一个使用 58 个模组的后期存档及三份仅调整当前自动命令的副本，分别识别出 4、4、0、1 支静止自动建站工程船队和 8、0、8、8 支静止自动调查科研船队。副本验证另在隔离环境中操作，网页不包含修改存档的功能。性能实验使用 v1.2.0 衍生诊断组件、关闭 DLC 的隔离环境。工具本身无需该组件。

适用常规单卷 ZIP 存档，单个文件不超过 128 MiB，解压后的 gamestate 不超过 192 MiB。要求 UTF-8 文本、兼容的键名及缩进、支持本地 Deflate 解压的浏览器。联机档、加密或二进制格式不支持。其他版本或特殊格式可能漏报。不要向仓库提交自己的存档或未脱敏的结果。

## English

Extract the ZIP, open **Survey-Check.html** in a modern browser and select a completed single-player save. The UI is in Simplified Chinese. The page runs locally, has no network dependency and never changes your files. No plugin is required.

The table shows system name and number, fleet type, fleet ID, recorded path date and recognized tasks. It flags stationary player construction fleets with automatic station orders and stationary science fleets set to survey. A callout groups construction fleets in the same system with matching recognized tasks. A stationary fleet may be working or waiting. The path date does not measure idle time. Inspect each fleet in game. If appropriate, save a copy before trying fewer automated construction fleets. Changes may delay construction, exploration or special projects. The tool cannot predict a speedup.

Tested on Windows x64, i5-13490F, 32 GB, RTX 3060, Stellaris 4.6.2 (9281). One late-game save with 58 mods and three controlled variants yielded 4/4/0/1 construction and 8/0/8/8 survey matches. Separate timing runs used an instrumented v1.2.0 build without DLC. No performance results from other machines are implied. Only standard single-volume ZIP files with compatible indented UTF-8 game data are supported. Maximum file size is 128 MiB and maximum uncompressed game data is 192 MiB. No multiplayer or encrypted saves. Please keep personal saves and reports private.

## 开发 / Development

Node.js 26.13.1 and PowerShell 7 were used to build and test the package. The tests use synthetic data only.

```powershell
node.exe .\test-scanner.cjs
.\Build-Bundle.ps1
```

The build script regenerates the single-file page, runs the tests, checks each ZIP entry and writes SHA-256 digests. For browser testing, run `node.exe .\test-scanner.cjs --browser-fixture` after building. Open the generated fixture locally and check that the page renders two matching construction fleets and treats the sample star name as plain text.
