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
- **WHEN** 玩家持续按住左键，破坏进度达到门槛并对原目标发出有效移除请求，且同一帧有 NPC 对该方块的采集动作就绪
- **THEN** 玩家在本帧先完成条件移除并消费一次编辑冷却。NPC 提交时报告原目标失效，进入 Idle，该动作不增加资源。仅玩家的成功移除产生一次对应掉落。后续网格更新消费真实 World 编辑结果。

### Requirement: NPC MVP assembly and bounded evidence

应用 SHALL 装配明确配置的 NPC MVP 场景，默认验证规模为两名人类与一名 Idle 僵尸，支持独立目标及同目标争抢两种验证。普通玩家和 NPC 共用定时破坏规则。普通、演示及验证场景 SHALL 共用 ID 1 至 11 的默认方块表与玩法内容，演示及验证用 `oak_log` 作为指定原木，不再加载额外的 `harvest_log` 或依赖 ID 12。现有独立 `static/walk/edit` 场景继续按既有契约运行。NPC 场景的启动、运行及关闭 SHALL 沿用现行装配和清理规则。MVP 验证 SHALL 分别记录正式 CPU/World/物理、测试替身和真实 GPU 的结果。人工在本机 D3D12、Vulkan 各体验一次，每后端操作及观察合计最多 3 分钟，两后端合计最多 6 分钟。各后端的子场景、配置切换及重启共用该上限。

#### Scenario: NPC-MVP-A21 Configured production scene
- **WHEN** 分别运行独立目标与争抢配置，或运行现有的独立性能场景
- **THEN** NPC 场景可核对各自进度、World 移除、计数隔离和僵尸 Idle，既有性能场景继续使用原初态、动作和编辑时点

#### Scenario: NPC-MVP-A22 Bounded modern backend check
- **WHEN** 分别在真实 D3D12 与 Vulkan 后端观察角色外观、移动、采集反馈及退出
- **THEN** 按实际后端分别记录结果、失败或未执行项，达到时限即停止。短体验与正式 CPU 规则证据分开记录

#### Scenario: 共用原木定义

- **WHEN** 在仅含统一方块表的运行目录启动普通游戏、单人演示、双人争抢和独立目标场景
- **THEN** 每个场景均能启动。各原木目标均为 ID 6，每成功移除一格仅生成一件可放置的 `oak_log`。独立目标分别结算，争抢只有一次成功。角色所持数量仍以实际拾取为准。

### Requirement: Gameplay controls and recovery around the inventory

背包关闭时，应用 SHALL 按输入顺序将滚轮和数字键交给快捷栏，普通游玩取消 `Q/E` 选材。每帧在应用完本轮快捷选择后，右键放置只使用当前选中格，左键持续按住才推进破坏。短按已释放时不保留按住状态，同轮松开再按下也不得延续旧进度。开关背包的当帧不得借按住状态触发世界编辑。开关界面、失焦、最小化、失去可绘制区域或更换会话时，未完成的玩家破坏、未提交的拖拽和未满一步的快捷栏滚轮输入不得带入下一输入状态。失焦与恢复遵守既有暂停、重置和首次有效时间为零的规则。更换会话不得沿用旧背包操作或界面数据。

#### Scenario: 切出窗口与恢复

- **WHEN** 拖拽中失焦并重新获焦，包括同一轮失焦又获焦，或最小化后以新尺寸恢复
- **THEN** 取消旧拖拽，不提交旧释放事件。恢复时按当前界面状态设置光标，使用新尺寸绘制和命中，不补算暂停时间。未恢复可绘制尺寸时不绘制。

#### Scenario: 专用输入与场景隔离

- **WHEN** 在采集演示、已启用且独占输入的观察模式或独立的 `static/walk/edit` 场景中使用背包相关按键和鼠标
- **THEN** 普通背包不抢占输入或遮挡专用界面。演示控制、观察操作以及脚本输入隔离和取消规则保持有效。场景重启不重放任何旧背包操作。

#### Scenario: 选择与放置发生在同一帧

- **WHEN** 关包时依次选择第 2 格和第 3 格，再按住右键进入本帧交互，期间还按下 `Q/E`
- **THEN** 本帧只以第 3 格物品尝试放置，`Q/E` 不切换物品或后备材料。采集演示中的 `Q/E` 仍按演示规则切换场景。

#### Scenario: 持续破坏与输入边界

- **WHEN** 破坏途中开包、失焦或同轮松开再按。另在一轮内按下并释放左键
- **THEN** 旧进度均取消，短按不产生即时移除。开包不暂停 NPC。关包遵守原有释放保护，恢复首帧不补计时间，下一次合格的按住从零开始。
