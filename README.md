# 《群星》社区多核优化 1227c · Windows 预览版 1

**[下载玩家安装包](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/download/community-1227c-preview.1/Stellaris-MT-1227c-preview1-win64.zip) · [安装、确认生效、还原](INSTALL.md) · [实测与对照方法](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris)**

这是基于 [tom63001 的 TrueMultiThreadingStellaris v1.2.0](https://github.com/tom63001/TrueMultiThreadingStellaris/releases/tag/v1.2.0) 的独立社区分支。包里已含插件和配置，解压后只取 `version.dll`、`stellaris_mt.ini`。日志里的基础版本号仍然是 v1.2.0。

## 适合谁？

- 支持范围限定为 Windows x64、系统目录 `C:\Windows` 和《群星》4.6.2（9281）。游戏可以装在其他盘。这个构建沿用上游的系统库路径要求。请在普通单人局的副本上试。未验证旧版、联机、铁人或带 DLC 的组合。
- 自动选择线程数，交给 Windows 选择运行的核心。配置里没有固定到测试机的 CPU 编号。启动文件预读默认用 4 个辅助线程，与模拟线程数分开设置。插件内存分配器默认关闭。
- 减少重复的舰队计算、距离排序、修正值查询、界面刷新和读档查找。保留科研船自动探索和研究。快进时画面更新可能变慢，右侧列表和模组按钮也可能稍迟更新。[可以分别还原](INSTALL.md)。
- 只在 **i5-13490F、32 GB、RTX 3060、Windows 11** 上跑过游戏。调度测试含模拟的 Intel 大小核、有无超线程、AMD 单芯片组和双芯片组、X3D 等布局。这些是代码测试，其他 CPU 的实际收益仍需玩家验证。

## 可以怎样理解成绩？

[千星无模组观战测试](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/main/OBSERVER.zh-CN.md)里，开发机原有 1227c 用时 38.95 秒，无插件原版 47.26 秒。两次各计 1,080 天，过天速度平均高 21.3%。**这组成绩来自先前的本机构建，不能当作本次预览包在其他电脑上的保证。**

本次发布包来自独立构建，配套设置保留同样的 64 个键值。实际下载包的 DLL 与 INI 已在 58 个模组的后期隔离副本中跑到第 15 个月标记，正常退出。此次没有同档无插件对照。日志中存在模组和脚本报错，不代表所有存档兼容。没有完成前台交互全覆盖、所有运行时校验和多机测试，因此以预览版提供。

## 开发与复核

此分支只包含该 Windows 构建需要的源码、配置和测试。默认分支保留历史源码和玩家导航，开发时请使用当前分支。未包含游戏、个人存档、测试机的预读清单或原始日志。采用 [MIT 许可证](LICENSE)，保留[第三方许可](THIRD_PARTY_NOTICES.md)。

使用 Visual Studio 2022 的 x64 Native Tools Command Prompt，安装 MSVC v143、Windows SDK 和桌面 C++ 工具。源码和新建输出目录使用简单的英文路径。下列命令从仓库根目录运行，盘符和路径请按实际情况调整。若没有游戏文件，部分依赖本机游戏的检查会跳过。

```bat
set "STELLARIS_V462_EXE=D:\SteamLibrary\steamapps\common\Stellaris\stellaris.exe"
powershell -NoProfile -File mt\tools\lab_build.ps1 -OutDir D:\build\community1227c -Jobs 6
```

- 查看输出的 `verify_summary.json` 和各套日志。完整运行应有 54 组测试，另检查日志里的跳过项。编译只输出到指定的新目录。玩家设置在 [mt/dist/community-1227c.ini](mt/dist/community-1227c.ini)，使用时改名为 `stellaris_mt.ini`。通用示例是上游开发模板。
- [可选的安装检查](tools/Test-1227c.ps1)只读本地环境、文件名和哈希。在 PowerShell 中执行 `./tools/Test-1227c.ps1 -GameDir 'D:\Games\Stellaris'` 可在安装前检查版本与文件冲突。加上 `-Installed` 会核对本次发布的 DLL，改过的 INI 会提示。自行编译的 DLL 可能有不同哈希。
- 构建记录见 [验证说明](VERIFICATION.md)。需要排查问题时，请附上游戏版本、CPU 型号、复现步骤和匿名化错误摘录。不要上传整份预读清单、私人路径或存档。
