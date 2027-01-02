## Context

当前 [World](../../../../game/modules/world/src/world.cpp) 用 `break_time` 筛选 NPC 目标，[玩家交互](../../../../game/modules/simulation/src/playercontroller.cpp) 命中后立即提出移除请求。[掉落运行时](../../../../game/modules/simulation/src/item_drops.cpp) 又把同一字段当成需要固定主产物的标志。因此仅将演示用的秒数复制到普通原木会改变产物装配要求，也解决不了玩家和 NPC 计时不同的问题。

目标分工见 [World](specs/world/spec.md)、[玩法会话](specs/simulation/spec.md)、[NPC](specs/npc-entities/spec.md)、[背包](specs/inventory/spec.md)、[掉落](specs/item-drops/spec.md)和[应用](specs/application-lifecycle/spec.md)。以下数值是首版建议，便于调整手感，原木沿用演示中效率 1 时的 2 秒。

## Technical Approach

### 合并后的方块表

选择器对应 `block_components[].target`。带 `#` 的选择器在方块域查找，工具偏好在物品域查找。硬度表示工作量，效率为 1 时数值等于所需的有效秒数。表中空位表示不声明该字段。

| ID | 方块 | 组件选择器 | 硬度 | 工具偏好 Item Tag | 基础掉落 | 可放置 |
| ---: | --- | --- | ---: | --- | --- | --- |
| 1 | 空气 `air_block` | — | — | — | 无 | 否 |
| 2 | 草方块 `grass_block` | `#soil` | 0.5 | `#shovels` | `grass_block` ×1 | 是 |
| 3 | 沙 `sand` | `#soil` | 0.5 | `#shovels` | `sand` ×1 | 是 |
| 4 | 泥土 `dirt` | `#soil` | 0.5 | `#shovels` | `dirt` ×1 | 是 |
| 5 | 石头 `stone` | `#stone` | 3.0 | `#pickaxes` | `stone` ×1 | 是 |
| 6 | 橡木原木 `oak_log` | `#logs` | 2.0 | `#axes` | `oak_log` ×1 | 是 |
| 7 | 橡树叶 `oak_leaves` | `#leaves` | 0.2 | — | `oak_leaves` ×1，原叶另抽树种 5% 和树枝（直接 50%，自动 5%） | 是 |
| 8 | 橡木板 `oak_planks` | `#planks` | 1.5 | `#axes` | `oak_planks` ×1 | 是 |
| 9 | 静水 `water_still` | — | — | — | 无 | 否 |
| 10 | 白桦木板 `birch_planks` | `#planks` | 1.5 | `#axes` | `birch_planks` ×1 | 是 |
| 11 | 圆石 `cobblestone` | `#stone` | 3.0 | `#pickaxes` | `cobblestone` ×1 | 是 |

[默认方块配置](../../../../assets/configs/content/blocks.yaml)按上表的五个标签分别绑定 `mineable`。`#stone` 同时覆盖石头和圆石，`#soil` 覆盖草方块、泥土和沙。移除 `symocraft:stone` 及其绑定，让每格都按自身名称掉落材料，避免圆石也掉石头。`oak_leaves` 仍按具体方块追加原叶掉落表。

保留 [物品](../../../../assets/configs/items.yaml)到方块的九份显式 `block_placer` 映射。背包物品和世界方块各有自己的身份，重名本身不构成重复。

### 默认物品标签

在[物品标签表](../../../../assets/configs/content/items.yaml)中复用物品域的 `#logs` 和 `#planks`。两组都加入 `#wood` 和 `#blocks`。树枝只直接加入 `#wood`，再由 `#fuel` 引用 `#wood`，避免把树枝归入方块。保留 `#blocks` 的原有成员。放置仍由物品的 `block_placer` 决定。

自定义内容中的 `#wooden_materials` 迁移到 `#wood`。`#crops` 保留为空组，供后续种植产物使用。匹配两种种子时使用 `#seeds`，仅需作物种子时使用具体 ID `seed`。不改变装备、库存、掉落池或方块域的标签。

### 按类型装配组件

在 [content/items.yaml](../../../../assets/configs/content/items.yaml) 的 `item_tags` 列表登记空组。标签定义用裸 ID，引用时加 `#` 并在 YAML 中加引号，防止被解析成注释。

```yaml
item_tags:
  - {id: axes, members: []}
  - {id: pickaxes, members: []}
  - {id: shovels, members: []}
```

