## MODIFIED Requirements

### Requirement: Single resource credit for a completed harvest

成功采集 SHALL 通过真实 World 编辑移除仍有效的目标，并按主产物与附加产物规则只发布一次掉落。资源持有数 SHALL 按物品 ID 从该角色的实际背包汇总，包含已有库存。本次采集的产物仅在实际拾取时计入收取者的背包，禁止另写采集计数。发出请求、Rejected、Unchanged 或目标失效 MUST 不产出资源，重复推进不得重复结算。争抢时各动作独立累计，首个成功移除者完成采集，其余失效动作失败。采集结果与实际拾取者身份分开记录。

#### Scenario: NPC-MVP-A06 Contest and duplicate completion
- **WHEN** 两名 NPC 采集同一有效方块并先后得到提交结果，随后重复推进已结束的动作
- **THEN** World 只发生一次有效移除，仅成功动作生成一次对应掉落。另一动作失败，重复推进不会重复产出。只有实际拾取者的背包增加对应数量。
- **AND** 若采集失败者离落点更近且取得全部产物，成功者的原有库存保持不变，失败者的持有量等于原有库存加上实际拾取量。

#### Scenario: NPC-MVP-A07 Unsuccessful edit
- **WHEN** 采集提交被 World 拒绝、未发生变化或目标已失效
- **THEN** 本动作不给任何 NPC 增加资源，不生成掉落，也不报告采集成功。

### Requirement: Prepare resource credit before removing a block

采集提交 SHALL 在调用 World 条件移除前确认 NPC 身份及当前动作有效，校验产物数量可表示，并准备本次全部掉落及终态发布所需的可失败工作，包括可能的分配。准备中的状态 SHALL 对玩法和观测不可见。可恢复准备失败 SHALL 具名结束本动作，保留动作前的方块、World 版本、地面物品和背包。World 未成功改变有效目标时 SHALL 放弃已准备的掉落，按 World 结果或故障语义处理。角色容量仅在拾取时检查。

World 成功改变有效目标后，采集 SHALL 在同一串行提交边界内发布完整掉落与成功终态。该阶段 MUST 无分配、无可失败的业务校验或外部回调。后续动作、诊断和显示仅能观察已发布的完整状态。若该不变量仍被破坏，SHALL 将会话标为 Failed，停止后续提交与推进，尽可用资源报告首因、故障阶段和已知提交范围，未知事实显式标为未知。保留已提交状态，禁止自动重试、补发和回填方块。

#### Scenario: NPC-MVP-A26 Credit preparation failure preserves the target
- **WHEN** 采集已就绪，但掉落数量将溢出或用于准备掉落或终态的分配失败，且存储仍一致
- **THEN** 失败动作未执行 World 移除，方块、World 版本、地面物品和背包保持原值。报告准备失败并进入 Idle。若同帧有后续有效 NPC 请求同一目标，仍可按顺序提交。

#### Scenario: NPC-MVP-A27 Prepared credit is discarded when World does not change
- **WHEN** 掉落和终态准备完成，但 World 条件移除返回 Rejected、Unchanged，或因版本耗尽等准备故障无法提交
- **THEN** 地面物品和背包保持原值，未发布采集成功。World 内容与版本按现行编辑失败保证保持，故障阶段可区分于掉落准备失败。

#### Scenario: NPC-MVP-A28 Successful removal and credit complete together
- **WHEN** 准备成功且 World 确认移除了原目标，随后读取结果、推进下一动作或重复交付同一动作
- **THEN** 第一次可观察到的完成状态同时包含目标移除、正确数量的一次掉落和成功终态。之后不会因重复交付产生额外移除、掉落或入账。

#### Scenario: NPC-MVP-A29 Post-removal invariant failure stops the session
- **WHEN** 在确认 World 已改变后注入掉落或终态发布不变量破坏
- **THEN** 会话进入 Failed 并停止后续提交，报告首因和可确认的 World、掉落、资源及动作事实。未能确认的结果保持未知，既有提交保留，不通过重放或恢复方块掩盖故障。
