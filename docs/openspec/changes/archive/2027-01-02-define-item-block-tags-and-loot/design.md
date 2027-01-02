## Context

[物品加载与整理](../../../../../game/modules/simulation/src/inventory.cpp)读取 `category`，面积相同才用它和 ID 排序。[方块加载](../../../../../game/modules/world/src/block.cpp)把耗时、资源和数量合成 `HarvestRule`。[World](../../../../../game/modules/world/src/world.cpp)靠这项配置判断能否获取和移除采集目标，[NPC](../../../../../game/modules/simulation/src/npc.cpp)只用其中的秒数计算时长。

[DropRuntime](../../../../../game/modules/simulation/src/item_drops.cpp)在会话装配时为普通材料建立同名物品映射，为可采资源读取固定主产物，再加入 `DropSettings::extras`。树种走另一条路径，[World 在登记树木时预选原叶](../../../../../game/modules/world/src/removal.cpp)。若仅删除旧字段，采集演示的 `harvest_log` 会被误当成物品名，背包里实际只有 `wood`。

## Technical Approach

### 内容来源与所有权

- [应用](../../../../../game/app/src/application.cpp)按本次场景选择配置。保留 `blockFormats.yaml` 以及仅在 NPC 场景加入的 `npc_blocks.yaml`。把物品清单拆到 `configs/items.yaml`，让 `inventory.yaml` 只管容量、初始库存与快捷格。物品仍归 simulation 的 [ItemDefinition](../../../../../game/modules/simulation/include/symocraft/simulation/inventory.h) 管理。
- 在 `configs/content/` 下按文件追加标签、命名表和关联规则。应用读取该目录的 YAML 片段，把来源和中立文档交给 simulation。目录随游戏复制和安装，补齐[资产清单](../../../../../cmake/RequiredAssets.cmake)及[预检](../../../../../game/app/src/renderer_setup.cpp)。运行只看部署目录，新增片段无需改 C++ 或手改既有标签文件。场景专属方块的直接声明跟随其定义，共用片段不得引用仅在另一场景加载的成员。
- World 继续持有 [Block Definition](../../../../../game/modules/world/include/symocraft/world/block_definition.h)，校验原有数值 ID、必需名称 1–11、纹理和[采集耗时](specs/world/spec.md)。内联条目或命名表引用以自有的轻量声明按方块分开存放，避免每次查碰撞属性都复制整张表。World 不读取背包，不依赖 simulation。
- simulation 已能访问 World 和物品定义，负责跨表校验和[标签注册](specs/tag-registry/spec.md)。复用应用的文档加载与 World 的私有 YAML 解析，公开头不暴露解析器。CPU 调用方可直接提供定义与文档，无需窗口或磁盘扫描。保持[现有依赖方向](../../../../../cmake/ModuleBoundaries.cmake)。

### 配置示例

以下片段说明格式。物品与方块仍使用原 ID，标签和表使用区分大小写的非空 ID，可带命名空间。`#` 仅标记同域标签引用，在 YAML 中要加引号。拒绝空白标识、空引用以及缺失命名空间或名称的冒号写法。

```yaml
# configs/items.yaml 节选
items:
  - {id: oak_log, width: 1, height: 1, limit: 32, rotate: false}
  - {id: wood, width: 1, height: 1, limit: 32, rotate: false}
```

```yaml
# npc_blocks.yaml 中的固定产物迁移
harvest_log:
  id: 12
  side: 12
  top: 20
  bottom: 20
  isSolid: true
  isTransparent: false
  break_time: 2.0
  drops: [{item: wood, count: 2}]
```

```yaml
# configs/content/wood.yaml
item_tags:
  - {id: logs, members: [oak_log]}
  - {id: wooden_materials, members: ["#logs", stick]}
block_tags:
  - {id: logs, members: [oak_log]}
  - {id: leaves, members: [oak_leaves]}
```

```yaml
# 另一片段。权重是测试示例，不指定正式树种产率。
item_tags:
  - {id: wooden_materials, members: [oak_planks, birch_planks]}
loot_tables:
  - id: symocraft:oak_foliage
    pools:
      - entries: [{item: oak_leaves}]
      - condition: original_tree_leaf
        entries:
          - {item: oak_seed, weight: 1}
          - {empty: true, weight: 19}
  - id: symocraft:twigs
    pools:
      - entries:
          - {item: stick, count: {min: 1, max: 2}, weight: 1}
          - {empty: true, weight: 9}
bindings:
  - {target: "#leaves", loot_table: symocraft:oak_foliage}
  - {target: "#logs", loot_table: symocraft:twigs, mode: append}
```

