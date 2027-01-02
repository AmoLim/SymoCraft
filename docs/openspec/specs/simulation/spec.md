---
tags:
  - area/spec
---

# Simulation

> 2026-10-19：T4已验收并同步本页要求；Purpose保留原编写时点。交付范围与保留风险见[T4记录](../../changes/archive/2026-10-19-m3-t4-application-simulation/verification.md#2026-10-19-t4整体完成批准)。后续用户明确授权后，T4生产代码及必要构建、测试配套已同步F主工作区；不是Git提交/合并或T5实施授权。

## Purpose

最小现役基线，只覆盖现有生产 CPU 入口，不把 T4 的 SimulationSession/独立 physics/中立异常写成已实现。
已核对 [Physics](../../../../game/modules/simulation/src/physics_system.cpp)、[预算/射线数学](../../../../game/modules/simulation/include/symocraft/simulation/player_math.h)、[角色规则](../../../../game/modules/simulation/src/character_system.cpp)、[输入](../../../../game/modules/simulation/src/player.cpp)、[交互](../../../../game/modules/simulation/src/playercontroller.cpp)和[应用顺序](../../../../game/app/src/application.cpp)。
历史 CPU 基线为 15 物理 + 9 玩法组、Debug/Release 各重复三次，适用范围及限制见上述 T4 记录。本轮仅源码核对，未重跑构建/测试/游戏。
目标只在 [T4 change](../../changes/archive/2026-10-19-m3-t4-application-simulation/proposal.md)；覆盖不完整不证明其他行为不存在。

## Requirements

### Requirement: Explicit simulation storage and timing

SimulationSession SHALL 同步借用稳定、专属的 World/Registry，调用方保证其寿命覆盖会话；不自行查找 Application/窗口。每会话 SHALL 独立拥有唯一 120 Hz、最多 8 步预算及控制状态，不共享静态余数；核心单步不消费第二预算。Advance SHALL 接受显式 double 秒，先验证 finite/非负，再在 double 中裁剪至 0.1 秒，最后转 float 为角色规则/冷却及预算的共同输入。预算 SHALL 保留原最多 8/120 秒累计、余数/取整容差；规则时间不缩为 8/120。调用方 MUST 串行、非重入推进；不承诺整次推进回滚。

#### Scenario: Existing zero and long frame budget
- **WHEN** Advance 收到零时间、正长帧或不足一固定步的合法时间
- **THEN** 零时间不强行补步或清余数，仍执行一次角色规则/输入/交互及有效跳跃；正长帧规则最多 0.1 秒、物理最多 8 步，短时间余数留到后续，预算不是每实体各消费一次

#### Scenario: Existing shared timing reset
- **WHEN** 加载后的会话开始、显式暂停/恢复或安全出生点恢复需要清预算
- **THEN** 只重置本会话余数，另一 World/Registry 会话不受影响；不得保留第二条活动全局预算路径

#### Scenario: M3-T4-A07 A08 independent sessions and time
- **WHEN** 两份 World/Registry 会话交错推进相同或不同显式时间，或基准场景使用实际经过时间
- **THEN** 预算/材料/冷却独立，角色每 Advance 一次、核心每子步一次，返回有效规则 float 时间；场景实际时间不改成裁剪时间，不承诺同 Registry 多会话或多窗口

### Requirement: Existing character and pointer rules

角色规则 SHALL 与物理预算分开。每次 Advance 先处理有序指针和意图、更新朝向与角色规则，再执行零到多次物理步。交给镜头的指针输入 SHALL 逐事件修改 yaw、pitch 和 FOV，保持 pitch 在 [-89, 89] 度内，保留原灵敏度和镜头限制，不汇总后裁剪。分派给快捷栏或背包界面的滚轮事件 MUST 不再改变 FOV。有效跳跃 SHALL 在角色阶段立即改向上速度、清接地和待跳并设跳跃状态，即使零物理步也生效。位置仅由后续正常步推进。玩家组件 SHALL 是位姿唯一权威，镜头按值管理，不保留只复制玩家姿态的相机实体。

#### Scenario: Accepted jump with zero physical steps

- **WHEN** 重力角色已接地、非 sensor 且接受有效跳跃，本次预算零步
- **THEN** 跳跃状态和速度立即生效且请求被消费，不延迟或补步，不新增落地前预输入或离地宽限。

#### Scenario: Ordered pointer clipping and input priority

- **WHEN** 正反指针事件依次输入或前后、左右同时按下
- **THEN** 指针按次序裁剪，保持前优先于后、右优先于左，不重复应用事件和汇总增量。

#### Scenario: 快捷栏选择与镜头缩放互斥

- **WHEN** 普通玩家用滚轮切换物品，另在显式相机输入序列中从 45 度视野依次给出 +50 和 -10 的缩放增量
- **THEN** 前者只改变快捷选择，视野不变。后者按原顺序逐次裁剪到 1 度和 11 度，不改变快捷栏。

### Requirement: Existing voxel movement and query semantics

每物理步 SHALL 保持位置→加速度→重力→逐轴限速→碰撞/接地、sensor跳碰撞/清接地、y降序x/z升序扫描、严格重叠/既有轴平局及速度/加速度清理/接地容差，不宣称CCD。World适配 SHALL 将OutsideWorld/高度越域为非碰撞，未定义方块具名报错而非空气；运动按D04值计算成功后才提交该实体，失败范围按下述Rejection requirement。

射线 SHALL 返回中立自有RayHit并保持单位格DDA等边界同时跨越、法线/最大距离/无命中语义；非法数值/查询参数用中立具名错误拒绝，不再混为无命中。查询无draw参数或绘制副作用。

#### Scenario: Sensor and current support
- **WHEN** sensor运动或当前支撑被移除后执行真实物理步
- **THEN** sensor不碰撞且清接地，非sensor按当前World查支撑，不依赖GPU网格

#### Scenario: Ray boundaries and query failure
- **WHEN** 射线从整数边界负向出发、同时跨多个轴、无命中或读取未定义方块
- **THEN** 保持格/法线/距离及正常无命中值；查询/参数错误具名传播，不伪造命中或把坏定义吞为空气

### Requirement: Deferred ordinary world edits

射线交互 SHALL 读取指定 World 和 Registry，返回选择及可选的自有编辑请求，不直接修改 World。普通游玩在物理与相机同步后产生请求，由调用方在 Advance 后通过会话交给 World 校验提交。独立 `edit` 场景保持模拟前提交，不读写玩家库存。

交互 SHALL 保留射线距离 3、目标坐标和可替换性检查、放置与玩家 AABB 的重叠保护、放置优先于移除及既有 0.2 秒编辑冷却。已有命中且进入编辑分支的放置和就绪移除即使被拒绝也消费冷却。冷却期间不开始破坏。左键起步、累计和取消均不占用或重置冷却。切换或编辑绑定本身不触发也不重置编辑冷却。

#### Scenario: Rejected placement and world authority

- **WHEN** 命中后尝试非法材料、与玩家重叠、越界或占用实心格的放置，或 World 拒绝请求
- **THEN** 方块保持原状，库存不减少，原编辑冷却仍成立。无命中或禁止交互时不产生编辑请求。左右键同时按住时，放置失败也不改为破坏。

#### Scenario: Ordinary and benchmark edit order

- **WHEN** 普通游玩或既有 edit workload 执行一次编辑
- **THEN** 前者在模拟后，后者在模拟前。Advance 内不写 World，脚本编辑不要求绑定或扣料。

#### Scenario: 破坏进行中尝试放置

- **WHEN** 玩家已对同一目标连续计时一部分，仍按住左键时又尝试一次会被拒绝的放置
- **THEN** 进行中的进度取消，只尝试放置并消费一次编辑冷却。冷却期间不累积，之后若仍满足破坏条件只能从零开始。

### Requirement: Owned compute result and optional view

Advance SHALL 按 D09 返回最小自有编辑请求、选择、必要姿态/镜头及推进统计，不包含组件地址、World/Registry 指针、GPU句柄或完整存储副本；下一次调用不改旧结果。意图 const 引用与有序中立指针事件 const span SHALL 只同步借用，不保存地址、不直接消费平台 InputFrame。会话 SHALL 不需要 Runtime/Window/Renderer、画面比例或 GPU 样本；图形视图按需从姿态/镜头值派生，不推进规则/预算或建立第二可写相机实体。

#### Scenario: M3-T4-A16 A24 A26 compute and view separation
- **WHEN** 纯 CPU 调用方推进真实生产会话，或省略/重复视图派生与呈现、提供非法比例
- **THEN** 必要计算照常成立，旧结果保持；非法比例只拒绝视图、不改 CPU 状态；普通编辑仍由调用方在 Advance 后经 World 校验提交

#### Scenario: M3-T4-A27 value return evolution
- **WHEN** 实施 Advance 结果构建/交接
- **THEN** 简洁代码注释记录自有值选择、调用方所有权与 D09 方案2评估触发条件，落实后更新当前架构；不提前采用输出缓冲或承诺零分配

### Requirement: Explicit pause and recovery

会话 SHALL 只接受显式 Pause/Resume，不解释窗口状态。普通暂停 SHALL 清移动意图、待跳、水平速度和预算，不额外重置材料、镜头、冷却或全部运动状态。首次成功恢复 Advance SHALL 有效 dt=0，不追赶暂停时间；Paused 必须 Resume 后推进。安全出生点恢复 SHALL 保留原掉出世界后的速度/接地/跳跃/预算复位规则。

#### Scenario: M3-T4-A09 A15 pause and safe spawn
- **WHEN** app/CPU 显式暂停恢复，或玩家低于既有恢复边界
- **THEN** 仅清约定状态，普通零时间调用不被误当暂停；恢复不重放旧短按/指针，当前 held 按规则生效，安全出生点不留下全局余数

### Requirement: Rejection and partial advance failure

Advance MUST 在改角色/镜头/冷却/预算前完成 double 时间及全部中立指针 finite/安全表示参数预检；非法参数或调用状态 SHALL 以中立具名 Rejected 类别拒绝且相关状态不变，不进入 Failed。实际推进后的查询/存储/数值或结果构建故障 SHALL 先停止后续提交并置 Failed，再报告中立具名 AdvanceFailed 的操作/阶段及已知提交范围。每实体小型值计算成功且校验后才提交；失败实体不提交，前序实体/子步和本次已执行角色规则不回滚。错误不携带可误提交的成功编辑载荷，不依赖 renderer 错误或全工程错误框架。

#### Scenario: M3-T4-A13 preflight and explicit repair
- **WHEN** 时间为负/NaN/Inf、指针非有限/不可安全表示，随后调用方显式修正再调用
- **THEN** 第一次拒绝前后状态/预算一致，修正可重新调用；不自动回放平台已消费事件，不把相反方向同时按下改为非法

#### Scenario: M3-T4-A14 partial commit and Failed
- **WHEN** 某实体/子步查询、存储、数值或结果构建失败
- **THEN** 失败实体不提交，前序提交及规则事实保留并可定位；Failed 拒绝继续 Advance、不自动恢复，不冒称整帧事务；诊断按可用资源保留，未知/分配故障也不得继续

#### Scenario: M3-T4-A13 A14 legacy ECS and query errors
- **WHEN** 必需实体/组件缺失、旧 ECS 分配/空值路径阻断，或查询无法解释方块
- **THEN** 先检查已知前提，最小修补阻断路径或具名报告；Logger/Error/Assert/exit 不被 catch 宣称成安全传播，查询错误不当 false/空气；T5完整审计仍独立

### Requirement: Same production CPU comparison

D12 对照 MUST 调用同一生产 simulation/physics/World/ECS，以相同源码/构建、玩法资产/seed/配置、初态、意图/有序事件/double时间/编辑顺序，在每 Advance 和每 World 提交后分别比较。实体按逻辑角色对应，不比较原 EntityId/WorldId、地址、GPU/网格版本或耗时；采集只读且不推进预算，不暴露整个 Registry。离散值 MUST 精确，所有有效浮点 MUST 有限、逐分量固定绝对误差：位置/速度/加速度/射线距离 <=1e-4，yaw/pitch/FOV <=1e-4 度（不额外取模），冷却 <=1e-6秒，余数 <=1e-9秒；有效规则 float 时间精确一致。不得加相对/累计/坐标放宽或以阈值覆盖离散分歧。

#### Scenario: M3-T4-A24 A25 normal sequences
- **WHEN** 比较零/多步/长帧、跳跃、墙/地/角/低顶、支撑移除、有序裁剪、冷却/编辑拒绝、暂停恢复及双会话
- **THEN** 接地/跳跃/待跳/sensor/重力/选材/步数、命中存在性/格/法线、编辑存在性/操作/坐标/ID/次序、World状态/拒绝原因/相关方块精确；有效浮点满足固定阈值，无命中/无请求不比较无语义字段

#### Scenario: M3-T4-A25 A26 failure and lifetime sequences
- **WHEN** 比较预检拒绝/显式修正、部分推进失败、可选/重复/非法视图或持有旧结果
- **THEN** 拒绝状态不变、故障提交阶段/Failed语义一致，视图/采集不影响计算及旧结果；留首个分歧的版本/序列位置/字段/左右值/阈值或错误阶段，不要求异常文字相同，不宣称跨平台/不同dt确定性

#### Scenario: M3-T4-A01 A03 A25 A26 private diagnostic adapter
- **WHEN** 指定根测试按Q04方案3读取真实会话事实，或关闭测试构建生产库
- **THEN** SHALL 由正式simulation库内统一adapter通过窄私有诊断头交接自有值；不开放整个src/传播PUBLIC私有路径或依赖测试，采集不推进/修改状态、不留组件地址或第二运动权威，Failed未知/不可安全读取明确缺失不补0；结合Advance结果/异常及World公开事实保留全部D12字段/阈值，本轮不要求公开Inspect

### Requirement: Headless NPC advance and action handoff

SimulationSession SHALL 在现有串行会话内推进 NPC 的决策、动作和真实角色物理。NPC 刚体 SHALL 遵守显式物理步进顺序，共用会话的固定步预算。动作请求、结果和可选显示交接 SHALL 为自有中立值，不包含组件借用或窗口、渲染器和 GPU 资源。CPU 调用方 SHALL 可使用正式会话、物理、World 和 ECS 完成移动、采集与结果交接。

用于动作表现和演示反馈的交接 SHALL 可关联本轮、实体及动作，提供实际位姿/位移、真实动作阶段、有效已耗时及总耗时、已提交结果与资源计数。交接 SHALL 在安全的推进及提交边界之外复制，保留就绪与已结算成功的区别；缺失事实不伪造为成功或零值。省略、重复读取或绘制这些值不改变模拟和资源结算。

#### Scenario: NPC-MVP-A15 Headless action loop
- **WHEN** 无窗口、无渲染器的调用方以真实 World 和正式会话推进人类 NPC 采集，并省略或重复读取显示数据
- **THEN** 世界、资源、动作结果与等价的游戏模拟输入及提交顺序一致，显示读取不会推进模拟、改变已交接值或消费另一份物理预算

### Requirement: Ordered harvest commit after player edits

普通帧和等价 CPU 序列 SHALL 在本次 Advance 结束后，先处理适用的玩家编辑，再串行处理本次已就绪的 NPC 采集。场景 SHALL 为可参与采集的 NPC 明确分配会话内唯一且在其存活期间稳定的顺序键，重复键在发布对应 NPC 前拒绝。就绪动作 SHALL 按键升序处理，每个动作在自己的提交位置重新核对当前实体、动作及 World 原目标，并完成本动作的提交、相应掉落发布与结果后再处理下一项。裁决 MUST 只依据该显式键。底层 ECS 遍历、原生身份、创建次序和请求收集次序均不得影响结果。可恢复的动作失败 SHALL 给出终态并继续处理后续就绪动作。不可恢复的提交故障 SHALL 停止后续提交及会话推进。现有场景编辑仍在 Advance 前提交。

#### Scenario: NPC-MVP-A24 Stable order for simultaneous contenders
- **WHEN** 两个 NPC 在同一次 Advance 达到同一原目标的采集耗时，玩家没有改变该目标，并以相同顺序键反转 NPC 装配次序和请求收集次序重复验证
- **THEN** 两次均由键较小的有效动作先提交并发布一次掉落，键较大的动作报告目标失效。World 只发生一次有效移除。

#### Scenario: NPC-MVP-A25 Rejected player edit and invalid ordering key
- **WHEN** 玩家编辑被拒绝且原目标仍有效，或装配试图为另一个可采集 NPC 使用重复顺序键
- **THEN** 前者继续按显式顺序处理 NPC 采集。后者具名拒绝重复键且对应 NPC 不发布为可推进实体。

### Requirement: Session-owned inventory operations

模拟会话 SHALL 在创建玩家和添加 NPC 时完成各自的背包装配。无 NPC 的玩家也能操作背包。会话按当前角色身份提供同一套容量查询、整批存取和自有快照，遵守 [inventory](../inventory/spec.md) 的两种容量规则。仅玩家有布局、整理、穿脱和快捷栏操作。NPC 可按需查询数量和余量，无需玩家界面、逐帧全量背包快照或第二份行为树库存。

外部背包写入请求 SHALL 在允许编辑的串行边界复核角色、操作来源和目标，不得插入尚未完成的帧提交。过期或跨会话请求不得修改状态。可恢复拒绝保留当前有效状态，不回退其他已完成操作。读取快照不推进会话、不消费输入或提交批次。暂停和恢复不重置库存、装备与绑定，失败会话不得继续执行操作。

#### Scenario: 单玩家与 NPC 生命周期

- **WHEN** 无窗口会话只装配玩家，完成存取和装备切换，再添加两名 NPC。让其中一名 NPC 取出物品，并请求对该 NPC 使用玩家整理操作
- **THEN** 玩家单独运行时即有完整背包。NPC 取出只改变本人数量和等效占格。整理请求被拒绝，不改变其他角色和旧快照。

#### Scenario: 旧操作不能覆盖已提交状态

- **WHEN** 拖动开始后来源物品已移走、实体被移除并复用槽位或会话重建，随后提交旧请求。另在等待提交 NPC 帧时请求一次外部换装
- **THEN** 请求被拒绝，当前物品、装备和快捷栏不变，不消费待提交的帧。合法帧仍可按原规则提交一次。

### Requirement: Hotbar selection for construction

快捷栏 SHALL 只在当前已解锁的格子内循环，包含空格。数字键 1 至 9 直达对应的可用格，未解锁的编号不改变选择。滚轮每个完整单位切换一格，上滚选前一格，下滚选后一格，跨端点循环。小数增量按顺序累积，整步只消费一次。多次输入按先后次序生效，不随物理子步数重复。选择空格表示当前没有选中物品。

普通游玩 SHALL 只按当前可用快捷格绑定的物品决定放置目标。选中空格、不可放置物品或储物区已无该物品时不得放置、扣料或自动切换材料。选择、绑定、交换和解绑本身不修改世界或持有量。左键破坏不需要建材，也不消耗选中物品。

#### Scenario: 循环选择和无效编号

- **WHEN** 当前开放三格，第二格为空。依次按 1、上滚一格、按 5、下滚两次各半格、按 2。分别用零步和多物理步的帧交付相同输入
- **THEN** 两次都先选第 1 格，再循环到第 3 格。按 5 和第一次半格滚动均不改变选择。第二次半格滚动回到第 1 格，最后选中空的第 2 格，无选中物品。

#### Scenario: 旧选材退出普通游玩

- **WHEN** 选中空格，连续按 `Q/E` 后尝试放置
- **THEN** 选中格保持为空，不放出上次选择的方块，也不从固定材料列表取默认值。

#### Scenario: 当前格的绑定决定实际建材

- **WHEN** 选中绑定石头的第 1 格，与第 2 格的橡木板交换绑定，关包放置。随后依次在该格解绑、绑定果实，各尝试一次放置
- **THEN** 首次合法放置生成橡木板，只扣一块橡木板。后两次均未放置，石头、果实及其他物品不减少。冷却结束后空手仍能破坏方块。

### Requirement: Single material debit on changed placement

模拟会话 SHALL 在普通玩家放置提交时复核本次选择、物品、库存和合法目标。只在该次放置的 World 结果为 `Changed` 时，从玩家储物区扣除绑定物品一件。提交后首次可见的结果须同时包含方块和扣料。扣料按先上后下、同行从左到右的顺序取用同种物品，取空即释放该堆占格，不整理其余物品。总数归零时清空所有同类绑定，含停用格，保留选中格编号。

请求生成、预览、`Rejected`、`Unchanged`、准备失败和取消均 MUST 不扣料。无法扣料时不得先放出方块。无 NPC 时和有 NPC 时遵守同一规则。待提交时禁止外部背包写入，过期、跨会话、跨世界或重复的提交不得改变任何一方。不可恢复故障按既有会话失败规则停止，保留已提交事实，不重试或补扣。

#### Scenario: 跨堆连续放置并耗尽

- **WHEN** 两堆石头按顺序各有 1 件和 2 件，两个可用格和一个停用格都绑定石头。按住右键，在冷却允许时连续成功放置三次，再尝试第四次
- **THEN** 第一次释放第一堆，两个可用格均显示 2。第二次均显示 1。第三次后全部石头绑定清空，第四次不放置。重新解锁或后来拾取石头均不恢复旧绑定。

#### Scenario: 拒绝、无变化和准备失败

- **WHEN** 分别让 World 返回 `Rejected` 或 `Unchanged`，让扣料准备失败，或让 World 在修改前因版本耗尽而失败
- **THEN** 该次尝试不新增方块，不改变库存数量、布局和绑定。可恢复拒绝允许后续合法操作，故障不伪装为成功。

#### Scenario: 一次提交与旧帧隔离

- **WHEN** 生成放置请求后尝试外部换绑，分别以暂停取消、跨世界交付、正确提交后重复交付作对照，并重复读取画面和库存
- **THEN** 换绑请求被拒绝。取消或错误交付不写世界也不扣料，正确提交只放一次、扣一件。重复交付和读取不再产生影响。

#### Scenario: 建造和采集独立结算

- **WHEN** 玩家放置最后一块石头，同帧 NPC 完成一次采集，地上还有一份该玩家能拾取的旧石头掉落
- **THEN** 先放置并扣掉最后一块，清空石头绑定。随后 NPC 按采集规则结算一次，旧掉落按扣料后的容量拾取。若玩家取得一块，最终持有 1 块且绑定仍为空。放置本身不生成掉落，也不重复记入采集计数。

### Requirement: Gameplay drop and pickup ordering

玩家破坏和 NPC 采集 SHALL 在各自的提交位置准备并发布掉落。即使没有 NPC，玩法帧仍须完成玩家编辑和地面物品结算。下落使用本会话的固定物理步。新掉落 MUST 在后续有效推进经历物理步、落地后才可拾取，不能供同一帧内的其他动作使用。角色动作完成后，已落地且仍有支撑的物品按稳定生成顺序结算拾取。暂停和恢复的零时间不推进掉落或拾取。

拾取 SHALL 在会话内串行结算。每笔存入前复核角色身份、背包版本和当前容量，前一笔已占用的空间不能再次分配。等待提交或正在提交玩法帧时，外部背包写入请求 SHALL 被拒绝且不消费该帧。过期请求不能覆盖已提交的拾取结果。

#### Scenario: PLANT-S06 同帧掉落与拾取

- **WHEN** 普通玩家独自破坏脚边方块，或玩家与 NPC 同帧破坏不同方块，随后暂停、恢复并继续有效推进
- **THEN** 在默认材料配置下，每次成功移除都先有可观察的地面物品，后续动作不能立即消费本帧新掉落。暂停和恢复首帧不拾取。相同有效输入及步序下，不同显示帧率得到相同数量。

#### Scenario: 连续拾取与背包操作隔离

- **WHEN** 只有玩家可拾取，背包只剩一个空格。两堆已落地的物品均在拾取范围内，各有一件，各占一格且不可堆叠。等待提交时请求外部换装，结算后再提交拾取前版本的背包操作
- **THEN** 两次外部操作均被拒绝。待提交的帧只结算一次，先生成的物品占用最后一格，后一堆留地。拾取前的快照保持原值，新快照只增加实际取得的物品。

#### Scenario: 玩家移除失败和批次隔离

- **WHEN** 玩家破坏在移除前准备失败、目标被替换，或提交了已消费、过期或来自其他会话的批次
- **THEN** 该请求不移除目标，不改变既有掉落和背包，不重复发布。若移除已经发生且无法可靠发布，停止后续提交与推进，报告首因、阶段和已确认范围，保留既有提交。

### Requirement: Block components selected by block or block tag

玩法内容 SHALL 支持在 `block_components` 中以具体方块名或 Block Tag 为 `target` 绑定 `components.mineable`。具体方块的组件优先于标签默认值，按整个组件选取，不拼接字段。嵌套标签的多条路径只匹配一次。同一优先级的不同候选无法消解时 MUST 具名拒绝，结果不受文件和声明顺序影响。

`mineable.hardness` SHALL 为有限正数。可选字段 `preferred_tool` 只接受一个以 `#` 开头的已注册 Item Tag 引用。允许已注册的空集合。省略字段表示没有偏好。玩家与 NPC 都可空手破坏，本次不按偏好增减效率或限制掉落。没有 `mineable` 的方块不能主动计时破坏。空气和静水禁止绑定该组件。

装配 SHALL 在发布前校验全部来源，包括未选中的声明。未知目标、跨域引用、无效结构、未知组件或字段、无效硬度与工具引用均须定位到来源、目标及字段。失败时保留已发布内容。

#### Scenario: 默认方块和工具偏好

- **WHEN** 读取普通游戏和演示的默认组件
- **THEN** 石头和圆石通过 `#stone` 取得硬度 3.0 和偏好 `#pickaxes`，草方块、泥土和沙通过 `#soil` 取得硬度 0.5 和偏好 `#shovels`。橡木原木和两种木板引用 `#axes`，橡树叶省略偏好。九种实心方块均有硬度。空气和静水无此组件。
- **AND** 默认内容 SHALL 只通过 `#soil`、`#stone`、`#logs`、`#planks` 和 `#leaves` 五个方块标签绑定 `mineable`。

#### Scenario: 选择器和工具标签分域

- **WHEN** 在 `#stone` 选择器上依次尝试 `"#pickaxes"`、`pickaxe`、`"#missing"`、仅在方块域存在的 `"#soil"` 或一组标签
- **THEN** 仅第一份按物品域解析成功，返回已登记的空标签引用。其他输入在 `preferred_tool` 处失败。把仅在物品域登记的 `#pickaxes` 当作方块选择器同样失败。

#### Scenario: 覆盖和歧义

- **WHEN** 两个标签为同一块木板提供不同硬度或偏好，另有更具体的整项声明只写硬度。交换标签顺序、重复嵌套路径，再移除具体声明
- **THEN** 有具体声明时均得到该硬度且无偏好。移除后报告方块名及冲突来源，无法靠文件顺序消解。

#### Scenario: 非法组件和缺省资格

- **WHEN** 分别提交未知方块、无效组件结构、缺失硬度、零、负数、非有限硬度、旧秒数字段，或直接及间接给空气或水绑定组件。另在有效测试配置中省略石头的整个组件
- **THEN** 各错误候选均被拒绝。省略组件的候选成功，玩家和 NPC 都不能主动破坏该石头，世界查询和脚本编辑仍可使用它。

### Requirement: Shared timed block breaking

玩家与 NPC SHALL 各自持有原目标和动作进度，按同一规则计算有效耗时。有效耗时等于硬度除以角色效率，玩家效率为 1，NPC 沿用已有的正效率。效率与计算结果必须有限且为正。起步时进度为零，从下一次有效 `Advance` 起每次只累计一次经校验和裁剪的规则时间。达到门槛才可交付一次就绪请求，超出部分不转给下一目标。

玩家 SHALL 在可交互时持续按住左键并命中同一有效目标。松开、失去命中、切换目标、原位替换、放置优先或丧失玩法输入权均取消旧进度。开始、推进和提交均须复核原目标。提交时只能条件移除开始时的那一格，保留玩家先于就绪 NPC 的裁决顺序。未就绪的动作不得抢占目标、改变世界或产生掉落。

#### Scenario: 相同工作量和时间来源

- **WHEN** 玩家和两个 NPC 分别对独立、硬度为 2 的目标开工，NPC 效率为 1 和 2。分别输入正时间零物理步、超长帧、恢复首帧和常规步序
- **THEN** 三者都只累计各自开工之后的有效规则时间，前述三类帧分别计入实际正时间、最多 0.1 秒和零。前两者累计 2 秒、第三者累计 1 秒才就绪。任何当前物品和空工具标签都不影响该结果。

#### Scenario: 取消与同种替换

- **WHEN** 持续破坏时分别松手、移出射程、移向另一格、原位换回同种方块，或在就绪后提交前替换原方块
- **THEN** 旧动作不能移除新目标，不产物、不扣料。重新开始没有继承进度。只编辑邻格或对原格执行无变化编辑不使仍命中的目标失效。

#### Scenario: NPC 先完成

- **WHEN** 玩家仍在累计进度，NPC 已对同一原目标就绪并成功完成移除
- **THEN** NPC 只结算一次。玩家未产生编辑请求，旧进度失效，持续按住也不会把旧进度转移给下一格。
