---
tags:
  - area/spec
---

# Module Boundaries

> 2026-10-25：已按用户选择同步 T5 的五项边界增量，用户随后独立授权将对应生产实现及必要构建/测试配套从 E 同步 F，现已完成源码传播。T5/M3 批准、同步检查与保留风险见 [T5 记录](../../changes/archive/2026-10-25-m3-t5-ecs-memory/verification.md)；A26 中旧中低端采样时点由用户最新明确决定覆盖，改为现代性能分析工具接入后执行，设备/预算/未测状态不变，见 [scope](../../../scope/project-scope.md#已确认的目标)。

> 2026-11-16：用户已独立验收正式 physics 迁移，并授权同步本页增量；实现与验证代码根为 `G:/Sandbox/Worktrees/promote-physics-module/Symocraft`，主工作区生产代码尚未传播。当前 owner/依赖契约见下方 Requirements，历史 T4 结论及 Purpose 起点描述保留，证据与未测范围见 [physics 验收记录](../../changes/archive/2026-11-16-promote-physics-module/verification.md)。

## Purpose

维护已实施的生产所有权、构建隔离与公开头边界。机制及当前 B1-B6 不变量只在[工程级契约](../../../architecture/engineering.md#稳定不变量)维护；本页不重建 T0 活动任务。

本基线核对[根配置](../../../../CMakeLists.txt)、[模块组织](../../../../game/CMakeLists.txt)及[边界检查器](../../../../cmake/ModuleBoundaries.cmake)，并消费 [T0 历史验证](../../../verification/VERIFICATION.md#退役材料恢复)和后续 renderer target 的实际演进。原 T0 学习来源已列待授权候选，点时验证仍由上述报告定位。本轮没有执行配置、构建、CTest 或 GPU 验证，旧 target 数和旧测试数量不是当前结果。

## Requirements

### Requirement: Production ownership and narrow public headers

生产源码 SHALL 归属 `game/modules/` 的 foundation、scene、assets、world、ecs、physics、simulation、platform、renderer、telemetry、窄 profiling 编译适配或 `game/app/`；旧 `tools/benchmark/` 产品退役，不再是活动构建/安装入口。每个启用的生产实现只能有一个真实编译 owner，测试 SHALL 链接正式生产库，不重编译生产实现，也不成为生产依赖。公开头 SHALL 从所属窄 include 根消费，不暴露私有存储、解析器、SDL、图形 SDK 或 Tracy 类型。按 [foundation-files](../foundation-files/spec.md)退役后，Files::Publish 的源码、公开头消费者与 foundation.files 测试注册 SHALL 从活动图移除；其余 foundation 与独立 YAML 适配 owner 保持，不把历史 Fix1 探针变为活动生产依赖。

#### Scenario: M3-T0-A01 A02 A04 A09 ownership and consumers
- **WHEN** 配置启用某生产实现，或独立消费者只包含该模块一个公开头
- **THEN** 实现具有唯一生产 owner，消费者不借全仓库、vendor、聚合头或其他模块 src 补依赖；生产不编译或包含 test/support

#### Scenario: Retired source is not an active fallback
- **WHEN** 历史 .disabled 源、旧 GLFW、已退役 benchmark 实现或未授权私有路径被加入活动生产 target
- **THEN** 边界检查 SHALL 具名拒绝，不以文件仍在仓库或冻结包中作为兼容授权

#### Scenario: PHYS-MOVE-A01 formal owner and public consumer coverage
- **WHEN** 在正式 physics 位置构建公开头与独立消费者，或尝试从旧位置、其他 owner 重编译物理实现及跨模块包含私有头
- **THEN** 正向消费者实际编译并链接唯一正式库，公开头发现集合包含原有 physics 头且不为空；重复/错误 owner 和私有访问被具名拒绝，检查不能因仍扫描旧路径或没有匹配文件而伪通过
- **AND** physics SHALL 由 `game/modules/physics` 唯一拥有 `symocraft_physics` 及其生产源码，公开头根为该模块的 include；simulation 不取得 physics 私有 src，physics 不取得 simulation include/src。
- **AND** 公开头测试与独立核心测试 SHALL 通过既有公开 include 链接同一正式库，旧 `game/modules/simulation/physics` 不再是活动编译 owner。

### Requirement: Acyclic authorized dependencies

模块及 app SHALL 遵守[允许依赖方向](../../../architecture/engineering.md#生产所有权与依赖)，生产 target 图 SHALL 无环，模块不反向依赖 app，已退役独立 benchmark 不得成为活动生产依赖或反向复用游戏实现，不再要求保留该产品。PUBLIC SHALL 只表达真实公开头依赖；PRIVATE/最终链接的 `LINK_ONLY` 不得被当作公开头、SDK 或编译选项传播。renderer 的窄私有 backend contract 与 platform 三桥属于明确授权例外，不是开放其他模块私有目录。

simulation SHALL 是唯一允许直接链接 `symocraft_physics` 的生产模块，使用 PRIVATE 依赖；根测试与独立验证消费者可按公开接口链接该正式库。app/其他生产模块 MUST 不因 physics 纳入模块清单而取得直接链接或包含其公开/私有头的权限，也不得通过 alias 或生成器表达式绕过限制。

#### Scenario: M3-T0-A03 actual boundary violations
- **WHEN** 实际 source/link/include 属性或显式 include 引入跨 owner、重复生产实现、测试反向依赖或依赖环
- **THEN** 配置期检查 SHALL 拒绝并标识违规对象，而不是只根据目录名推定隔离

#### Scenario: Current renderer interfaces are explicit exceptions
- **WHEN** 创建 renderer CPU API、CPU STATIC 门面、窄私有 backend contract 或原生后端
- **THEN** 其依赖 SHALL 按[当前分层](../../../architecture/engineering.md#renderer-的工程分层)隔离；只有审核过的消费者可取得私有契约，旧 GL 不混入现代 CPU 门面

#### Scenario: PHYS-MOVE-A02 restricted production consumers
- **WHEN** simulation 私有链接正式 physics 并参与游戏最终链接，或 app/World/其他生产模块通过直接链接、alias、生成器表达式尝试消费该库
- **THEN** 前者成功，后者具名拒绝；simulation 将 physics 使用要求无授权公开传播也被拒绝，正式模块清单不扩大 app 的消费权限
- **AND** 最终游戏经 simulation 静态链接闭包取得 physics SHALL 保持合法，不传播 physics 为 app 的直接公开头依赖。

#### Scenario: PHYS-MOVE-A03 neutral closure at the new path
- **WHEN** 在 `game/modules/physics` 检查包含路径、实际 target 依赖闭包及 profiling 禁止引用夹具，或配置 CPU-only/关闭测试
- **THEN** 标准库/foundation 数学依赖可用，宽 simulation 路径、非法直接/传递依赖和核心 profiling 引用均被拒绝；CPU-only 不发现或链接图形/Tracy，关闭测试无 fixture 或生产反向依赖，负向夹具确实验证新位置
- **AND** 核心自身允许闭包 SHALL 仍限标准库与 foundation 数学，直接或传递引入 World/ECS、其他业务模块、图形 SDK、profiling/Tracy、document_io/YAML 均拒绝。

### Requirement: Product and configuration isolation

CPU-only SHALL 不发现、配置或链接 SDL、GLAD、platform、原生图形后端或 Tracy client，局部关闭 profiling 与 GPU 注释；它仍可包含 renderer CPU 门面及 app CPU 转接，不沿用 T0 时“没有 renderer target”的过时描述。独立 benchmark/runner-only/benchmark-only 产品及安装入口 SHALL 退役，旧开启该产品的配置请求明确拒绝、给出迁移提示，不静默成功构建空工具。`BUILD_TESTING=OFF` SHALL 不注册测试及 fixture、不安装其产物。模式选项首次默认值与缓存独立状态仍须明确，不破坏游戏、CPU 模块及已交付后端的现有隔离。

#### Scenario: M3-T0-A05 CPU-only build graph
- **WHEN** `SYMOCRAFT_CPU_ONLY=ON`
- **THEN** 当前配置局部强制 GAME/原生后端/Tracy/注释 OFF、CPU_MODULES ON，不发现 profiler 或图形依赖；CPU 图形隔离不被解释成全部 renderer 或必要源资产消失，旧 BENCHMARK 缓存不能复活工具

#### Scenario: M3-T0-A07 A08 separate products
- **WHEN** 关闭测试、安装普通游戏，或显式请求旧独立 benchmark 配置
- **THEN** 游戏不依赖测试源码/fixture且不安装旧工具/Viewer/RenderDoc；旧产品请求明确拒绝，其历史包/配置/结果保持点时身份而非现役构建保证

### Requirement: Boundary checks have bounded proof

配置期检查 SHALL 读取实际 target 属性并扫描明确 include，拒绝宏生成 include；其输出 SHALL 绑定本次构建目录。配置成功不得替代真实公开头消费者编译、负向测试、增量验证、安装及运行。检查器不是完整 C++ 解析器或安全沙箱，失败中的部分输出不保证回滚。

#### Scenario: M3-T0-A02 A03 A10 check versus execution

- **WHEN** 静态检查或 CMake 配置成功，但消费者编译、负向用例、增量或运行尚未执行
- **THEN** SHALL 分别报告未执行范围，不从配置成功或历史 T0 成绩推定当前通过

### Requirement: Narrow typed dependency and test access

ECS 的通用 typed 门面 SHALL 允许模板实现所需的受控 EnTT 头依赖，但消费者只需链接正式 ECS target、包含项目公开头，不得自行拼接全 vendor/src 路径或使用原生 Registry/view/ID 逃生口。EnTT SHALL 固定本地官方版本/配置，相关翻译单元及测试一致；CPU-only 不增加图形 SDK 或不相关依赖，已退役独立 benchmark 不恢复。必要极端状态测试 SHALL 经模块私有窄适配，只向指定根测试授权，返回自有事实；不公开 NativeRegistry、任意存储修改器或生产依赖 test/support，不使用改变生产布局/配置的测试专用 ECS 副本。

#### Scenario: M3-T5-A21 public consumers and private adapter
- **WHEN** 编译多翻译单元公开消费者、关闭测试、CPU-only，或尝试越界包含私有测试适配
- **THEN** 生产与测试链接同一正式实现，配置/类型身份一致，公开头不泄露图形 SDK/Tracy；只有指定测试取得窄头，非法私有访问被拒绝，关闭测试无测试源码/产物依赖；历史独立工具验证不再要求新候选构建已退役产品

### Requirement: T4-based migration without business drift

T5 SHALL 以确认后的 T4 交付源码与调用边界替换 ECS，迁移必需的装配、遍历、读取、app 残留操作及测试，不因当前目录代码较旧而恢复旧预算/相机权威或要求并行保留双 ECS。T4 的会话借用、自有结果、逐实体候选成功后提交、前序提交保留和 D12 字段/固定阈值 MUST 保持；业务顺序依赖须显式表达，不把 EnTT 原生顺序当行为保证。app 与 ECS 的独立边界改造不属于本 change。

#### Scenario: M3-T5-A22 session adapter and application consumers
- **WHEN** 迁移 T4 的 Session 工厂、角色/物理/Transform 遍历、私有诊断及 app 场景操作
- **THEN** 组件访问符合新契约，物理仍求解成功再提交当前实体；缺失前提安全拒绝，业务初态、时间/输入/编辑时点及结果所有权不漂移，不为通过测试放宽 D12

### Requirement: Contract and operation-sequence verification

T5 SHALL 用契约用例及有界固定种子操作序列验证同一生产 ECS，以独立简单模型核对实体、组件与结果，不以已知有缺陷的旧存储作正确性 oracle。无序查询比较匹配集合而非偶然次序，有序查询比较键序及平局拒绝。真实分配失败与构造抛错 SHALL 覆盖高风险路径并确认触达；普通 MSVC Debug、专用 ABI 配置、禁用与未执行分别报告，不用崩溃/terminate 或未触发故障的绿灯充当恢复通过。成本核对 SHALL 有界、同条件，不预设速度提升或擅自移用 GPU/整机预算。

#### Scenario: M3-T5-A23 reference model failure and configuration evidence
- **WHEN** 执行跨实例/Clear、增删/复用、查询或真实分配失败序列
- **THEN** 每步按逻辑身份比较相应状态和错误，定位首分歧，故障确实进入目标路径；未覆盖类型/配置和全进程 OOM 限制明确，不通过解引用失效对象验证契约

### Requirement: Directed retirement after dependency review

T5 SHALL 按实际源码、target、测试、工具及部署消费者核对旧字节池、iterator、byte API、私有序列化、分配器、线程池和输入残留；准确删除清单报告并获用户确认后才删除。ECS 不再调用旧 allocator 不证明整个 foundation 可删；仍活动的 GL、Camera 或 legacy 命名测试不因名称退役。正式候选 SHALL 无双 ECS、绕过契约的兼容空壳或无用途的活动适配；确需保留的非活动材料须说明用途，不修改个人文件或冻结证据。

#### Scenario: M3-T5-A24 retirement candidate versus authorization
- **WHEN** 发现旧路径无直接调用，或仍有测试/入口/最终链接依赖
- **THEN** 分别形成可复核候选或保留原因，未获准确清单确认不删除；删除后的构建/运行依据绑定新候选，不继承删除前成绩

### Requirement: Layered integration and explicit completion gates

T5 SHALL 分别形成 ECS 契约、T4 调用方、受影响集成与 M3 收口依据。当前候选的受影响 Debug/Release、公开消费者/负向边界、CPU-only、关闭测试、独立工具、已交付现代后端单/双组合及保留 GL 路径 SHALL 按适用影响复验；未交付/缺环境明确受阻，不造空后端或用另一个 API 补格。M3 整体结论 MUST 仍满足 scope 的双现代要求及各自前序批准；T5 局部成功不豁免 T3/T4 未关闭项。人工复查项目与总时长在执行前单独确认，不自动套用 T4 五分钟或追加历史全套/双机/长时。未受影响旧依据只有核对来源与适用性后才可引用，不能自动继承。

#### Scenario: M3-T5-A25 current candidate integration
- **WHEN** 形成 ECS 局部交付或提交 T5/M3 整体验收
- **THEN** 真实 CPU/SDL/GPU、源码包/资源/设备身份、退出与清理结果分别可辨；缺 Vulkan 组合不冒称双现代完成，局部通过、预算判定和用户批准分开

#### Scenario: M3-T5-A26 retained risks and bounded verification scope
- **WHEN** 复用旧依据、安排人工或性能复验，或 OpenSpec 状态为 planning complete
- **THEN** 保留失败/禁用/未执行及长期风险，具体新增执行范围先确认；不自动恢复 Fix1/正式采样，不修改既有预算/负载或下一玩法前中低端门槛，不把规划完整当实施授权或验收

### Requirement: Optional fixed profiler dependency closure

Tracy SHALL 由显式项目构建开关选择，普通 Debug/Release 默认 OFF，固定本地官方来源与匹配 Viewer，禁止配置时在线下载/跟随 master。关闭时 SHALL 无 vendor 必需输入、Tracy 编译/链接/线程或连接；开启但依赖缺失 SHALL 配置期具名失败。每个最终程序 SHALL 只有一个静态 client owner，编译定义/ABI 一致，第三方头与链接仅经窄 profiling 适配进入已授权 app/world/simulation/renderer 的私有埋点消费者，不沿 foundation、ECS 公开头或独立 physics 传递。适配 SHALL 不反向依赖业务模块、不承载业务状态或第二套 Session/导出框架。

#### Scenario: DB-A01 off on and missing dependencies
- **WHEN** vendor 不存在但 profiler OFF，或 profiler ON 缺源码，或多个已授权生产 target 被同一程序消费
- **THEN** 前者可离线配置/构建且无 Tracy 符号依赖，中者明确配置失败，后者仅有一个 client 定义且不扩大公开 include/compile 传播；CPU-only 与公开消费者仍满足原隔离

### Requirement: Consistent diagnostic configuration and runtime isolation

开启路径 SHALL 仅接受本机连接、按需采集，不启系统追踪、自动调用栈采样、全局分配器/异常挂钩或等待 Viewer 才退出。profiling 配置 SHALL 保留 Release 优化及匹配符号；Debug 全闭包保持 DBG01 `_ITERATOR_DEBUG_LEVEL=0`、原 Debug CRT/调试及检查，不混用旧缓存/对象。工具许可与来源 SHALL 纳入对应构建的部署核对，不强制安装 Viewer/RenderDoc。

上述退出保证 SHALL 适用于不启用 `TRACY_NO_EXIT` 的支持配置。按 2026-10-28 用户选择，官方源码 MUST 保持不变，构建不定义该编译宏；启动环境中的 `TRACY_NO_EXIT=1`（含上游按首字符 `1` 识别的其他值）明确不受支持，不承诺在此覆盖下仍不等待 Viewer。操作说明及验证 SHALL 明示该前提，不将环境限制冒称已实现强制忽略覆盖，不修改用户全局环境或依靠强制终止通过关闭检查。

#### Scenario: DB-A02 consistent diagnostic builds
- **WHEN** 构建 profiling preset、普通 Debug 或无测试安装产物
- **THEN** 优化/符号及 DBG01/CRT 全闭包身份可核对，工具开关不暗改后端/validation/MSAA，关闭测试无 fixture，普通产品不需要外部工具或新增进程权限运行

#### Scenario: DB-A04 explicit no-exit override is unsupported
- **WHEN** 准备启用 Tracy 的启动环境或检查无 Viewer 退出
- **THEN** SHALL 核对未定义 `TRACY_NO_EXIT` 编译宏且进程环境未启用该覆盖；显式启用覆盖的运行不属于支持配置，不能作为正常退出通过依据。关闭 Tracy 的构建不含 client，不因此新增此环境依赖

### Requirement: Preserve non-performance document adaptation

现有 Data::Value 的 YAML 编解码/文件加载 SHALL 脱离轻量 telemetry，由 foundation 所属独立适配 target 唯一编译并私有消费 yaml-cpp；基础 foundation 不反向链接该适配，独立 physics 不因此增加 YAML/Tracy 依赖。公开接口 SHALL 保持中立数据与路径，不泄露 YAML 节点或新增通用服务。world-summary、文档往返及仍有效诊断消费者 SHALL 原义保留，不把一切 YAML 输出都当旧性能协议删除。

#### Scenario: DB-A03 retained document consumers
- **WHEN** 旧性能链退役后执行 world-summary、foundation 文档往返或 GPU 故障诊断，或检查独立 physics 最终依赖
- **THEN** 原编码/加载及错误含义保持，消费者使用正式唯一适配实现，不借旧 Performance::Session；physics 与基础 foundation 的允许依赖闭包不增长，不保留 telemetry 反向充当序列化 owner

### Requirement: NPC computation and presentation dependency isolation

NPC 动作、AI 与 World 采集交接 SHALL 使用正式 CPU 模块，能够在无窗口、原生图形后端和外部编辑工具的配置下运行。BehaviorTree.CPP 和 cgltf 的类型 SHALL 留在各自实现边界，公开交接只使用中立数据。角色资产解析 SHALL 与 GPU 资源创建分开，renderer 不读取 World 或 ECS 私有状态。

分件几何、关节和只读动作/结果交接 SHALL 继续使用自有中立值。程序姿态、演示控制和可见反馈由应用/显示组合负责，CPU 模拟不依赖其文字、窗口或图形实现；显示不可写入 World、ECS 或资源计数。

#### Scenario: NPC-MVP-A20 CPU-only and public consumers
- **WHEN** 配置 CPU-only、关闭测试或编译 NPC/角色导入的公开消费者
- **THEN** 适用的生产 CPU 能力及分件导入可用，公开接口不传播第三方解析器、树运行库、文字显示实现或图形 SDK 类型；生产目标不依赖测试夹具或策划工具

## Rationale

T0 选真实实现库、窄头视图和实图检查，目的是把职责边界变成可检出的工程约束，而非仅移动目录。scene 与 renderer 接口例外来自值契约/私有后端交接的真实需要；不为凑统一 target 形式建立空实现库。T0 不顺带替换 ECS、引入并行、动态区块或新 GPU 后端；后续已经发生的 renderer target 演进按当前源码表达，不把完成的迁移步骤重新列为待实施任务。

历史 M3-T0-B1（world 无 GPU/平台 SDK）、B2（simulation 不读平台/Application、回调不直写 ECS）、B3（renderer 显式输入、不反查 World/Application）、B4（CPU 数据/资源/统计无图形 SDK）、B5（生产无 test/support 依赖）、B6（依赖可解释且无环）身份仍对应上述所有权及依赖契约。它们不是工程页后来归纳的同号条目，引用历史验收时必须带 M3-T0 前缀，不能把同号不同含义混为一次验证。

M3-T0-A06 的全新 D/R 同生产树、A11 的 seed/网格/文件协议、A12 的真实 GL/受影响玩法和图形先于 context 清理、A13 的无关 cwd/缺坏资源/安装检查，继续由[测试验证边界](../../../architecture/engineering.md#测试及验证边界)、[资源安装](../../../architecture/engineering.md#资源与安装)、[world](../world/spec.md)、[platform](../platform/spec.md)及[Benchmark](../../../verification/methods.md#历史采集入口)表达，身份及历史结论留 T0 报告，不重新建立 T0 活动步骤或自动授予节点批准。
