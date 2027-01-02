# 用标签和掉落表描述物品与方块

## Why

一块橡木原木可以同时是原木、木质材料和燃料。[物品表](../../../../../assets/configs/inventory.yaml)只能给它一个 `category`，而[一键整理](../../../specs/inventory/spec.md#requirement-manual-grid-operations-and-one-click-organization)还依赖这个类别。增加一种用途不应迫使作者改写原木定义或整理逻辑。

[方块采集配置](../../../../../assets/configs/npc_blocks.yaml)把采集时间和一种固定产物绑在一起。树叶掉种又依赖[整棵树预选原叶](../../../specs/item-drops/spec.md#requirement-per-tree-leaf-seed-yield)。内容作者需要能直接写「固定两份木材」，也能用可复用的表描述「每片原叶独立有机会产种」。

## What Changes

- **Item Definition** 保留物品身份和背包属性，移除 `category`，把仍有用的分组迁到标签。整理只消除分类依赖，最优布局算法另做。
- **Block Definition** 直接声明可选的采集耗时。废除 `harvest` 配置，产物改用简单内联声明或命名掉落表。
- **Tag Registry** 分别注册物品与方块标签，支持跨文件追加、同类嵌套和双向成员查询。新增标签无需改动原物品或方块。新增成员无需改写已有标签文件。
- **Loot Table** 可关联具体方块或方块标签。具体规则优先，额外内容显式追加。按单格描述独立的 Loot Pool、池内相对权重、空结果、数量范围和原叶条件。

本次只交付内容定义、校验、标签读取和迁移所需的适配。不要求掉落查询 API，不新增随机抽取、条件执行或破坏事件处理。保留自动清叶和现有掉落、拾取流程。合成、高级物品查询、LLM 规划和村民行为树以后可使用这些定义，本次不接入。

## Capabilities

| 能力 | 变更与依据 |
| --- | --- |
| [inventory](specs/inventory/spec.md) | 修改[角色共用的物品定义](../../../specs/inventory/spec.md#requirement-independent-actor-inventories)与现有整理要求，移除单分类。 |
| [world](specs/world/spec.md) | 修改[采集属性](../../../specs/world/spec.md#requirement-harvest-properties-in-checked-block-definitions)，保留方块身份、目标有效性和[树木归属](../../../specs/world/spec.md#requirement-tree-membership-after-generation-and-edits)。 |
| [tag-registry](specs/tag-registry/spec.md) | 新增分类型的标签注册、展开和读取。 |
| [item-drops](specs/item-drops/spec.md) | 增加掉落描述约定，保留[当前玩法产物](../../../specs/item-drops/spec.md#requirement-gameplay-block-drops)、整树掉种与公共拾取的运行规则。 |

## Impact

起点为本地记录的 `origin/main` 提交 `a01f0137`，已合入 [add-item-drops](../2026-12-30-add-item-drops/proposal.md)。本地 `main` 提交 `6a56d028` 缺少该依赖。其工作区中将采集规则移到 `oak_log` 的未提交调整未带入，本提案按起点的 `harvest_log` 说明迁移，集成时以届时的有效内容为准。

旧资产的 `category` 与 `harvest` 写法需要一起迁移。会涉及配置、资源部署、World、simulation、应用装配和相应测试，沿用[模块依赖](../../../specs/module-boundaries/spec.md#requirement-acyclic-authorized-dependencies)。单格权重与 PLANT-D03 的整冠保底不相容，二者不能叠加发放。新表仅表达前者，运行时切换留给后续掉落变更。[设计](design.md)说明现有固定产物的衔接。

其他工作树不作为前置依赖。`improve-inventory` 调整了 `plank` 和放置映射，合入时须同步核对物品引用。`feat-plantation` 仍以旧主产物和整树掉种为前提，作物产量、留种及复种由其维护。`animate-item-pickups` 读取实际入包结果，导航和朝向变更调整开工条件。本次均保留这些职责，不更改[采集进度](../../../specs/npc-entities/spec.md#requirement-timed-harvest-action)和[提交顺序](../../../specs/simulation/spec.md#requirement-gameplay-drop-and-pickup-ordering)。
