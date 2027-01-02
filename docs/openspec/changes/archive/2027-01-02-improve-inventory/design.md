## Context

[现行规格](../2026-12-30-add-character-inventory/specs/simulation/spec.md#requirement-hotbar-selection-independent-of-construction-and-harvest)保留独立的 `Q/E` 选材。原有[网格交换](../../../../../game/modules/simulation/src/inventory.cpp)把落点对齐到目标堆左上格，[界面](../../../../../game/app/src/inventory_overlay.cpp)却按拖动锚点画框。本变更已在工作树中尝试用快捷格选材、统一提交和预览。

主线已将[物品定义](../../../specs/inventory/spec.md#requirement-independent-actor-inventories)与初始库存、标签成员分开维护。原型[加载器](../../../../../game/modules/simulation/src/inventory.cpp)读取的 `places` 字段在主线物品表中没有声明。迁移时由物品组件指定放置目标，同时更新开局绑定和 `wood` 标签中的木板引用。

## Technical Approach

### 物品组件与选材

[items.yaml](../../../../../assets/configs/items.yaml) 中的每个物品定义可带一个 `components` 映射。组件属于物品类型，随物品定义共享。以下节选中，橡木板能放出指定方块，木棍保留原有背包属性。

```yaml
items:
  - id: oak_planks
    width: 1
    height: 1
    limit: 32
    rotate: false
    components:
      block_placer:
        block: oak_planks
  - {id: stick, width: 2, height: 1, limit: 16, rotate: true}
```

[物品定义](../../../../../game/modules/simulation/include/symocraft/simulation/inventory.h)用可选的强类型 `block_placer` 保存目标名称，替换原型的顶层 `places`。不把组件复制到物品堆、快捷格或角色 ECS，也不引入动态注册、脚本分发或其他用途组件。[建造物品规格](specs/inventory/spec.md#requirement-placeable-inventory-items)给出范围和失败条件。

1. 应用沿用分开的配置入口。[inventory.yaml](../../../../../assets/configs/inventory.yaml) 只提供容量、初始库存和快捷绑定。simulation 读取物品表时检查组件结构和字段，区分省略组件与声明了无效值。`block` 只接受非空的具体方块名，不展开 `#` 标签。拒绝旧 `places` 和 `category`。
2. [会话装配](../../../../../game/modules/simulation/src/session.cpp)在创建角色前串行校验物品、内容引用及每个放置组件。用本局 World 的 `FindBlockId` 和方块属性核对目标及冲突。无论是否启用掉落，含组件的物品表都要校验。失败时报告物品 ID、字段和出错值，丢弃候选。没有物品表的独立性能场景沿用原入口。
3. 会话持有只读的解析结果。选材、提交复核、诊断与悬停共用该组件的目标名称和本局 `BlockId`。重新装配时重新解析，不缓存其他世界的数字 ID。未声明组件时没有放置目标。UI 不自行按物品名或标签查方块。

### 物品身份与标签

从物品表和 [Item Tag 配置](../../../../../assets/configs/content/items.yaml) 的 `wood` 成员中同步移除 `plank`，避免悬空引用。保留 `oak_planks` 和 `birch_planks` 的 `planks` 成员关系及经 `wooden_materials` 继承的 `fuel`。整理沿用[面积降序、同面积按 ID 升序](../../../specs/inventory/spec.md#requirement-manual-grid-operations-and-one-click-organization)。只合并相同物品 ID，标签和组件都不参与排序。

快捷格保存输入物品 ID，组件给出输出方块。两者可以不同。拆除继续使用[当前掉落规则](../../../specs/item-drops/spec.md#requirement-gameplay-block-drops)，不从放置组件生成反向映射，也不从掉落、同名 Block Tag 或 `blocks` 物品标签推断建造资格。

普通游玩先按顺序处理快捷栏输入，再将本帧的放置、破坏意图交给模拟。模拟从玩家当前选中格解析材料，移除普通玩法的固定表索引、选材重复计时和控制台选材逻辑，保留独立的编辑冷却。平台仍采样 `Q/E` 供演示使用。脚本、布景和演示不借用普通玩家建造路径。

### 方块与库存同时生效

沿用 `add-item-drops` 的 `requires_commit` 和 `CommitFrame`。所有普通放置都经过同一个玩家提交入口，包括没有 NPC、没有活动掉落或关闭掉落的会话。应用只交付帧身份，不能把返回的编辑副本再提交给 World。详见[放置结算](specs/simulation/spec.md#requirement-single-material-debit-on-changed-placement)。

1. Advance 只生成候选。会话保留本帧自有的玩家身份、背包版本、选中格、物品 ID 和目标编辑。暂停丢弃未提交候选。提交入口先验证会话、世界和帧序号，拒绝错误交付时不吞掉有效候选。
2. 玩家提交时复核绑定物品及其组件目标、可取数量、目标可替换性与碰撞限制。在背包副本上按绑定的物品 ID 准备取出一件，处理堆释放、版本和绑定。准备失败就放弃本次放置。写世界前完成所有可能失败的分配和组件查找。
3. 串行调用一次 World 编辑。仅 `EditStatus::Changed` 触发已准备状态的无抛出交换。[`Accepted()`](../../../../../game/modules/world/include/symocraft/world/world.h) 包含 `Unchanged`，不能作为扣料判据。两次写入之间不得分配、回调、重入、执行 ECS 结构操作或向其他消费者交付结果。组件借用只在此同步范围内有效。
4. 玩家结果对后续 NPC 提交和旧掉落拾取可见。普通拒绝不阻断其他有效动作。不可恢复故障将会话置为 Failed，停止后续推进与绘制，保留首因、阶段及可确认的提交范围。禁止重放、补发材料或回填世界。最终界面按提交后的背包版本刷新。

### 手势、预览与悬停

[输入路由](../../../../../game/app/src/inventory_ui.cpp)在按下时记录来源区域、格号、按钮和版本。快捷格交换与解绑使用独立的背包编辑请求，校验已解锁范围，只修改绑定。逐次按放后刷新快照，下一事件读取上次提交结果。[取消规则](specs/application-lifecycle/spec.md)覆盖关包、失焦及会话替换，防止解绑右键穿透到建造。

预览和提交共用模拟的候选计算。预览返回自有的操作类型、错误及相关堆的最终矩形和朝向，释放时以相同规则复核。移动和拆分保留抓取偏移，合堆标出目标堆，交换标出双方落点。界面仅将这些格子转换为像素。布局变化时清除旧命中并重算，过期请求保持拒绝，不能用新版本重试旧手势。

悬停从当前快照与物品定义合成[提示内容](specs/renderer/spec.md#requirement-inventory-item-details-on-hover)。名称和图标由应用按物品 ID 提供，沿用现有界面字形和双现代后端共用的只读绘制输入。提示以格子为基准，靠近边缘时换侧或换行，不参与命中。命中、布局、背包版本或手势变化时更新，渲染器不借用 ECS。

## Decisions

- 选中状态跟随格号。交换后立刻使用换入物品，解绑当前格后为空手。快捷格始终引用物品 ID，避免绑定跟着拆分或整理失效。
- 沿用独立物品表中 `oak_planks` 的 1×1、上限 32、不可旋转配置。移除通用木板后，用 2×1 木棍继续覆盖旋转场景。旧规格中的示例尺寸仍可由独立测试配置表达。
- 先准备库存候选，再按 World 结果发布。为每次合格放置复制一次玩家背包，换取失败时无需跨系统回滚。仅移动视角或绘制不做扣料准备。

## Risks And Compatibility

- [标签](../../../specs/tag-registry/spec.md)与[掉落描述](../../../specs/item-drops/spec.md#requirement-inline-and-named-block-loot-descriptions)已同步至主线规格。配置迁移须同时核对普通玩法和 NPC 演示的内容装配。无 NPC 时也要提交普通放置，并在同帧拾取前发布扣料。自动拾取仍可能使拖动版本失效，本次保留已有保护。
- [现行显示规格](../2026-12-30-add-character-inventory/specs/renderer/spec.md#requirement-player-inventory-and-hotbar-presentation)要求隐藏名称和尺寸。本次只在悬停时展示。D3D12 和 Vulkan 共用面板。过渡 OpenGL 不扩建面板，普通游玩的快捷选择和扣料须与面板绘制解耦，不能回退到免费放置。
- [现有 CPU 对照](../../../specs/simulation/spec.md#requirement-same-production-cpu-comparison)中的选材事实改为选中格、绑定物品及解析出的方块，保留原有时序和浮点阈值。历史结果与已归档场景原文保持不变。
