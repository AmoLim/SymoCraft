## MODIFIED Requirements

### Requirement: Timed harvest action

人类 NPC SHALL 能对明确指定的有效资源方块发起采集。NPC SHALL 与玩家共用目标的 `mineable` 组件及进度规则。有效耗时为硬度除以 NPC 采集效率，效率默认 1.0。未配置组件的目标不能开工。`preferred_tool` 缺省或引用空标签均不限制采集或改变效率。参数及有效耗时 MUST 有限且为正。每次动作 SHALL 持有独立进度，并在开始、推进及提交时校验目标。合法抵达后，从下一次 `Advance` 开始按会话校验与裁剪后的有效规则时间累计，独立于该次完成的物理步数。显式暂停 SHALL 冻结进度，恢复首个成功 `Advance` 以零有效规则时间推进。取消、任务切换或中断 SHALL 清零。

#### Scenario: NPC-MVP-A04 Timing and invalid parameters
- **WHEN** 使用默认效率或另一合法效率对有效目标开始采集，或提供零、负值、非有限或导致无效耗时的参数
- **THEN** 合法动作按各自的有效耗时推进，达到门槛前不移除目标或增加资源。非法参数具名拒绝

#### Scenario: NPC-MVP-A05 Pause, cancellation and target replacement
- **WHEN** 采集中暂停再恢复、取消再发起，或原方块被移除或替换
- **THEN** 暂停不计入进度，恢复不补算暂停时间。新动作从零开始。旧目标失效时旧动作失败，不能延续到替换后的方块

#### Scenario: NPC-MVP-A30 Harvest uses effective rule time
- **WHEN** 合法抵达工作位置，随后用已进入采集的动作分别验证正时间且零物理步、超出规则时间上限的长帧，以及暂停后首次成功恢复的推进
- **THEN** 抵达当次不追记移动时间。后续分别只累计会话实际给出的正有效规则时间、裁剪后的有效规则时间和零秒，不以物理步数、原始帧时长或暂停时长代替

### Requirement: Single resource credit for a completed harvest

成功采集 SHALL 通过真实 World 编辑移除仍有效的目标，并与玩家共用一次完整的掉落结算。全部适用池均为空结果且无其他产物时，采集仍成功，地面不新增物品。资源持有数 SHALL 按物品 ID 从该角色的实际背包汇总，包含已有库存。本次采集的产物仅在实际拾取时计入收取者的背包，禁止另写采集计数。发出请求、Rejected、Unchanged 或目标失效 MUST 不产出资源，重复推进不得重复结算。争抢时各动作独立累计，首个成功移除者完成采集，其余失效动作失败。采集结果与实际拾取者身份分开记录。

#### Scenario: NPC-MVP-A06 Contest and duplicate completion
- **WHEN** 两名 NPC 采集同一有效方块并先后得到提交结果，随后重复推进已结束的动作
- **THEN** World 只发生一次有效移除，仅成功动作生成一次对应掉落。另一动作失败，重复推进不会重复产出。只有实际拾取者的背包增加对应数量。
- **AND** 若采集失败者离落点更近且取得全部产物，成功者的原有库存保持不变，失败者的持有量等于原有库存加上实际拾取量。

#### Scenario: NPC-MVP-A07 Unsuccessful edit
- **WHEN** 采集提交被 World 拒绝、未发生变化或目标已失效
- **THEN** 本动作不给任何 NPC 增加资源，不生成掉落，也不报告采集成功。

#### Scenario: 空结果仍可完成采集

- **WHEN** NPC 对有采集组件的测试方块完成动作，唯一的池抽中空结果且没有其他产物
- **THEN** 原目标移除，NPC 成功并回到 Idle。背包与地面物品保持不变，后续推进不重抽。
