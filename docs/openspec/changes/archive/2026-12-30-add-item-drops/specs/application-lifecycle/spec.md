## MODIFIED Requirements

### Requirement: Local frame policy and commit order

Application SHALL 依次处理平台事实、关闭或暂停与输入来源、普通意图或 Scenario 模拟前编辑、每次 Advance 角色一次及物理零到八步、恢复与射线结果、普通玩家 World 校验编辑及相应掉落、就绪 NPC 采集及相应掉落、已有落地物品拾取、World 网格与绑定、Render/Present 和中立观测。窗口回调 SHALL 不推进会话、不改 ECS、不提交 GPU。关闭优先，停止新的模拟与渲染。

NPC 提交沿用 simulation 的玩家优先规则。无 NPC 时仍处理玩家掉落和拾取。提交或拾取遇到不可恢复故障，Application SHALL 停止推进和绘制，以既有运行错误路径交接首诊断并有界清理。

演示的 Ready、手动 Paused 和 Completed 状态 SHALL 抑制新模拟，窗口可绘制时仍更新控制画面。保留普通失焦暂停和独立 `static/walk/edit` 策略。重新演示及场景替换 SHALL 在串行帧安全边界完成，不越过正在执行的 World 提交。

#### Scenario: M3-T4-A09 A16 A17 ordinary and scenario composition
- **WHEN** 普通编辑、static/walk/edit 场景、暂停/恢复或窗口关闭发生
- **THEN** 普通编辑在模拟后，场景编辑在模拟前且保留原动作、游标、预条件，不产生玩法掉落。普通可读调试值，场景可无记录，真实像素与 renderer 比例一致。关闭、Wait、同轮失焦不会误推进或重放。
- **AND** 普通暂停 SHALL 丢弃旧玩法记录，Reset 平台并映射会话 Pause/Resume。恢复用当前 held，无旧短按或指针回放，保护首运动。同轮失焦再获焦也清理一次，零实际像素不绘制，保留有限帧失焦诊断例外。
- **AND** 场景策略 SHALL 按 platform 契约独立执行，不依赖旧性能 Session 或工具连接，保留场景 VSync-off 和普通 VSync-on 请求。

#### Scenario: NPC-MVP-A23 Player and NPC attempt to remove the same block
- **WHEN** 玩家对资源方块发出有效即时移除请求，且同一帧有 NPC 对该方块的采集动作就绪
- **THEN** 玩家按原交互规则和冷却先完成移除。NPC 提交时报告原目标失效，进入 Idle，该动作不增加资源。仅玩家的成功移除产生一次对应掉落。后续网格更新消费真实 World 编辑结果。

### Requirement: Truthful harvest demo feedback

采集演示 SHALL 装配与普通玩法一致的物品定义和容量规则。演示使用真实角色背包，保留专用控制，普通背包界面不显示，也不接收输入。

演示 SHALL 在画面内显示各人类身份、当前阶段、目标、有效采集进度、资源数量及成功或失败原因。显示 SHALL 使用真实只读交接，只有 World 改变且掉落发布后才提示采集成功。就绪不能显示成功。产物只在实际拾取后计入对应角色的持有量。争抢败方不得显示采集成功，后续拾取单独标明。未知事实保持未知。反馈读取不消费或重复结算结果，重播及切换后不残留旧轮提示。此显示限演示控制和采集反馈，不扩为通用调试面板。

#### Scenario: NPC-MVP-A38 Visible completion and contest feedback
- **WHEN** 分别播放单人完整采集和双人争抢场景，并重复读取或绘制已完成结果
- **THEN** 清楚看到行走、采集动作及真实进度，僵尸不遮挡。成功移除者只产生一次真实掉落，争抢败方显示目标失效。实际拾取与采集结果可分别核对，终态和资源不因重复显示改变，完成后保持 Idle 等待操作。
- **AND** 在普通背包界面关闭的演示中，按物品 ID 核对各角色的初始库存、实际入包量和地面余量。重开后恢复场景初始库存，旧轮拾取不延续。

#### Scenario: 有界等待物品落地

- **WHEN** 定点动作结束而产物仍在下落，或落地后所有角色均无法拾取
- **THEN** 定点行为保持 Idle，不重启采集。演示在产物落地并完成首次拾取检查后结束，等待达到上限也能结束并如实显示遗留物，不强行入包，不等待背包腾空。

## ADDED Requirements

### Requirement: Inventory feedback during automatic pickup

普通游玩开包时 SHALL 保持输入隔离，自动拾取照常结算。

#### Scenario: 开包拖拽期间拾取

- **WHEN** 玩家在背包里拖动一堆已绑定快捷格的物品，期间自动拾取同种物品补入该堆，再按拖动开始时的旧状态松开鼠标
- **THEN** 拾取只入包一次，背包显示该堆的新数量，快捷格显示更新后的同类总数。旧拖拽取消或拒绝，不覆盖新数量，也不触发方块拆放。

#### Scenario: 重新拾取已耗尽的物品

- **WHEN** 玩家用完某种物品，原快捷绑定已清空，随后自动拾取同种物品
- **THEN** 背包按本次入包数量更新。原快捷格保持空白，拾取不得自动恢复已清空的绑定。
