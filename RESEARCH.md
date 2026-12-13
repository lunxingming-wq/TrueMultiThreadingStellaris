# 《群星》4.6.2 性能研究源码

**For developers.** Experimental C++ changes for Stellaris 4.6.2 (9281) on Windows x64. No release binary is provided. The added sampling, adaptive batching and owner-index options are off by default. The full fleet identifier fix is active when S5E2 runs. No automatic CPU pinning or per-country parallel simulation is included. For standalone tools, use the [community branch](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community).

本分支以 tom63001 的 v1.1.0 为基础，沿用原项目 MIT 许可证和第三方声明。设备为 Windows 11 Pro x64、Intel Core i5-13490F（6 大核、4 小核、16 线程）、RTX 3060、32 GB。只有该硬件与 4.6.2（9281）参与本地试验。实验不改变机器的全局调度策略。

## 研究内容

| 方向 | 实现与范围 | 观测结果 |
|---|---|---|
| [星系通行权限计算](README.pass4.zh-CN.md) | S5E3 在同一快照里按所有者索引，逐观察国复用查询结果。可开启双算核对。 | 校验未发现通行表差异。四轮交叉测试，启用后平均多用 2.10 秒。 |
| [任务分批与舰队句柄](mt/tools/frame-budget-462.zh-CN.md) | S5C2 按队列压力改变领取批量。S5E2 对比完整的舰队标识。 | 独占大核并开启自适应分批的组合在筛选中平均速度低 7.76%，无法从组合结果单独推断分批效果。 |
| [模拟阶段与逻辑处理器采样](mt/tools/sape-462.zh-CN.md) | 记录模拟阶段与逻辑处理器采样点，可选窗口置底。外部测试控制器不在本仓库内。 | 将模拟线程固定在一个大核并屏蔽同核另一线程，完整模块复测的平均速度变化约 −0.02%，P99 帧间隔未改善。 |

各行来自不同实验。测试读取同一后期场景的临时兼容副本，未加载完整 DLC，试验顺序和计时区间各异。各项数据不可相加，也不能与[后续八轮配置对照](community/BENCHMARKS.md)相乘。请按自己机器的实际拓扑复核。

## 开发验证

在仓库根目录运行隔离测试，需要 MSVC x64 工具链。

```powershell
.\.github\Scripts\build_isolated_test.ps1 -Test test_s5_daily
.\.github\Scripts\build_isolated_test.ps1 -Test test_hook
```

研究版的两组离线测试均通过，S5 共 4,919 项。校验开关会引入额外计算，应当把功能校验和性能计时分开。日志必须有实际比较次数，采样数据若出现丢失则不应用作对照。仓库没有游戏文件、玩家存档、个人运行日志或现成的实验 DLL。未验证全量模拟状态、联机同步或 3.14 版本。发布二进制前仍需执行[上游实机发布检查](.github/Guidelines/PreRelease_Verification_Gate.md)。
