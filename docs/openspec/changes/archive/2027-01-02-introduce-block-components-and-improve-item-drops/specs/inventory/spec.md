## MODIFIED Requirements

### Requirement: Default construction materials and starting inventory

普通游戏 SHALL 为草方块、沙、泥土、石头、橡木原木、橡树叶、橡木板、白桦木板和圆石这九种物品分别声明对应的放置组件。其余物品不提供放置能力。

普通游戏 SHALL 用 7 块橡木板（`oak_planks`）替换原有 7 块通用木板，快捷栏前三格依次绑定 `seed`、`fruit`、`oak_planks`。物品表和标签成员均不再包含 `plank`，也不保留兼容别名。橡木板的放置、普通拆除掉落和回收入包须保持同一物品身份。

普通游戏与 NPC 场景 SHALL 共用 17 种默认物品。原木只对应可放置的 `oak_log`，移除独立 `wood` 及其成员引用，不设别名。树枝使用已有的 `stick`。

默认物品标签 SHALL 注册 `#axes`、`#pickaxes`、`#shovels` 三个空集合，供方块组件引用。它们不产生物品、库存或快捷栏绑定。

#### Scenario: 初始木板和回收

- **WHEN** 新开普通游戏，选择第 3 格放置 1 块橡木板，再将其拆除，由该玩家拾取全部产物，期间没有其他收支
- **THEN** 第 3 格显示的橡木板数量依次为 7、6、6 和 7。拆除只生成一份橡木板掉落，实际拾取时才入包。全过程没有通用木板。

#### Scenario: 原木和空工具标签

- **WHEN** 加载两种场景的默认内容，按 ID 查找物品 `wood`，按标签查询木材和三组工具，再查看原木及树枝的放置目标
- **THEN** 两份定义一致。找不到旧物品，木材标签包含原木、两种木板和树枝，三组工具标签都已注册且无成员。原木可以放回 `oak_log`，树枝无法放置。

## ADDED Requirements

### Requirement: Default item tag groups

默认 Item Tag `#wood` SHALL 由 `#logs`、`#planks` 和 `stick` 组成，`#fuel` 直接引用 `#wood`。默认内容不再注册 `#wooden_materials`。物品标签 `#blocks` SHALL 在原有成员基础上纳入 `#logs` 和 `#planks`。作物种子 `seed` 与树种 `oak_seed` SHALL 仅归入 `#seeds`，保持独立物品身份。默认内容 SHALL 保留已注册的空标签 `#crops`，供后续种植产物使用。

#### Scenario: 默认物品标签的展开和反查

- **WHEN** 加载默认物品标签，查询木材、燃料和方块成员，再反查树枝及两种种子的标签
- **THEN** `#wood` 与 `#fuel` 均只含 `oak_log`、`oak_planks`、`birch_planks` 和 `stick`。前三种同时属于 `#blocks`，树枝不属于该组。箱子和熔炉继续属于 `#blocks` 且不可放置。
- **AND** 反查两种种子各自只返回 `#seeds`。`#crops` 已注册且没有成员，`#wooden_materials` 未注册。
