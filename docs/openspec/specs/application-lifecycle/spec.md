---
tags:
  - area/spec
---

# application-lifecycle Specification

> 2026-10-19：T4已验收并同步本页要求；Purpose保留原编写时点。交付范围与保留风险见[T4记录](../../changes/archive/2026-10-19-m3-t4-application-simulation/verification.md#2026-10-19-t4整体完成批准)。后续用户明确授权后，T4生产代码及必要构建、测试配套已同步F主工作区；不是Git提交/合并或T5实施授权。

## Purpose

定义私有单机组合的T4目标，不把当前 Init/Run/Free 静态状态改述为实例已交付。机制见[design](../../changes/archive/2026-10-19-m3-t4-application-simulation/design.md)，Q01/Q03均已选方案2，选择见[decisions](../../changes/archive/2026-10-19-m3-t4-application-simulation/decisions.md#未决接口)。

## Requirements

### Requirement: Private single run assembly and bounded shutdown

game/app 私有 Application SHALL 独占本次配置、Runtime/Window、World/Registry/SimulationSession、Renderer/Bindings、必要调试快照及可选 Scenario，不拥有旧性能记录/导出 Session；活动 namespace 静态玩法状态不恢复。一实例 SHALL 一次 Run、主线程串行非重入、不复制移动；成功装配才可 Run，部分失败保留可关闭 owner 及首诊断。Shutdown SHALL 尝试全部适用清理、保持 Renderer→Window→Runtime 依赖、幂等交接同一关闭事实且不无限重试；析构 noexcept 有界兜底、不导出数据或等待 Viewer。World/Registry SHALL 覆盖会话寿命，Window 覆盖 Renderer，Runtime 覆盖 Window。

#### Scenario: M3-T4-A04 session factory assembly
- **WHEN** app 或 CPU 调用方按 Q01 方案2拥有专属 World/Registry 并注册所需组件后装配会话
- **THEN** SimulationSession 工厂 SHALL 在该存储及中立初态中创建玩家，完整装配成功才发布会话；失败由 caller 销毁专属装配范围，不承诺共享 Registry 事务，会话析构不删除借用存储或玩家实体

#### Scenario: M3-T4-A04 staged assembly failure
- **WHEN** CPU 预检、Runtime、Window、Renderer、World/Registry 或会话装配失败
- **THEN** 不发布半初始化运行，回收已取得资源；专属 Registry 装配范围丢弃，不宣称任意共享 Registry 精确回滚/重试，mock 与真实结果分开

#### Scenario: M3-T4-A05 repeat shutdown and secondary errors
- **WHEN** 显式关闭有次要错误或重复 Shutdown/独立进程重新启动
- **THEN** 首原因保持、次要事实分别记录，关闭不重试取得资源或回调失效 Window，重复独立进程启动无未解释资源增长；未知/未取得不写成安全回收，后端终止保留不是正常清理通过

#### Scenario: M3-T4-A05 A19 owned shutdown error report
- **WHEN** 按 Q03 方案2执行显式 Shutdown 或重复交接其结果
- **THEN** SHALL 先尝试全部适用清理并保存事实，成功返回自有 ShutdownReport，失败再抛自有完整报告的 app 私有 ShutdownError；重复返回/抛出同事实不重新清理，调用方提取报告并与成功路径汇合退出结果，不再 Seal/Export，不覆盖原运行首因，OOM 仅承诺有限诊断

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

[npc]: ../simulation/spec.md#requirement-ordered-harvest-commit-after-player-edits

### Requirement: Target completion requires applicable evidence

T4 SHALL 保持 M3-T4-A01-A27 的稳定身份：A01-A22及A24-A27适用项须真实依据与用户整体验收；A23按D02后续不适用，不勾通过。纯CPU/静态/局部候选不替代真实SDL、现代后端、部署、性能及用户批准。缺环境/未执行/失败 SHALL 明示，不因迁移或planningComplete通过。

按2026-10-12用户确认，T4 SHALL 采用自动验证加四组人工体验，替代本change原每后端14项逐项人工核查及至少15分钟连续操作要求。14项共享玩法意图 SHALL 按适用契约由自动测试、真实集成及下述人工体验共同覆盖，不要求用户逐项复跑或审阅工程日志。此次只调整T4验证方式与人工时长，不改变游戏行为、D01-D13、D12对照字段/阈值、T3验收条件、性能协议或M5长时要求，不构成实施入口或阶段通过。

本 requirement 的 T4 阶段验收 SHALL 保留历史候选含义，不重开已归档节点。旧工具、封闭/导出和文件协议不再是本轮新候选交付条件；装配/清理、输入、CPU 对照及部署的有效行为仍须按受影响范围验证，不继承旧成绩。

#### Scenario: M3-T4 automated verification responsibilities
- **WHEN** 实施及交付T4适用A01-A21/A24-A27验证
- **THEN** 实施方 SHALL 执行真实生产库的契约/故障测试、公开消费者/负向边界及适用构建、平台/后端集成、文件协议与部署检查，完成D12每Advance/World提交对照；A27注释及架构由实施方源码核对。源码/包/设备身份、退出状态、诊断与结果由实施方核对并在同一verification.md汇总，不要求用户逐份审阅哈希/日志或另设子步骤批准；mock、合成事件、CPU与真实SDL/GPU依据分别标明，自动化缺口不得改成默认人工清单或标通过

#### Scenario: M3-T4-A01 A03 A21 build and deployment
- **WHEN** 验证当前公开头/target、CPU-only/关闭测试与安装包，或核对历史 T4 工具/文件协议材料
- **THEN** app 私有且无反向/SDK 泄漏或生产重复编译，必要数据及资源在无关/空格/中文 CWD 成立，seed/摘要/workload 身份不漂移；当前不要求构建旧工具或提供旧性能文件协议。原协议/CPU-GPU-present 口径及其结果保持历史身份，不覆盖冻结记录或用当前安装运行推定旧采样通过

#### Scenario: M3-T4-A01 A03 A21 compiler baseline transition
- **WHEN** T4正式交付从Visual Studio 2022配套MSVC切换至Visual Studio 2026配套MSVC
- **THEN** SHALL 固定实际完整工具链版本并使用全新构建目录，为新产物重新建立适用构建、CPU对照、消费者边界、真实后端及部署依据；保Windows x64/C++20/CMake-Ninja和既定D12阈值/故障语义，旧测试与人工反馈保持原候选身份，不自动继承为新产物通过。SDK/DXC/CRT等实际身份及失败/未执行明确记录，不附带升级其他依赖；具体新增执行范围先确认，不自动追加完整人工体验或正式性能采样，不将暂未复现1175解释为Fix1根因修复

#### Scenario: M3-T4-A22 modern local gameplay
- **WHEN** 申请当前T4整体验收
- **THEN** D3D12/Vulkan SHALL 各自用本机RTX5070Ti同一真实调用方完成下述四组短体验，每后端人工操作与观察合计不超过300秒；四组及退出/重启共用该上限，不按组、检查点或Debug/Release重复追加。实施方留实际adapter/driver/源码包/配置身份及自动结果，用户只反馈四组体验结论与异常；缺能力具名受阻、不fallback，GL仅受影响回归，不待其他GPU或称Y9000P/M4已通过

| 人工体验组 | 合并操作与必要观察 |
| --- | --- |
| 移动与碰撞 | 出生/落地、移动/松键、跳跃，代表性墙角或低顶接触及调试模式恢复；无明显穿地、失控或恢复异常，完整数值/边界由CPU与集成验证覆盖 |
| 镜头与编辑 | 转向/俯仰/滚轮、选框/选材、拆放及代表性区块交界；目标与画面反馈一致，无错块或持久裂缝，库存/冷却/编辑拒绝等完整规则由自动验证覆盖 |
| 窗口恢复 | 静止及按住移动键切出切回、最小化约10秒后恢复、尺寸变化；无旧输入重放、持续失控、比例错误或不可恢复黑屏，精确dt/事件次序由自动验证覆盖 |
| 退出与重启 | Esc和关闭按钮退出并重启确认画面/操作恢复；用户不逐读日志，退出分类、关闭顺序/幂等/资源事实由实施方自动检查 |

#### Scenario: M3-T4-A22 bounded short check and uncovered risks
- **WHEN** 短体验失败、达到300秒仍未完成某组，或用短体验提出T4结论
- **THEN** SHALL 记录失败/未执行及原因，不为填满清单自动延长或反复重跑；修复后只对受影响组提出限时复查，额外人工核验须另获确认。短体验不证明原15分钟连续体验、持续资源增长、罕见时序故障、长期稳定性或正式性能预算，未覆盖风险在verification.md保留；不自动追加长采样、长时自动替代测试或修改历史成绩，适用自动验证与用户整体验收仍须成立

### Requirement: Standalone bounded profiling scenarios

游戏 SHALL 提供 `--profile-scenario static|walk|edit`，不要求 `--output` 或安装外部工具；`--scenario-seconds` SHALL 仅用于该模式、接受整数 1..1200、默认 60 秒，以场景开始后的单调实际时间控制正常结束，不分预热/采样。默认采用 seed 424242、既有 regression v1/workload v2、1920×1080、4x MSAA、VSync-off 请求，显式支持的配置覆盖须如实核验。场景 SHALL 与资源预检/world-summary/有限帧诊断及冲突 scene/checkpoint/test-edits 组合明确互斥，不能静默忽略参数；普通入口语义保持。

场景初态 SHALL 明确映射为 walk 使用 spawn、static/edit 使用 four-chunk，位置与 yaw/pitch 保持现有 TestScene::Checkpoint 定义，初始 FOV 为 45 度；不统一沿用默认 spawn，不以首次物理步后的结果代替初态核对。

#### Scenario: DA-A01 direct scenario and duration
- **WHEN** 直接启动任一场景而未给输出目录/未启动工具，随后达到设定时限
- **THEN** 完整工作负载照常运行、由显式 Shutdown 正常结束；edit 沿真实时间每 0.25 秒执行既有正向/反向恢复循环，不减少世界/画质或额外推进模拟来补足工具事件

#### Scenario: DA-A02 invalid and retired options
- **WHEN** 给出未知场景、非整数/越界时限、无场景的时限、冲突模式或旧 benchmark/输出/预热采样/焦点准备参数
- **THEN** 在初始化窗口前具名拒绝、给出新入口提示并保持解析错误 64，不生成旧文件或静默兼容；旧 CLI 文本/输出协议不再是现役支持承诺

#### Scenario: DA-A04 preserved initial checkpoints
- **WHEN** 分别解析 static/walk/edit 并完成真实生产会话装配、尚未执行首次 Advance，且工具或完整性能记录均不存在
- **THEN** walk 的 checkpoint 为 spawn、static/edit 为 four-chunk，实际初始 position/yaw/pitch 与对应现有定义一致、镜头 FOV 为 45 度；解析和装配两层分别核对，不只验证 seed/场景名或通过改视点/路线掩盖负载变化

### Requirement: Explicit run result without performance export

app SHALL 区分正常结束/用户取消、参数错误、资产预检失败与运行/关闭错误，保留既有 0/64/2/3 分类；场景超时正常完成与 Esc/关闭用户取消 SHALL 有可辨诊断，取消不宣称工作负载已完整结束。场景失去有效尺寸/最小化 SHALL 明确停止为运行失败并有界清理，不挂起等待或生成“有效成绩”。不再使用旧观测无效退出 4，不以任何 summary/status 文件决定成功。

#### Scenario: DA-A03 cancellation and cleanup failure
- **WHEN** 场景收到 Esc/关闭、失效窗口或关闭过程中出现次要错误
- **THEN** 正常取消无后续模拟/提交且不输出完成成绩，窗口失效失败为 3；任一实际运行/关闭失败优先于正常/取消结果并保持首诊断，不靠导出成功覆盖清理错误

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

### Requirement: Observable harvest demo controls

应用 SHALL 提供便于观察的采集演示：默认由一名人类展示行走、到达、耗时采集和产出全过程，可切换两名人类争抢同一资源的对照场景，Idle 僵尸放在不遮挡人类、目标及反馈的侧边。原两人独立目标和同目标争抢的三 NPC 正确性验证 SHALL 保留。演示使用真实生产移动和采集路径，完成或失败后仍进入 Idle，不自动搜索或重试。

演示 SHALL 提供可发现的开始、暂停/继续、从头重新演示和场景切换入口。初始 Ready 状态 SHALL 展示场景并等待开始；手动暂停 SHALL 停止树更新、模拟及采集提交，保留进度与姿态，在窗口可绘制时继续展示画面和控制。恢复 SHALL 不补算暂停时间，不回放旧输入；重新获焦不得解除仍有效的手动暂停。关闭、失焦、最小化及不可绘制窗口继续服从现行平台规则。

#### Scenario: NPC-MVP-A36 Start pause and resume an observable demo
- **WHEN** 默认单人演示在 Ready 等待，用户开始后于移动或采集中暂停，再经历失焦/获焦并选择继续
- **THEN** Ready 不推进，开始后显示真实动作；暂停期间位置、有效耗时、姿态和资源保持不变且可绘制时仍显示控制，获焦不自行继续，继续时不补算暂停时间或回放旧输入

### Requirement: Demo restart and scene isolation

从头重新演示和切换场景 SHALL 从新一轮初态开始，恢复资源方块及 NPC 的动作、树和资源计数，清除旧姿态和反馈。旧实体身份、动作及未提交批次 SHALL 不进入新一轮；渲染帧及在途资源继续满足现有生命周期，不因演示重置而提前释放。装配失败 SHALL 报告错误并停止演示。此控制不提供任意时刻回退、历史录制/恢复或历史续算，不改变普通玩法和既有性能场景。

#### Scenario: NPC-MVP-A37 Restart or switch without stale state
- **WHEN** 在进行中、暂停或完成后从头重新演示，或反复切换单人与争抢场景，旧帧仍可能在途
- **THEN** 每次回到新一轮 Ready，资源目标和 NPC 状态恢复初态，旧动作/批次不能影响新轮，旧进度和结果消失，其他共享网格及在途资源保持有效；装配失败则明确停止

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

### Requirement: Inventory input routing during ordinary play

普通游玩中，应用 SHALL 显示底部快捷栏。每次非重复按下 `I` 切换背包。打开时释放并显示光标，显示装备栏、二维储物区、快捷栏和「一键整理」按钮。打开期间鼠标移动、按放和滚轮由界面接收，禁止转动镜头、改变视野、切换建造材料或发起方块拆放。打开背包本身不改变会话的暂停状态和物理步进规则。

关包时 SHALL 恢复游玩光标模式，清除拖拽预览和未用的界面输入，保护首个相对运动。界面中按住的鼠标键须释放后才能重新触发拆放。背包打开时 `Esc` 先关闭背包，同一次按住不得继续退出游戏。背包关闭后再次按下 `Esc` 沿用原退出行为。窗口关闭请求始终优先。

#### Scenario: 开关背包和退出

- **WHEN** 普通游玩时按住 `I` 触发键盘重复，打开后在方块前移动鼠标、点击和滚动，再按住 `Esc` 关包
- **THEN** 背包只打开一次，界面操作不转动镜头、不缩放也不产生世界编辑。按住 `Esc` 只关包，恢复视角时不跳转。松开后再次按下才退出。另一次打开时按 `I` 也能关包。

#### Scenario: 关包时仍按住鼠标

- **WHEN** 在背包里按下左键或右键，保持按住并用 `I` 关包，随后松开再按下
- **THEN** 关包取消尚未完成的操作，旧按住和释放均不触发拆放。再次按下按正常游玩规则处理。

### Requirement: Inventory gestures and committed feedback

应用 SHALL 依据当前实际绘制区域命中物品、空位、装备位、快捷格和整理按钮。在储物区左键拖动整堆，右键可选择拆分数量，拖动期间 `R` 请求旋转。拖到储物区可移动、交换或合堆，拖入或移出装备位请求穿脱，从储物区拖到可用快捷格请求绑定。点击「一键整理」一次只请求一次整理。拖动只预览，松开时按当前物品和目标复核。在无效区域松开不得丢弃物品。

背包打开时，应用 SHALL 把从已绑定快捷格开始的左键拖动解释为交换绑定，松开在另一个可用格时提交一次。右键在同一已绑定格按下并释放时只解绑该格。移出有效目标后在外松开、跨格右键释放、关闭、失焦或来源失效均取消该手势。快捷格手势不得触发网格拆分、丢弃或世界编辑。

应用 SHALL 在现有串行帧边界将操作交给模拟会话，按提交结果刷新界面。失败时显示原因并保留已提交的内容。界面操作不调换普通玩家编辑、NPC 采集与绘制的既有顺序，窗口回调不直接修改游戏状态。

#### Scenario: 拖动期间物品或目标变化

- **WHEN** 拖起一堆可旋转的木棍并旋转，在有效空位松开。再分别在网格外松开、在预览目标被替换后松开，或在来源物品已失效时松开
- **THEN** 第一次只在松开时完成一次移动。其余操作取消或拒绝，不能移动替代品、覆盖新物品或把物品丢到地上。显示结果与当前背包一致。

#### Scenario: 穿脱、绑定和整理

- **WHEN** 玩家拖入腰带，拆出一部分种子，绑定新增的快捷格，点击整理后尝试卸下已无处放回的装备
- **THEN** 扩展格可立即绑定。拆分与整理后快捷栏仍显示种子总数。卸装失败时能看到空间不足原因，装备和快捷格保持可用。

#### Scenario: 同轮交换和解绑

- **WHEN** 开包后，在同一轮输入中左键从第 1 格拖到第 2 格释放，再右键单击第 2 格
- **THEN** 先交换，再解除交换后第 2 格的绑定。两次操作按事件位置分别执行一次，物品数量不变，没有方块拆放。

#### Scenario: 取消与右键分流

- **WHEN** 快捷格右键按下后在别格松开，左键拖出快捷栏松开，或按住右键关包后才松开。随后重新开包在储物区右键拆分
- **THEN** 前三次均没有改变绑定、物品或世界。储物区仍能选择拆分数量，拆分不解绑。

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

### Requirement: Inventory feedback during automatic pickup

普通游玩开包时 SHALL 保持输入隔离，自动拾取照常结算。

#### Scenario: 开包拖拽期间拾取

- **WHEN** 玩家在背包里拖动一堆已绑定快捷格的物品，期间自动拾取同种物品补入该堆，再按拖动开始时的旧状态松开鼠标
- **THEN** 拾取只入包一次，背包显示该堆的新数量，快捷格显示更新后的同类总数。旧拖拽取消或拒绝，不覆盖新数量，也不触发方块拆放。

#### Scenario: 重新拾取已耗尽的物品

- **WHEN** 玩家用完某种物品，原快捷绑定已清空，随后自动拾取同种物品
- **THEN** 背包按本次入包数量更新。原快捷格保持空白，拾取不得自动恢复已清空的绑定。
