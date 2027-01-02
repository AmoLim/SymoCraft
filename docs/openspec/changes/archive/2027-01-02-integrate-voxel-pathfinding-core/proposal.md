## Why

主线的[定点采集](../../../specs/npc-entities/spec.md#requirement-terrain-only-movement-to-a-work-position)保证人类 NPC 在平坦直达的地形上走到工作点。后续自主移动、采集和村庄模拟都需要先回答同一个问题。在允许使用的地形内，从一个脚底格到哪些候选站位有路，走哪条路代价最低？

`npc-voxel-pathfinding` 的 `55f2d68c` 已有可独立运行的串行实现，也包含不同于主线的采集结算、会话与场景逻辑。以 `origin/main` 的 `1a2e195b` 为基线，只提取规划能力，现有游戏入口、定点行为和产物归属保持不变。

## What Changes

- 提供显式调用的有限体素视图、站位与通行判断。按现有人形碰撞盒检查平移、上跳一格和下落一格，区分单向通行与要求往返的请求。
- 提供可分次推进的单目标和多目标 A*，返回完整路径、终点和最低代价，区分等待、输入错误、未知地形、无路和超限。
- 允许合适的请求共享区域图与两层地标距离表，支持局部移除、按预算建表、位宽扩展和构建失败回退。通过无窗口测试核对最短路、真实物理约束与缓存失效。
- 不接入 NPC 路径跟随、身体或视线控制、感知记忆、村庄知识、行为树、采集选点、生产或种植。不引入会话调度、并行实验、建筑家具、观察回放、迷宫、林地或河湾村。背包、掉落、拾取动画、渲染管线、资产和无关文档均不改动。

## Capabilities

| 路径 | 变化及依据 |
| --- | --- |
| [npc-navigation](specs/npc-navigation/spec.md) | 主线新增。复用来源变更同名增量的路径与 NAV1-G01 至 G05 规划语义，提取 G06 的快照部分。实际到达、在途控制及人物状态留给使用方。 |
| [simulation](../../../specs/simulation/spec.md)、[physics-core](../../../specs/physics-core/spec.md)、[world](../../../specs/world/spec.md)、[module-boundaries](../../../specs/module-boundaries/spec.md) | 沿用现行契约。新增调用入口归 simulation，读取 World 公开值并在实现中使用物理参数。固定步、碰撞求解、编辑与模块依赖不变。 |
| [npc-entities](../../../specs/npc-entities/spec.md)、[npc-ai](../../../specs/npc-ai/spec.md)、[application-lifecycle](../../../specs/application-lifecycle/spec.md) | 无修改。路径就绪不触发移动、采集、重试、场景切换或新的帧内工作。 |

## Impact

后续代码限于 `game/modules/simulation` 的导航文件、`test/unit/simulation` 的独立测试与这两处的构建登记。无需新增模块、第三方依赖或其他未合入分支。保留主线[背包](../../../specs/inventory/spec.md)、[掉落](../../../specs/item-drops/spec.md)、[标签](../../../specs/tag-registry/spec.md)和方块定义。现有[管线变更](../../feat-pipeline-shaders/proposal.md)不涉及本次接口。

原寻路增量同时规定跟随，`unify-npc-orientation` 在同一路径上扩展转弯，`feat-plantation` 依赖实际到达。后续引入这些功能时应先对照已落地的规划条款，拆除重复的新增声明，保留各自的执行与业务要求。来源、接口适配及冲突见[设计](design.md)。本提案不授权实施、同步或归档。