也可以直接在 `oak_leaves` 的方块定义中写 `loot_table: symocraft:oak_foliage`。这种写法覆盖标签默认值。简单的 `drops: [{item: stone}]` 无需单独建表。内联每项对应一个独立池，默认只有自身。如需简单的可选产物，可写 `{item: stick, weight: 1, empty_weight: 9}` 表示该池另有权重为 9 的空结果。完整的互斥组和条件用命名表表达。

### 解析顺序和失败处理

在[会话工厂](../../../../../game/modules/simulation/src/session.cpp)创建角色前串行完成装配。配置只在装配时读取，运行期间不热更新。先收齐声明，再解析引用，最后发布。

1. 校验当前物品和方块清单。声明列表使用序列保留重复项，按 ID 检查唯一性，避免 YAML 映射覆盖重名记录。只允许标签追加同名成员列表。
2. 每个标签域分别建立引用图。用访问状态和路径检测环，缓存已展开的集合。对成员去重并按 ID 稳定排序，同时生成反向索引。跨域同名只在当前域查找，未命中不回退到另一域。
3. 校验全部表及内联声明，保留[相对权重和数量范围](specs/item-drops/spec.md#requirement-independent-loot-pools-with-relative-weights)。数量上下界、权重及池总权重按正整数校验，转为 `uint64_t` 前检查表示范围，加总前检查溢出。空结果不带数量。池条件只接受 `original_tree_leaf` 或省略，不执行判断或解释脚本。
4. 把 `target` 解析为方块名或展开后的方块标签。具体方块直接写的规则和指向该方块的基础绑定处于同一优先级，冲突拒绝。没有具体规则时，命中同一默认表的多个标签仅采用一次，不同默认表产生歧义。最后合入显式追加的表，按表 ID 固定顺序，同一方块对同一表仅追加一次。没有基础时可单独追加。明确的空列表只屏蔽默认值。保留声明内的池顺序和条目，不跨池合并权重。
5. 解析失败包含来源文件、所属定义和字段或引用链。丢弃候选，仍可继续使用另一已装配会话。会话独占解析后的只读数据，标签读取返回自有结果。重开按本局定义重建，不跨世界缓存数值 ID、YAML 节点或 ECS 地址。遵循现有串行访问边界，无全局可变注册表和后台写入。

## Decisions

- 把旧 `wood`、`gear`、`blocks` 等分组迁为普通 Item Tag，允许继续扩展。去掉[整理](specs/inventory/spec.md#requirement-manual-grid-operations-and-one-click-organization)比较中的类别项，保留面积和 ID 两个已有键。等面积物品的相对位置可能改变。避免选择任一标签充当主分类。
- `break_time` 使用秒。既有目标捕获、条件移除与 NPC 动作只替换字段读取，保留有效性、效率、开工时点和目标版本。玩家即时编辑不增加等待时间。
- 表内保存整数比例，空结果有自己的权重。独立产物分池，互斥候选同池。验证时直接比较声明及份额，不以随机试验估算概率。只建立描述和装配所需数据，不设计对外的掉落查询或执行服务。

## Risks And Compatibility

**固定主产物迁移。** 移除旧配置时，在现有 `DropRuntime` 构造阶段为已迁移的可采资源保留一种窄适配。把唯一无条件、固定正数量且必得的基础产物交给原有主产物槽，例如 `harvest_log` 对应 `wood × 2`。内联和命名表使用同一校验。普通材料沿用同名映射，空气和水仍跳过。已有 `extras` 保持原职责，不能再把同一附加项从新表发一次。内容装配允许一般加权表。需要向旧玩法提供固定主产物时，无法唯一对应的定义须明确报告该消费限制，不能取第一项、取期望值或悄悄改成同名物品。关闭玩法掉落的独立场景和世界摘要不强制装配此适配。

**树叶规则的生效时点。** 新定义用原叶条件表达[单格资格](specs/item-drops/spec.md#requirement-per-block-leaf-eligibility-and-description-boundary)。不会把 `cell.seed` 当成原叶身份，它只标识旧算法选中的少数叶片。本次保留 PLANT-W05 的自动清叶和 PLANT-D03/D04 的现行结算。玩家放置或替换的叶片继续没有树种机会。日后切换掉落机制时需一起替换整冠预选、对应验收预期和种植对保底的依赖，避免两条路径同时生效。

**并行内容修改。** 在实际接入基线上核对[提案中的重叠项](proposal.md#impact)。若原木已改成 `oak_log × 1` 或通用木板已移除，以合入后的物品与方块身份重做等价迁移。标签不推断建造资格，采集耗时不替代作物生长时长。
