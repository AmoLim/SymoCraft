# 角色背包、玩家装备与快捷栏

## Why

玩家需要看见自己带了什么、为大件物品腾出连续空间，并在游玩时快速选择常用物品。现有[玩家选材](../../../specs/simulation/spec.md#requirement-deferred-ordinary-world-edits)只在固定方块间切换，[采集计数](../../../specs/npc-entities/spec.md#requirement-single-resource-credit-for-a-completed-harvest)只记录产出。NPC 也需要知道还能装多少，但无需为每名角色计算二维布局。

## What Changes

- 玩家自带基础储物空间和快捷栏。按 `I` 开关背包，查看二维网格、装备栏和快捷栏。支持拖拽移动、交换、拆分、合堆和按物品规则旋转。
- 每堆物品占用一块连续矩形区域。种子、果实、木棍和木板可堆叠，箱子、大型功能方块等单件占位。物品尺寸、堆叠上限、基础容量及装备扩容值均由配置决定。
- 装备只能穿到匹配部位。背包装备扩展储物区，腰带增加可用快捷格。换下装备后若放不下全部物品（含卸下的装备），则提示原因并保留原状。
- 画面底部常驻快捷栏。拖入物品建立引用，不增加储物容量。用滚轮循环或数字键直选已解锁的格子。卸下腰带时停用超出范围的绑定，重新解锁时恢复仍有效的绑定。物品耗尽后对应格显示为空。
- 玩家点击「一键整理」先合并同类堆叠，再按类别和尺寸摆放，可旋转的物品按需转向，优先安放大件，尽量留出连续空位。整理保留装备和快捷绑定，无法完整摆放时保留原布局。
- NPC 按物品种类汇总数量，将数量除以堆叠上限并向上取整得到堆数，再乘以每堆面积计算占格。忽略零散空位的影响，不保存物品坐标、朝向或快捷栏，也不执行整理。

## Capabilities

| 能力 | 本次变化 |
| --- | --- |
| 新增 [inventory](specs/inventory/spec.md) | 角色独立持有、容量查询、整批存取、玩家布局与整理、装备扩容、快捷绑定和 NPC 简化计量。 |
| 修改 [platform](../../../specs/platform/spec.md#requirement-physical-input-snapshot-and-ordered-pointer-events) | 补充背包和数字键、光标位置及拖拽所需的按下与释放事件。 |
| 修改 [application-lifecycle](../../../specs/application-lifecycle/spec.md#requirement-local-frame-policy-and-commit-order) | 分派界面和游玩输入。开包释放光标并屏蔽转向与方块交互，`Esc` 优先关包，关闭或失焦时取消未提交的拖拽。 |
| 修改 [simulation](../../../specs/simulation/spec.md#requirement-existing-character-and-pointer-rules) | 会话装配背包，处理存取、穿脱和选中物品。用于切换快捷栏的滚轮事件不再同时改变视野。 |
| 扩展 [renderer](../../../specs/renderer/spec.md#requirement-frame-submission-and-suspension) | D3D12 与 Vulkan 通过同一份只读输入绘制物品图标、数量、占格、装备位、整理按钮和快捷栏选中状态。 |

## Impact

承接 `5372a3a1` 中 `feat-plantation` 的 PLANT-I01 至 PLANT-I03、PLANT-I05。PLANT-I04 随负重系统暂缓，不计算或显示重量，不按重量拒绝存入。掉落的部分拾取和种植的容量提示均按空间与堆叠判断，相关变更需分别调整原有负重描述。

`add-item-drops` 负责分配拾取份额并切换持有量来源。此前保留[原采集提交](../../../../../game/modules/simulation/src/npc.cpp)，同一份产物不得重复入账。`feat-plantation` 负责播种扣料，`animate-item-pickups` 负责拾取动画。本次保留现有 `Q/E` 建造选材，不新增建造扣料、护甲效果或世界容器。

## Implementation

[模拟会话](../../../../../game/modules/simulation/src/session.cpp)共享只读物品定义，沿用[角色装配与移除](../../../specs/npc-entities/spec.md#requirement-npc-assembly-and-lifetime)流程，按[实体身份](../../../specs/ecs/spec.md#requirement-non-owning-entity-identity)访问各自的 ECS 状态。玩家与 NPC 共用查询和存取接口，分别按实际布局和等效格数计算容量。查询不预留空间。整批存取、整理和换装先在副本上验证，成功后一次提交。按需返回自有快照，避免逐帧复制所有 NPC 库存。[行为树](../../../specs/npc-ai/spec.md#requirement-isolated-behavior-and-controlled-action-binding)不另存一份库存。[应用](../../../../../game/app/src/application.cpp)负责交互与绘制数据，遵守[模块边界](../../../specs/module-boundaries/spec.md#requirement-npc-computation-and-presentation-dependency-isolation)。

- [x] 实现定义校验、初始发放、容量查询和整批存取。覆盖非法配置、重复条目、数量不足、溢出及失败后状态不变。
- [x] 接入玩家和 NPC 的装配、移除及快照。验证单玩家、角色隔离、实体槽位复用、跨会话拒绝、旧快照稳定及两种容量算法与实际存入结果一致。
- [x] 实现多格摆放和一键整理。对照零散空格与连续空间，检查旋转越界、拆分合并、交换失败、数量守恒及整理后绑定有效。
- [x] 接入装备槽和快捷栏。覆盖部位不符、换包缩容失败、腰带卸下与重装、选中格失效、空格及物品耗尽。
- [x] 接通键鼠、背包界面和常驻快捷栏。验证开关、拖拽、整理按钮、滚轮与数字键、失焦恢复和窗口缩放，检查操作不会误触建造、镜头或演示控制。
- [x] 用 MSVC Debug 和独立 CPU-only 构建运行适用测试，回归 `simulation.npc`、`simulation.session`、`simulation.contracts` 及采集提交顺序。分别验证 D3D12、Vulkan 实窗交互，检查受影响的 OpenGL 过渡路径。
