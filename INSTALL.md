# 《群星》社区多核优化 1227c · 预览版 1

**Windows x64，系统目录 C:\Windows，Steam《群星》4.6.2（9281），先用普通单人存档副本试。** 感谢 tom63001 的 TrueMultiThreadingStellaris v1.2.0。社区版已包含多线程插件和配套设置，安装时只取这个包里的两个文件。不要再叠加原插件或其他预设。

## 第一次装

1. 先开游戏，看主菜单版本号和四位校验码。版本有变化时请等对应版本的验证。先把重要存档另存一份，退出游戏和启动器。此预览没有验证联机、铁人、带 DLC 的组合或非标准 Windows 系统目录。
2. Steam 库里右键《群星》→ **管理 → 浏览本地文件**。找到 `stellaris.exe`。在 Windows 11 的「查看 → 显示」里勾选「文件扩展名」。
3. **先看同一层有没有 `version.dll`。** 如果已有 DLL 来自其他工具，或不知道它的来源，先停下，不要覆盖、改名或混装。如果确定是以前安装的本插件，把旧 `version.dll`、`stellaris_mt.ini` 一起移到游戏目录外的备份文件夹。原有的 `stellaris_mt_files.txt` 也请一并备份移出。
4. 对下载的 ZIP 右键 → **全部解压**。从解压出的文件夹中只复制 `version.dll` 和 `stellaris_mt.ini`，粘贴到能看到 `stellaris.exe` 的位置。不要改游戏程序，不用动 Windows 系统文件。不要复制 `stellaris_mt.ini.example`。

```text
Stellaris
├── stellaris.exe        原游戏
├── version.dll          本包
└── stellaris_mt.ini     本包
```

5. 照常启动，不用在启动器模组列表里勾选。进主菜单后看游戏目录有没有本次启动时间的 `stellaris_mt.log`。用记事本打开，按 Ctrl + F 查找下表内容。

| 要找的字样 | 怎么判断 |
| --- | --- |
| `is_stellaris=1`、`v4.6.2 (9281)` | 已识别本次目标。日志仍显示基础版本 v1.2.0，单看这一行分不出社区版 |
| `CONFIG: loaded 64 keys` | 配套设置已载入。检查同一行有没有其他环境设置覆盖它 |
| `opt_file_index` 和 `opt_ui_refresh` | 找到两项各自的 `OPT MODULE` 行，核对 `installed=1` 和 `hooks_failed=0` |
| `smt=`、`auto=1` | 插件按 CPU 自动选择线程数。不同机器的数字可以不同，不要照抄测试机的 12 |

6. 先开新局，试试快进、暂停、切换视角和存读档。再试常用存档副本。处理器总占用率高低不能直接证明提速。用同一份存档、同样速度和视角测完一个游戏年，再看要等多少秒。

## 想改设置或退回原版

- **快进时画面不够顺**　退出后用记事本打开本包的 INI。在 `MTS_MIDTICK_RENDER_HZ = 15` 这个生效行前加上 `# `，保存并重启。这里调的是快进运算中途的更新频率。不要顺手改 `MTS_RENDER_FAST_HZ`。
- **右侧列表或模组按钮更新不及时**　把 `MTS_OPT_UI_REFRESH_MASK = 3` 改为 `0`，退出后保存再启动。
- **启动时磁盘忙**　先退出，试把 `MTS_OPT_FILE_INDEX_MASK = 7` 改成 `1`，仅保留文件索引。原设置可能在游戏文件夹写入 `stellaris_mt_files.txt`，其中会有本地文件名或路径，请勿公开。第一次启动和后续启动效果可能不同。
- **闪退、插件未识别、出现加载失败或游戏刚更新**　退出游戏，移走自己装的两个文件，及本次生成的文件列表。之前用其他版本的，把旧 DLL、INI 和原有列表一起放回去。先用存档副本检查。不要删除其他工具的 DLL，不要用当前测试覆盖唯一存档。
- 此包没有签名。请从[本仓库的预览发布页](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/releases/tag/community-1227c-preview.1)核对下载及校验值。设置文件改过后哈希会变化。只用于普通单人测试，不保证所有 CPU 和模组组合都能加速。

[社区版源码](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-1227c) · [测速教程与历史数据](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris) · [上游插件](https://github.com/tom63001/TrueMultiThreadingStellaris)
