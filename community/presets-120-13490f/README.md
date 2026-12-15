# 《群星》快进配置包 · Stellaris fast-forward presets

**Windows x64 · Stellaris 4.6.2 (9281) · TrueMultiThreadingStellaris v1.2.0**

[下载全部六套 / All six ZIP](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-all.zip) · [上游插件 / Upstream v1.2.0](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0) · [SHA-256](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/presets-120-13490f/SHA256SUMS.txt) · [逐轮数据 / Runs](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/presets-120-13490f/runs.csv) · [English](#english)

## 先选一套

**i5-13490F 上想兼顾快进和长帧可试 I。** 过完 180 天比最快的 F 多花 1.16 秒，超过 100 毫秒的画面提交间隔平均少 14 次。重视画面连贯性可试 H。想保留自动调度、关闭内存分配器可用 G。

> **启动兼容性更新**　表格外的后续测试中，I 曾在读档完成前出现访问冲突，同一配置随后的复测通过。原因未确定。有过启动闪退或装有其他内存优化工具时，建议先试 **G**。G 和 I 仅分配器开关不同。

| 单独下载 / ZIP | 用途 / Goal | 线程 / Threads | Hz | 分配器 / Allocator | 180 天 / s ↓ | 过天速度 / Speed ↑ | >150 ms / 180 d ↓ |
|:---|:---|:---:|---:|:---:|---:|---:|---:|
| [**I**](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-I-balanced.zip) | 均衡推荐 · Balanced | Auto | 40 | 开 / On | 28.24 | +15.9% | 5.5 |
| [**H**](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-H-smooth-16t.zip) | 少长帧 · Fewer long frames | 16 | 40 | 关 / Off | 30.72 | +6.5% | 3.5 |
| [**F**](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-F-fast.zip) | 最快推进 · Fastest simulation | Auto | 30 | 开 / On | 27.08 | +20.9% | 6.5 |
| [**D**](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-D-fast-16t.zip) | 关分配器快进 · Fast, allocator off | 16 | 30 | 关 / Off | 27.96 | +17.0% | 5.0 |
| [**G**](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-G-smooth-auto.zip) | 自动调度关分配器 · Auto, allocator off | Auto | 40 | 关 / Off | 31.47 | +4.0% | 5.5 |
| [**E**](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/presets-120-13490f/downloads/TMTS-1.2.0-E-auto-30.zip) | 自动调度对照 · Auto reference | Auto | 30 | 关 / Off | 30.22 | +8.3% | 6.0 |

**对照组单列** · Controls

| 配置 / Control | 线程 | 静置上限 | 分配器 | 轮数 | 180 天 / s | 过天速度 | >150 ms / 180 d |
|:---|:---:|---:|:---:|---:|---:|---:|---:|
| A · v1.1.0 本机原配置 / previous preset | 16 | 30 Hz | 关 | 2 | 32.72 | 基准 | 44.5 |
| B · v1.2.0 发行包默认 / upstream defaults | Auto | 不限 | 开 | 1 | 40.68 | −19.6% | 3 |
| C · v1.2.0 默认配置仅关闭分配器 / defaults with allocator off | Auto | 不限 | 关 | 1 | 40.74 | −19.7% | 6 |

- 速度均相对 A 组，基准已经安装旧版优化插件。计算方式为 A 的平均耗时除以该组平均耗时再减 1。I 比 A 少用约 13.7% 时间，过天速度高约 15.9%。
- Auto 会按处理器拓扑选择线程，本机日志显示 12 线程。D 和 H 指定 16 线程并关闭插件的核心分配策略。使用其他 CPU 建议优先试 Auto，同一存档对比。Hz 仅限制静置银河地图的极速渲染，实际帧率会变化。
- **本包只含配置、说明、测试数据和许可。** 需要单独安装上游 v1.2.0 插件。原插件的功能由上游 DLL 提供，本分支的实验性代码没有打包。

## 安装和恢复

1. 关闭游戏。通过 Steam 浏览本地文件，找到 `stellaris.exe`。先把已有的插件 DLL 和 INI 备份到游戏目录外。如果已有 `version.dll` 来自其他工具或来源不明，请先核对兼容性，避免覆盖。
2. 按[上游 v1.2.0 安装说明](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0)安装 Windows x64 版。已安装相同版本的玩家直接使用下一步。
3. 解压下载的 ZIP，打开选中的方案目录，只把一份 `stellaris_mt.ini` 放到 `stellaris.exe` 和上游 `version.dll` 旁边。直接从仓库取单个 `config/I.ini` 等源文件时，需要先重命名为 `stellaris_mt.ini`。
4. 重启后可在新生成的 `stellaris_mt.log` 核对 `fast_hz`、`smt` 和 `allocator`。已有的 `MTS_*` 环境变量会覆盖 INI。若出现异常，退出游戏并恢复备份。同版换配置只需恢复 INI，跨版本回退应一起恢复插件 DLL 和 INI。

## 如何读数据

测试机为 Intel Core i5-13490F（6 大核 + 4 小核，16 线程）、RTX 3060、32 GB 内存、Windows 11 专业版 x64。DX11，1280 × 720，离线无 DLC，58 项模组。用同一后期存档，每轮预热 60 天后，以普通置底窗口在静置银河地图极速推进 180 天。所有方案沿用同一批脚本修正。

表格只用普通渲染模式下完成的 16 轮，D 至 I 各两轮。另有一次旧版读档后崩溃，未计入用时。旧版两轮为 30.74 秒和 34.70 秒，I 为 27.63 秒和 28.84 秒。样本少且顺序未完全随机化，差距较小的方案需要本机复测。分配器开启时的短测通过无法保证长期稳定性。

长帧列是每 180 天内，DXGI 主交换链相邻成功画面提交间隔超过 150 毫秒的平均次数。它能反映画面节奏，无法直接衡量前台鼠标延迟、会战或拖动镜头时的流畅度。没有测试其他处理器或完整 DLC 环境。配置中的通用版本注释来自上游模板，本次仅验证了上方所列版本。

## English

One follow-up run with **I** crashed before the save finished loading. An immediate repeat succeeded. These runs are separate from the original data above and the cause remains unknown. Try **G** first if you have seen crashes or use other memory tools. It differs from **I** only in the allocator setting.

**I** balances speed and long frames on the tested Core i5-13490F. Try **F** for maximum simulation throughput or **H** for fewer long intervals on this CPU. On other processors try an Auto profile first. **G** keeps automatic scheduling and disables the allocator. Auto chose 12 threads here. D and H request 16 threads with affinity steering off. The Hz setting caps rendering on a stationary galaxy map at Fastest speed.

1. Close the game. Back up your plugin DLL and INI outside the game directory. If a different tool owns `version.dll`, check compatibility before proceeding.
2. Install the [Windows x64 upstream v1.2.0 plugin](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0) separately. Extract one profile and place its `stellaris_mt.ini` next to `stellaris.exe` and the upstream `version.dll`. Rename a standalone source INI to `stellaris_mt.ini` if downloading directly from `config/`.
3. Restart and check `fast_hz`, `smt` and `allocator` in the fresh log. Environment variables take priority. To undo a preset, restore the old INI with the game closed. Restore the matching DLL as well if reverting a plugin upgrade.

The table compares mean simulation throughput against A, a tuned v1.1.0 installation. B and C each ran once with no stationary cap. All other rows average two successful runs. One failed v1.1.0 load was excluded. Each run used the same late-game save, 58 mods, no DLC, 60 warm-up days and 180 timed days, in a background DX11 window at 1280 × 720 on Windows 11 Pro x64, i5-13490F, RTX 3060 and 32 GB RAM. The last column counts gaps above 150 ms between successful DXGI presents per run. Foreground interaction, large battles, other CPUs and long-term stability remain untested.

## 源码与许可 / Source and license

[配置源文件 / INIs](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/presets-120-13490f/config) · [打包脚本 / Build script](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/presets-120-13490f/Build-Packages.ps1) · [MIT](LICENSE)

基于 tom63001 的 v1.2.0 Windows 配置模板。每份 INI 均与对应两轮实测的文件逐字节相同。开发者可在此目录运行 `pwsh -NoProfile -File ./Build-Packages.ps1` 重新打包。普通玩家无需运行脚本。

Derived from tom63001's v1.2.0 Windows template under the MIT license. Each INI matches both measured runs byte for byte. To rebuild from the repository, run `pwsh -NoProfile -File ./Build-Packages.ps1` here. No scripts are needed to play.
