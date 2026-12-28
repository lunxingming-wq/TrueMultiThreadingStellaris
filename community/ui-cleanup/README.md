# 批量界面清理优化 · Bulk UI cleanup

[下载 C++17 源码和测试](https://raw.githubusercontent.com/lunxingming-wq/TrueMultiThreadingStellaris/community-tools-462/community/ui-cleanup/Stellaris-UI-Cleanup-Source.zip) · [校验值](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/blob/community-tools-462/community/ui-cleanup/SHA256SUMS.txt) · [玩家用的卡顿对照工具](https://github.com/lunxingming-wq/TrueMultiThreadingStellaris/tree/community-tools-462/community/stall-check)

**开发者组件，默认关闭。** 源码包提供单头文件、可执行的测试源码和精简测量数据。需要在拥有登记表的程序中接入，复制到游戏目录不会生效。没有游戏二进制、插件 DLL、存档或专用加载代码。

## 适用场景

有些界面会逐个释放上千个对象，每次从双向链表表头开始查找。若多数目标靠近表尾，重复扫描会拖长主线程停顿。本组件让原删除函数先看到已核对的目标，删除顺序、析构和释放仍由宿主控制。它减少单线程重复查找，不要求特定核数、绑核、模组、日期或存档。无需并发写入链表。

一批创建一个 `Cleanup`，在独占登记表的线程上使用。仅当登记数在 1,024 到 131,072 之间、待处理数至少 128 且小于登记数时尝试。阈值属于保守的启发值，未在所有电脑上调优。

- 若按表头顺序删除，完全跳过索引。第一次遇到非表头目标且还有足够任务时才建表，验证链表、数量、对象唯一性和标记。内存分配失败会回到原删除路径。
- 用初始位置排除不可能到达的目标。仅沿当前表尾反向核对，单次最多检查剩余数量的三分之一，且上限 1,024 个。缓存中的节点地址只用来比较。若确认命中，在调用原删除函数之前将该节点移至表头。
- 目标过远、缺失或已移除时交给宿主。建表后连续 32 次未能加速会停止本批优化。发现忙碌、重入、外部增删或链表异常时停用本批快速路径。防护不能修复无效内存或回滚已经发生的副作用。
- 建索引的预期时间和额外空间都是 O(n)。最坏情况下仍会回到原有线性查找。对已支持按节点直接删除的容器，请优先使用容器本身的接口。

## 接入契约

```cpp
#include "cleanup.hpp"

// registry and the queue are owned by the caller.
stellaris_lab::Cleanup pass(registry, queue.size(), true);
for (auto key : queue) {
    pass.release(key, [&](auto owner) { registry.erase(owner); });
}
```

宿主提供的 `registry` 包含 `first`、`last`、整数 `count`、布尔或整数 `busy`。节点包含 `prev`、`next`、唯一非零键 `owner`（指针或整数）及 `marked`。字段次序可不同。见 `test.cpp` 的完整独立示例。

**必须保证独占访问和有效指针。** 本批只允许按请求删除，禁止并发读写、节点替换、复用地址和更换 owner。宿主回调必须从表头查找第一个匹配项、立即摘链、更新计数，再通知观察者或释放内存。找不到时不改表。若回调可能在摘链前取消、抛出异常或观察原位置，请保持关闭。属于宿主的异常会继续向外传播，不会重试。每批结束都销毁 pass，不跨帧保留指针。对已有宿主先在隔离环境检查顺序和结果一致性。

## 独立测试

在解压后的目录内运行，任选对应的编译器。无需游戏、网络或额外依赖。

```sh
c++ -std=c++17 -O2 -Wall -Wextra -pedantic test.cpp -o check
./check
```

```bat
cl /nologo /std:c++17 /EHsc /W4 /WX /O2 test.cpp
test.exe
```

本轮使用 Windows x64、MSVC 19.44。覆盖整数键和指针键、从头和从尾清理、混合与随机顺序、重复请求、忙碌、重入、异常、断链、环、过期索引、批次上限和查找预算。46,134 次请求逐次将所有剩余对象和链表连接与线性参考实现对照，另有独立边界检查。测试打印的节点访问次数是合成例子，不能换算成游戏帧率。

## 本机实测边界

测试平台为 Windows x64、Intel Core i5-13490F、32 GB、RTX 3060，《群星》4.6.2（9281）DX11，单人后期固定存档、58 个模组、无 DLC，1280×720、40 Hz 快进上限。科研船和工程船自动化保持开启。相同头文件通过本地实验宿主接入。宿主本身依赖特定游戏版本，未包含在公开包中。没有在 Core Ultra 9 285HX、AMD、不同游戏版本、联机或其他存档上实机验证。

额外校验轮的登记表有 16,480 项，1,174 次清理有 1,173 次走快速路径，逐次检查剩余顺序和连接，差异为零。该轮校验额外重复了线性遍历，不参与性能比较。

### 同一实验构建的开关对照

四轮按关、开、开、关的顺序，每轮从同一存档推进至第 30 个标记，剔除含暂停的首月后计时 28 个月。对照只改变本项开关，两边都保留计时。每轮只有一批目标清理，登记总数 16,480 至 16,481。详见 [精简数据](measurements.csv)，空格表示未采集或不适用。

| 顺序 | 清理 1,174 项 | 整次界面更新 | 目标附近最长提交间隔 | 28 个月用时 | 超过 150 / 200 ms 的次数 |
|---|---:|---:|---:|---:|---:|
| 1 关 | 182.85 ms | 217.28 ms | 285.00 ms | 83.08 s | 1 / 1 |
| 2 开 | 4.23 ms | 35.74 ms | 119.62 ms | 97.73 s | 1 / 0 |
| 3 开 | 3.74 ms | 34.76 ms | 81.38 ms | 84.11 s | 1 / 0 |
| 4 关 | 177.54 ms | 211.29 ms | 280.03 ms | 87.58 s | 1 / 1 |

目标窗口包含与月界前 750 ms 至后 50 ms 相交的提交间隔。清理平均从 180.19 ms 降到 3.99 ms。两组开关对照中，整段用时一次增加 14.64 s，另一次减少 3.47 s。开启组平均用时多约 6.5%。首 12 个月尚未遇到目标清理，耗时就已有差异，画面提交量和后台负载也不同。样本不足以判断整体加速或减速。只建议针对批量清理时的停顿做复核，保持默认关闭。

## English

Two runs per condition, OFF/ON/ON/OFF on the same private build, reduced mean cleanup time from 180.19 to 3.99 ms. Only one qualifying batch occurred per run. Mean elapsed time over 28 months was 6.5% higher with the option on. The two pairs disagree on overall speed, with different background load and presentation counts. This is a localized result, with no comparison to unmodified Stellaris.

This is an opt-in, header-only C++17 component for host applications that repeatedly remove items from a doubly linked registry by scanning from its head. It does not include a game loader or installer. No CPU model or in-game date is used. The exported header was exercised in a private 4.6.2 (9281) host on a Core i5-13490F with 32 GB RAM and an RTX 3060. No other hardware or game version was tested.

Use one pass per batch under exclusive access. All pointers must be valid, keys unique, nonzero and stable. No concurrent observation, address reuse, insertions, external changes or reentry are allowed. The callback must immediately unlink the first match and update the list before any observer, cancellation or possible exception. A miss must leave the list unchanged. Promotion is not reversible if this contract is violated. The helper stops on detectable drift, invalid links, allocation failure or sustained poor locality. It always calls the host once per request. See `test.cpp` for a complete example. Local cleanup timings cannot predict whole-game speedups. MIT licensed.
