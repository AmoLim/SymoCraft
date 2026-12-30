# 方块掉落与公共拾取

## Why

玩家敲掉方块和 NPC 采集同一种材料时，产物应遵循同一套规则。[现行采集](../../../specs/npc-entities/spec.md#requirement-single-resource-credit-for-a-completed-harvest)把产物直接记给成功采集的 NPC，无法表达满包、拾取者另有其人或地面仍有余量。按用户确定的拆分，本变更承接原 `feat-plantation` 的通用掉落与拾取，单独游玩、定点采集和其他职业均可使用。

## What Changes

- 玩法移除成功才发布一次地面产物。方块的主产物沿用配置，树种按每树一次抽取，由对应原叶掉落。补齐普通材料、可采资源、附加产物和树种所需的物品定义与对应关系。
- 物品落地后，附近无遮挡的玩家和人类 NPC 按距离由近到远拾取，同距按稳定顺序裁决。每人按当前容量取走能装下的最大份额，余量依次留给后面的角色，没人能再装下时留在地面。
- 两个现代后端显示地面物品。采集演示也装配真实背包，分别显示谁采集成功、谁实际取得物品，保留演示专用控制。
- 沿用[背包规格](../../../specs/inventory/spec.md)的空间与堆叠规则。PLANT-I04 负重已暂缓，拾取不检查重量。作物成熟、产量和留种配方（PLANT-D09）归 `feat-plantation`。拾取动画归 `animate-item-pickups`。不改岗位、寻路、朝向、玩家建造、时间或光照规则。

## Capabilities

| 能力 | 本次变化 |
| --- | --- |
| [item-drops](specs/item-drops/spec.md) | 新增玩法产物、按树掉种、下落和多人拾取规则。 |
| [world](../../../specs/world/spec.md) | 在原目标身份和受控编辑上增加树木成员归属及末格清叶。 |
| [npc-entities](../../../specs/npc-entities/spec.md) | 修改采集结果与失败边界，成功移除与发布掉落一起完成，实际持有量来自背包。 |
| [simulation](../../../specs/simulation/spec.md) | 保留玩家优先和采集顺序，明确掉落、拾取和外部背包操作的提交边界。 |
| [application-lifecycle](../../../specs/application-lifecycle/spec.md) | 调整帧提交与演示装配，按实际入包刷新反馈，保留输入隔离、关闭、暂停、重开和诊断场景策略。 |
| [renderer](../../../specs/renderer/spec.md) | 新增从只读输入显示地面实例的要求。 |

## Impact

[角色背包](../2026-12-30-add-character-inventory/proposal.md#impact)已提供独立库存、装配校验、容量查询和整批存取（PLANT-I01、PLANT-I02、PLANT-I03、PLANT-I05）。本变更复用[会话背包接口](../../../specs/simulation/spec.md#requirement-session-owned-inventory-operations)和[自有快照](../../../specs/inventory/spec.md#requirement-independent-actor-inventories)，按玩家二维布局或 NPC 等效格数分配拾取份额，不修改 `inventory` 契约。采集成功只发布掉落，取消旧计数器的直接入账。

复用 [ECS 身份](../../../specs/ecs/spec.md)、[会话时间](../../../specs/simulation/spec.md#requirement-explicit-simulation-storage-and-timing)、[物理边界](../../../specs/physics-core/spec.md)和[模块依赖](../../../specs/module-boundaries/spec.md)。[定点行为树](../../../specs/npc-ai/spec.md)仍在动作结束后进入 Idle。

本变更替代原规划中 PLANT-D01 至 D07、W05、S06、R01 的通用部分，保留 NPC-MVP 场景编号。延续[开发观测](../../../specs/development-profiling/spec.md)的场景隔离策略，固定天空与水面仍由 `feat-pipeline-shaders` 负责。村庄工作树的 NAV1-W03、NAV1-W04、ORI-A01、ORI-C01 仍有直接入账的表述。接入那些场景时须区分移除数、地面余量与实际携带量，保留原有导航、开工条件和验收身份。
