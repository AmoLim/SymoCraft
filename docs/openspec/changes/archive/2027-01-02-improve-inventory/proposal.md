# 用快捷栏选材建造，改进背包操作与提示

## Why

玩家选中快捷栏里的木板，右键放下的却可能是上一次用 `Q/E` 选的石头，背包里的木板一块也没少。[现行选材规则](../2026-12-30-add-character-inventory/specs/simulation/spec.md#requirement-hotbar-selection-independent-of-construction-and-harvest)明确分开了这两种选择。现在要让玩家看着快捷栏就知道将放什么、还能放几块。

橡木板和白桦木板都属于 `planks`，玩家选中其中一种，就要放出对应的方块、消耗对应的库存。内容作者需要在物品上明确指定这个目标，调整标签或掉落时也能保持放置行为稳定。

整理背包时，玩家还需要直接交换和清空快捷格，了解物品用途与堆叠限制，并在松开鼠标前看到多格物品交换后的准确位置。

## What Changes

- 普通游玩取消 `Q/E` 选材。按数字键或滚轮选择快捷格，关包后右键使用当前绑定的可放置物品。每实际放成一个方块只扣一件。空格、不可放置物品、无库存或放置失败均不扣料。
- 在物品定义中引入可选的物品组件（Item Component）。本次只支持 `block_placer`，用 `components.block_placer.block` 指定一个具体的世界方块。未声明该组件的物品仍可绑定，不能用于建造。
- 快捷栏按物品 ID 绑定、计数和扣料。不同 ID 即使共享标签也不会在整理时合堆，耗尽一种不会改用另一种。物品名、标签和拆除掉落均不赋予放置能力。
- 开局发放 7 块橡木板，第三格绑定 `oak_planks`。放置、拆除掉落和拾取使用同一物品。从物品表和标签中移除通用 `plank`，不保留别名。
- 开包后在快捷栏内左键拖动交换绑定，拖到空格即移动绑定，右键单击解绑。选中框留在原格，背包内的物品保持原位。
- 多格交换预览显示双方最终占位。悬停查看名称、数量、堆叠上限和可放置性等属性，常态保持简洁。背包和快捷栏能区分橡木板、白桦木板等材料。
- 其他用途留待后续讨论。本次不增加食用、播种、合成、箱炉功能或丢弃，不改自动拾取、掉落分配与拾取动画。

## Capabilities

| 现有能力 | 本次增量 |
| --- | --- |
| [inventory](../../../specs/inventory/spec.md#requirement-hotbar-bindings-by-item-type) | [新增 `block_placer` 和初始物品要求，修改快捷绑定规则](specs/inventory/spec.md)，明确同标签物品按 ID 分别结算。 |
| [simulation](../../../specs/simulation/spec.md#requirement-deferred-ordinary-world-edits) | [取代独立选材，规定放置和扣料的成功、失败及顺序](specs/simulation/spec.md)。 |
| [application-lifecycle](../../../specs/application-lifecycle/spec.md#requirement-inventory-gestures-and-committed-feedback) | [区分开包手势和关包建造](specs/application-lifecycle/spec.md)，保留演示专用按键与场景隔离。 |
| [renderer](../../../specs/renderer/spec.md#requirement-player-inventory-and-hotbar-presentation) | [增加悬停信息，统一预览与实际落点](specs/renderer/spec.md)。 |

## Impact

本工作树从[角色背包](../2026-12-30-add-character-inventory/proposal.md)所在的 `6a56d028` 创建，经[物品掉落](../2026-12-30-add-item-drops/proposal.md)基线 `a01f0137` 和 `6b502ed5`，现已对齐 `origin/main` 的 `1a2e195b`。[标签与掉落表](../2027-01-02-define-item-block-tags-and-loot/proposal.md)已同步并归档。本变更沿用现行的[独立物品定义](../../../specs/inventory/spec.md#requirement-independent-actor-inventories)、[按面积和物品 ID 整理](../../../specs/inventory/spec.md#requirement-manual-grid-operations-and-one-click-organization)及[物品与方块标签分域](../../../specs/tag-registry/spec.md#requirement-typed-tag-membership)规则。

[items.yaml](../../../../../assets/configs/items.yaml) 管物品属性和组件，[inventory.yaml](../../../../../assets/configs/inventory.yaml) 管容量、初始库存和快捷栏，[content/items.yaml](../../../../../assets/configs/content/items.yaml) 管物品标签。放置组件只决定放出什么方块。拆除沿用[现有掉落规则](../../../specs/item-drops/spec.md#requirement-gameplay-block-drops)，保留[玩家编辑、NPC 采集和拾取顺序](../../../specs/simulation/spec.md#requirement-gameplay-drop-and-pickup-ordering)。

沿用 [World 编辑结果](../../../specs/world/spec.md#requirement-atomic-edit-result-and-revision-invalidation)、[有序输入](../../../specs/platform/spec.md#requirement-ordered-inventory-input-and-cursor-coordinates)和[模块边界](../../../specs/module-boundaries/spec.md)。本次变更涉及游戏物品配置、模拟、应用界面、测试和 [README 操作说明](../../../../../README.md)。拾取动画与 NPC 作业由 `animate-item-pickups` 和 `feat-plantation` 分别维护，本次建造可独立交付。
