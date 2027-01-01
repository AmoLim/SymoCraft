---
tags:
  - area/spec
---

# Profiling Module Boundaries Delta

## MODIFIED Requirements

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

模块及 app SHALL 遵守[允许依赖方向](../../../../../../../cmake/ModuleBoundaries.cmake)，生产 target 图 SHALL 无环，模块不反向依赖 app，已退役独立 benchmark 不得成为活动生产依赖或反向复用游戏实现，不再要求保留该产品。PUBLIC SHALL 只表达真实公开头依赖；PRIVATE/最终链接的 `LINK_ONLY` 不得被当作公开头、SDK 或编译选项传播。renderer 的窄私有 backend contract 与 platform 三桥属于明确授权例外，不是开放其他模块私有目录。

simulation SHALL 是唯一允许直接链接 `symocraft_physics` 的生产模块，使用 PRIVATE 依赖；根测试与独立验证消费者可按公开接口链接该正式库。app/其他生产模块 MUST 不因 physics 纳入模块清单而取得直接链接或包含其公开/私有头的权限，也不得通过 alias 或生成器表达式绕过限制。

#### Scenario: M3-T0-A03 actual boundary violations
- **WHEN** 实际 source/link/include 属性或显式 include 引入跨 owner、重复生产实现、测试反向依赖或依赖环
- **THEN** 配置期检查 SHALL 拒绝并标识违规对象，而不是只根据目录名推定隔离

#### Scenario: Current renderer interfaces are explicit exceptions
- **WHEN** 创建 renderer CPU API、CPU STATIC 门面、窄私有 backend contract 或原生后端
- **THEN** 其依赖 SHALL 按[当前分层](../../../../../../../game/modules/renderer/CMakeLists.txt)隔离；只有审核过的消费者可取得私有契约，旧 GL 不混入现代 CPU 门面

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

### Requirement: Narrow typed dependency and test access

ECS 的通用 typed 门面 SHALL 允许模板实现所需的受控 EnTT 头依赖，但消费者只需链接正式 ECS target、包含项目公开头，不得自行拼接全 vendor/src 路径或使用原生 Registry/view/ID 逃生口。EnTT SHALL 固定本地官方版本/配置，相关翻译单元及测试一致；CPU-only 不增加图形 SDK 或不相关依赖，已退役独立 benchmark 不恢复。必要极端状态测试 SHALL 经模块私有窄适配，只向指定根测试授权，返回自有事实；不公开 NativeRegistry、任意存储修改器或生产依赖 test/support，不使用改变生产布局/配置的测试专用 ECS 副本。

#### Scenario: M3-T5-A21 public consumers and private adapter
- **WHEN** 编译多翻译单元公开消费者、关闭测试、CPU-only，或尝试越界包含私有测试适配
- **THEN** 生产与测试链接同一正式实现，配置/类型身份一致，公开头不泄露图形 SDK/Tracy；只有指定测试取得窄头，非法私有访问被拒绝，关闭测试无测试源码/产物依赖；历史独立工具验证不再要求新候选构建已退役产品

## ADDED Requirements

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