在 `content/blocks.yaml` 增加如下独立区段。组件选择和掉落表选择互相独立。

```yaml
block_components:
  - target: "#stone"
    components:
      mineable: {hardness: 3.0, preferred_tool: "#pickaxes"}
  - target: "#logs"
    components:
      mineable: {hardness: 2.0, preferred_tool: "#axes"}
  - target: "#leaves"
    components:
      mineable: {hardness: 0.2}
```

[内容装配](../../../../game/modules/simulation/src/content.cpp)先展开两域标签，校验每条记录，再为每个 BlockId 选择完整的组件。按具体方块、标签默认两个层级取首个非空层。同层相同值合并，不同值报告冲突来源。引用 `"#pickaxes"` 时去掉前缀，用 `item_tags.Exists("pickaxes")` 校验，保存带物品域类型的标签 ID。按成员数判断合法性会误拒绝空组。裸值 `pickaxe`、具体物品 ID、列表及仅在方块域存在的标签一律拒绝。

组件表作为 `ContentDefinitions` 的自有只读数据随会话存活，装配失败不替换已发布会话。使用按 BlockId 查询的可选强类型组件。区块里的每格仍只保存原来的方块数据，无须给每个体素创建 ECS 实体，也不建立任意脚本组件系统。会话销毁前停止动作和读取，重开重新装配，不跨会话缓存解析器、标签成员或目标的引用。

### 共用计时和提交

```text
玩家持续按住并命中 ─┐
                    ├→ 校验原目标和组件 → 累计有效时间 → 就绪
NPC 到达工作位置  ──┘                                  │
                   玩家优先，随后按 NPC 稳定键串行提交 ←┘
                     ↓
             复核原目标 → 准备移除和产物 → 条件移除 → 发布
```

1. [应用输入](../../../../game/app/src/application.cpp)用左键最终按住状态启动或维持破坏，保留有序释放事件以识别同帧松开再按。取消把左键短按强制提升为按住的逻辑，右键仍走已有放置路径。开包、失焦、失去输入权或回到出生点时清理玩家动作。手动暂停演示保留 NPC 进度。
2. [会话](../../../../game/modules/simulation/src/session.cpp)持有玩家动作，[NPC](../../../../game/modules/simulation/src/npc.cpp) 在各自动作中持有同一种计时状态。各自负责射线与抵达条件，调用共用的开始、推进、复核逻辑。NPC 可在行走前捕获原目标，抵达后再次校验。开始时计算 `duration = hardness / efficiency`，校验结果后以双精度累计有效秒数。起步帧不追记，之后每次取会话已裁剪的规则时间一次。只读进度为 `min(1, elapsed / duration)`。本次不增加工具查询、倍率或动画。
3. World 的 `CaptureTarget`、目标有效性检查和条件移除只负责身份。移走专用采集入口里的秒数检查，调用方改用通用目标和组件。就绪时将原目标随请求交接，禁止在就绪帧按坐标重新捕获来替代原目标。失效、取消和成功均终结该次进度。保持现有 0.2 秒操作冷却，计时中间帧不消费冷却。
4. 会话所属线程在 `Advance` 之后串行提交，沿用已有的帧归属和一次消费保护。每个动作在自己的提交位置复核并生成移除计划。之后才处理已有落地物品的拾取。渲染和演示读取提交结果，不推进计时或抽样。

### 原叶的树种池和树枝池

沿用 [World 的移除计划](../../../../game/modules/world/src/removal.cpp)和原叶归属。树木登记保留有效树干数、按坐标稳定排序的叶片和各格成员关系。删除 `Tree::seeds`、仅用于预选的 `tree_generation` 及登记时抽样。以原叶身份和移除原因取代 `RemovalCell::seed`。条件提交重算格子是否仍属该树，避免把原位放回的叶当成原叶。保留世界生成种子和地形随机序列。

在现有内容列表追加一张表并绑定 `oak_leaves`。三个池都要求有效原叶身份。树种池省略 `removal`，直接打叶与自动清叶均适用。后两个池按移除原因二选一。每片有效原叶分别执行一次树种抽取和一次树枝抽取。

