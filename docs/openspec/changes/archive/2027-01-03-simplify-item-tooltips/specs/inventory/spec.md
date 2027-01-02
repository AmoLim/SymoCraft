## MODIFIED Requirements

### Requirement: Placeable inventory items

物品定义 SHALL 支持可选的 `components`，本次仅支持 `block_placer`。`components.block_placer.block` 必须指定一个具体的世界方块名。放置目标只取自该声明，允许物品 ID 与方块名不同。未声明该组件的物品仍能绑定，不能建造。物品与方块同名、属于某个 Item Tag 或 Block Tag、出现在掉落中均不能代替声明。

系统 MUST 在发布会话前拒绝无效的组件结构、未知组件、旧的顶层 `places`、缺失或非法的方块名、标签引用、未知方块、空气、水及其他非实心目标。装备物品不能声明放置组件，两个物品不能指向同一方块。诊断须指出物品 ID、出错的字段和原因。

#### Scenario: 区分物品和方块

- **WHEN** 分别选择橡木板、白桦木板、木棍、种子和带有 `blocks` 物品标签的箱子。另在测试配置中仅移除石头的 `block_placer`，保留同名方块、标签和拆除掉落
- **THEN** 两种木板分别放出自己的方块。木棍、种子、箱子和测试中的石头均可绑定，尝试放置时不生成方块、不消耗物品。

#### Scenario: 物品 ID 与目标方块名不同

- **WHEN** 测试配置仅由无标签物品 `stone_kit` 声明 `components.block_placer.block` 为 `stone`，普通石头物品保留且没有该组件。玩家绑定并选中 `stone_kit`，合法放置一次，随后拆除
- **THEN** 悬停只显示物品名 `STONE KIT`。实际放置目标仍为 `stone`。放置只消耗 1 件 `stone_kit`，石头库存不变。拆除按原规则掉落 `stone`，不根据放置组件返还 `stone_kit`。

#### Scenario: 无效组件不能退回默认选材

- **WHEN** 分别加载旧顶层 `places`、未知组件、非映射的 `components` 或 `block_placer`，以及 `block` 缺失、为空、类型不符、为 `#planks`、不存在、为空气或水的定义。另以装备声明放置或两个物品指向同一方块作对照
- **THEN** 每份错误配置均被拒绝，能定位到出错的物品和字段。映射冲突时能识别双方和目标。未发布部分会话，已有会话的建造目标和库存保持不变。
