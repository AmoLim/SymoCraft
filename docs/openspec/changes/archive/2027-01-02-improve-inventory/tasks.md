## Implementation

### 1. 对齐物品定义和玩家库存

- [x] 1.1 在物品定义、配置读取和会话装配中用 [`components.block_placer.block`](design.md#物品组件与选材) 替换顶层 `places`，按本局 World 解析目标。验证省略组件、无标签物品、不同名目标、非法结构、未知组件、旧字段、标签引用、空气、水、非实心方块、未知目标、装备与冲突映射。检查诊断和装配失败隔离。[建造物品](specs/inventory/spec.md#requirement-placeable-inventory-items)
- [x] 1.2 在模拟的背包编辑中实现交换、移至空格和指定格解绑。用 [库存测试](../../../../../test/unit/simulation/inventory_tests.cpp) 对照重复绑定、空来源、原格、腰带停用格、过期版本与跨会话操作，验证选中格、布局、装备和数量保持不变。[快捷绑定](specs/inventory/spec.md#requirement-hotbar-bindings-by-item-type)
- [x] 1.3 在 [items.yaml](../../../../../assets/configs/items.yaml) 为九种建材声明组件，同步清理物品表及 [`wood` 标签](../../../../../assets/configs/content/items.yaml) 中的 `plank`。更新[内容测试](../../../../../test/unit/simulation/content_tests.cpp)和库存测试，核对 [inventory.yaml](../../../../../assets/configs/inventory.yaml) 的 7 块橡木板和第 3 格绑定。验证 `planks` 与 `fuel` 成员、同标签物品独立合堆和计数，追加或重排标签不改变整理顺序与快捷绑定。

### 2. 用选中物品建造

- [x] 2.1 让射线请求和 CPU 对照从当前快捷格取得组件解析的方块，迁移角色、交互、会话与 World 测试输入。复核普通游玩已取消 `Q/E` 选材和固定材料表。覆盖数字键与滚轮同帧交错、空格、非建材、左右键同时按下、距离、越界、碰撞和 0.2 秒冷却，保留原 CPU 对照精度。[选材与交互](specs/simulation/spec.md)
- [x] 2.2 提交时复核绑定的物品 ID 与组件目标。对照有无 NPC 和掉落开关，复验[扣料准备与发布](design.md#方块与库存同时生效)。验证 `Changed` 恰扣一件输入物品，`Rejected`、`Unchanged`、准备失败、版本耗尽、暂停取消、过期及重复交付不扣料。检查故障阶段、会话状态及后续提交是否停止。
- [x] 2.3 以正式 World 和玩家背包验证连续放置、跨堆取用、释放占格、耗尽时只清除该 ID 的全部绑定。对照[同标签木板和不同名映射](specs/inventory/spec.md)，验证橡木板耗尽不扣白桦木板，测试物品 `stone_kit` 放出石头，拆除仍按石头规则掉落。覆盖开局橡木板放置、拆除、落地和拾取的数量变化，以及同帧玩家优先、NPC 采集与旧掉落拾取，确认没有额外产物或重复扣料。[放置结算](specs/simulation/spec.md#requirement-single-material-debit-on-changed-placement)

### 3. 统一背包操作与显示

- [x] 3.1 在 [InventoryUi](../../../../../game/app/src/inventory_ui.cpp) 按来源和按钮区分快捷格交换、解绑、网格拆分与关包建造。用有序事件验证同轮操作、拖出、跨格松开、按住关包、失焦恢复、拾取导致旧请求过期和会话替换。[应用手势](specs/application-lifecycle/spec.md)
- [x] 3.2 共用模拟的候选落点和朝向，让预览和提交逐格一致。验证抓取偏移、木棍旋转、合堆、2×2 目标右下格、单边放不下、取消和窗口缩放。[拖动预览](specs/renderer/spec.md#requirement-accurate-inventory-drag-previews)
- [x] 3.3 悬停提示复用会话解析的组件目标，核对物品图标与名称。对照不同名映射和无组件物品，确认提示与实际建造一致。验证本堆与总数、上限、尺寸、旋转、可放置性、边缘布局与提示清除。更新[实窗探针](../../../../../test/unit/app/inventory_probe.cpp)，用木棍保留旋转覆盖，核对换绑和扣料后的画面。[物品信息](specs/renderer/spec.md#requirement-inventory-item-details-on-hover)

### 4. 集成检查

- [x] 4.1 复核 [README](../../../../../README.md) 的普通游玩操作说明，补充组件配置示例及标签分工。使用迁移后的正式资产重新运行 MSVC Debug、独立 CPU-only 构建、对应 CTest 和模块边界检查。回归采集演示的 `Q/E`、专用输入及 `static/walk/edit` 脚本隔离。
- [x] 4.2 用新物品配置分别核对 D3D12、Vulkan 的实际输入、预览、悬停和建造结果，回归过渡 OpenGL 的选材与扣料。复核相关变更最新规格，执行 `python tools/openspec/run.py validate improve-inventory --strict`，分别报告自动检查、实机结果、未测项与风险。