```yaml
loot_tables:
  - id: symocraft:oak_leaf_extras
    pools:
      - condition: original_tree_leaf
        entries: [{item: oak_seed}, {empty: true, weight: 19}]
      - condition: original_tree_leaf
        removal: direct
        entries: [{item: stick}, {empty: true}]
      - condition: original_tree_leaf
        removal: auto_clear
        entries: [{item: stick}, {empty: true, weight: 19}]
bindings:
  - {target: oak_leaves, mode: append, loot_table: symocraft:oak_leaf_extras}
```

| 叶片来源与移除方式 | 基础材料 | 额外 `oak_seed` ×1 | 额外 `stick` ×1 |
| --- | --- | ---: | ---: |
| 玩家或 NPC 直接打掉原叶 | `oak_leaves` ×1 | 5% | 50% |
| 末格树干触发自动清叶 | `oak_leaves` ×1 | 5% | 5% |
| 单独放置或原位放回后直接拆除 | `oak_leaves` ×1 | 0% | 0% |

两种产物可以同时掉落，使用各自的抽取结果。即使自动清叶时概率恰好相同，也不能复用同一个随机数。直接打下 D 片原叶、自动清理 A 片时，树种期望为 `0.05 × (D + A)`，树枝期望为 `0.50 × D + 0.05 × A`。60 片全自动清理平均约 3 颗树种和 3 根树枝，单次零颗树种的概率为 `0.95^60 ≈ 4.61%`。原木不另行产种，也不按整棵树检查产量。

移除 [掉落运行时](../../../../game/modules/simulation/src/item_drops.cpp) 对 `oak_seed` 的硬编码装配检查和按标记发种的分支。物品引用、权重和空结果都由通用池处理。移除或调整树种池即可改变掉种行为。树木登记、计划读取与条件复核均不抽样。

在 [BlockProducts](../../../../game/modules/simulation/include/symocraft/simulation/content.h) 显式区分无基础声明与已声明空列表。前者在玩法中保留普通材料同名一件的默认值，后者禁用默认值。追加表和已有附加产物均单独处理。沿用具体优先、命名表去重和按表 ID 稳定追加。按计划内的格子顺序、基础池、追加池、附加产物依次准备。每个合格池按总权重均匀取一个从零开始的整数，在累计权重区间内选中唯一条目。命中数量范围时再在闭区间均匀取值。空项和未满足条件的池都不产生占位物品。

### 失败与重试

掉落运行时独占一个按会话世界种子初始化的随机源，与地形生成分离。每次提交在临时副本上抽样，先完成数量与编号溢出检查、内存预留和动作终态准备。世界按原目标重算整个计划，含各格目标、原叶身份及移除原因，验证通过后一次移除。未改变世界时丢弃临时结果和随机副本。成功后以不分配、不抛异常的操作一并发布随机状态、物品堆和终态。已移除后若发布不变量遭破坏，沿用会话失败路径，停止后续动作，保留已知事实。

## Decisions

- 采用外部组件绑定可以复用已有标签展开与跨域校验，代价是要在内容装配时解析覆盖关系。显式的工具组让以后能按物品组匹配，当前只保存偏好，玩家和 NPC 都可徒手操作。
- 将采集资格、原目标身份、掉落声明分开，允许有耗时的方块没有固定主产物。掉落保持既有表结构，增加一个移除条件即可表达两种树枝概率。
- 树种走独立的逐格掉落池，单棵树允许零颗或超过两颗。改变拆叶次序可能改变掉种位置。只有同一初态和相同操作顺序要求复现结果。掉落物沿用现有表现、物理和公共拾取。

## Risks And Compatibility

- 用 `FindBlockId("oak_log")` 安装演示目标。去掉专用方块表、资产预检和打包清单中的依赖，以及物品目录、显示分支与测试中对独立 `wood` 的依赖。ID 1 至 11 保持不变，不给旧 ID 12 分配替身。自定义配置需把旧计时迁入组件，旧产物显式替换。不得全局替换同名标签或历史材料。
- 玩家从点按改成长按会改变操作手感。优先验证短按、连续拆除、开关背包、同格替换和与 NPC 同帧争抢。硬度可在内容数据中调整。物理步数、独立脚本场景和地图摘要不因本次计时调整。
- 原先只用于描述的表会参与结算。迁移示例和夹具时检查重复追加、显式空列表和旧树种断言。集成种植玩法时，林工可能无法从当前这棵树取得补种材料，需核对缺种路径。清整棵树的暂存空间随实际移除格数和产物增加，需要覆盖跨区块故障及无部分发布的测试。
