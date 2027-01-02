## MODIFIED Requirements

### Requirement: Harvest properties in checked block definitions

World SHALL 在 Block Definition 上直接接受可选的基础采集秒数 `break_time`，值必须有限且为正。未声明耗时的方块仍可加载，但不能作为 NPC 耗时采集目标。空气不得配置采集耗时。物品 ID 和产量由掉落声明表达。方块定义 MUST 拒绝旧的 `harvest` 配置，不得从产物、名称或标签推断可采集性。

#### Scenario: NPC-MVP-A13 Checked harvest definitions

- **WHEN** 分别装载声明 2 秒耗时的方块、未声明耗时的方块、非法耗时、给空气配置耗时或含旧 `harvest` 的定义
- **THEN** 第一种提供 2 秒基础耗时，第二种没有耗时采集资格。其余输入指出方块和无效字段，拒绝发布候选定义。

#### Scenario: 采集计时与产物独立

- **WHEN** 将同一方块的内联固定产物改为等价的掉落表引用，另给没有耗时的石头声明掉落
- **THEN** 前者仍按原基础秒数和 NPC 效率计时，采集目标身份及失效规则不变。石头仍可由玩家破坏，不会因此成为 NPC 采集目标。
