## Why

[普通原木](../../../../assets/configs/blockFormats.yaml)和演示原木（基线 `5d4e8321` 的 `assets/configs/npc_blocks.yaml`）外观相同，玩家回收一格得到一个能再放置的 `oak_log`，NPC 演示却得到两件无法放置的 `wood`。[现行结算](../../../../game/modules/simulation/src/item_drops.cpp)还通过方块有没有 `break_time` 决定是否强制寻找固定主产物。已有的[掉落表](../../specs/item-drops/spec.md)能描述概率，但玩家打叶时还不能据此拿到树枝。[整树预选](../../../../game/modules/world/src/removal.cpp)还把树种数量限定在一至两颗，修改掉落池权重无法改变玩法中的树种产量。

## What Changes

- 普通游戏和 NPC 场景共用方块与物品定义。保留 ID 6 的 `oak_log`，每格产一件同名物品。退出演示方块 `harvest_log`、独立物品 `wood` 和专用方块表，保留物品标签 `#wood`。树枝沿用 `stick`。
- 将默认物品标签 `#wooden_materials` 并入 `#wood`，`#fuel` 直接引用 `#wood`。把原木和两种木板补入 `#blocks`，作物种子和橡树种子统一归入 `#seeds`，保留空的 `#crops` 供后续种植产物使用。
- 按具体方块或 Block Tag 绑定 `mineable` 组件，由硬度和角色效率计算进度。可选的 `preferred_tool` 引用 Item Tag，例如 `"#pickaxes"`。本次只校验和保存该字段，不要求持有工具。玩家持续按住左键，NPC 到达后开工，两者共用计时、目标复核与移除规则。
- [默认方块配置](../../../../assets/configs/content/blocks.yaml)统一按方块标签绑定 `mineable`。圆石加入 `#stone`，沙加入 `#soil`。删除石头专用基础掉落表及绑定，九种实心方块均沿用同名材料掉落，保留橡树叶追加池。
- 成功移除时逐格执行掉落池。每片有效橡树原叶独立以 5% 概率掉一颗 `oak_seed`，直接打叶与自动清叶相同。取消整树预选、保底与两颗上限。树枝另抽一次，直接打叶为 50%，末格树干触发的自动清叶为 5%。同一片叶可同时产种和产枝。
- 每格叶片仍掉一件 `oak_leaves`。单独放置与原位替换的叶片均不产枝、不掉种。保留原叶归属、自动清叶、下落与公共拾取规则。
- 不引入工具物品、等级、耐久、工具倍率、选工具 AI、掉落或拾取动画。不调整背包容量、世界生成及独立性能场景。装备和其他物品功能的组件化不在本次范围内。

## Capabilities

| 现役能力 | 本次增量 |
| --- | --- |
| [world](../../specs/world/spec.md) | 调整计时职责，保留原叶归属和移除原因，移除树种预选。 |
| [simulation](../../specs/simulation/spec.md) | 增加组件装配和共用破坏进度，修改玩家即时编辑规则。 |
| [npc-entities](../../specs/npc-entities/spec.md) | 采集接入相同的硬度、有效时间和实际产物，保留到达条件与争抢裁决。 |
| [inventory](../../specs/inventory/spec.md) | 统一原木物品及木材、燃料、方块和种子标签，保留九种放置映射和开局木板。 |
| [item-drops](../../specs/item-drops/spec.md) | 用逐格独立掉落池替换整树掉种要求，按移除方式选择树枝池。 |
| [application-lifecycle](../../specs/application-lifecycle/spec.md) | 修订玩家即时移除与 NPC 同帧争抢场景，统一演示装配和长按输入。 |

沿用 [tag-registry](../../specs/tag-registry/spec.md) 的分域、空标签和嵌套规则。[npc-ai](../../specs/npc-ai/spec.md) 仍给出指定目标。[renderer](../../specs/renderer/spec.md) 和 [physics-core](../../specs/physics-core/spec.md) 的现有接口保持不变。

## Impact

从本地 `main@5d4e8321` 建立。涉及 World、simulation、应用输入与场景装配、配置、预检及安装清单、说明和测试。旧顶层 `break_time`、旧场景 ID 和已移除物品引用需要迁移。具体默认值与兼容处理见[设计](design.md)。

不依赖其他工作树。保留 `feat-plantation` 要用的树木归属。与该变更集成时须复核林工缺种处理及旧的整树数量和位置断言，补种只按实际拾取量决定。资源记忆集成时须重新核对可采资格和真实产物，不能把标签当成必得物品。与 `animate-item-pickups` 仅共享已结算的拾取事实，与[渲染管线](../feat-pipeline-shaders/proposal.md)在应用装配和资产检查处核对合并，均不带入其实现。
