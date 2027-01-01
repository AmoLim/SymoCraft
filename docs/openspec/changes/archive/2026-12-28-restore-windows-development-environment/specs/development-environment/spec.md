---
tags:
  - area/spec
---

# Development Environment Delta

## Purpose

定义取得仓库后的 Windows x64 项目开发环境恢复行为。个人机器准备、项目管理的软件恢复、实际构建启动和跨机覆盖分别报告；本增量不表示恢复工具或目标环境已经交付。

## ADDED Requirements

### Requirement: Developer managed compiler prerequisites

项目 SHALL 从已有 WinGet、Scoop、Git、uv 和开发者手动安装的 VS 2026/Build Tools、指定 MSVC、Windows SDK、英文编译器语言包开始恢复。项目 MUST 校验实际工具链，缺失、不完整或不匹配时给出要求、发现值、实例及修复指引；不得自动安装、升级、降级或修改 VS/MSVC/Windows SDK。仓库 SHALL 保存供手动导入的最小 `.vsconfig`，仅列必要 C++/SDK 组件，不包含个人路径、无关工作负载或扩展，不以组件声明代替精确版本校验。Graphics Tools 与驱动由个人机器准备，项目不安装它们。

#### Scenario: DE-A01 missing or mismatched compiler prerequisites
- **WHEN** 新机器缺少 VS、目标 MSVC/SDK、英文包或必需运行文件，或只有更高但不匹配的 SDK
- **THEN** 基础工具链检查失败并给出手动修复说明，不调用安装器修改这些前置、不自动选默认版本，不将基础环境报告为可用

#### Scenario: DE-A02 reuse a suitable Visual Studio instance
- **WHEN** 机器存在多个 VS 2026 实例，其中某个包含所需工具集与完整可用的 x64 环境
- **THEN** SHALL 根据实际符合要求的候选复用实例，不因最新实例缺组件而忽略其他合适实例，不强制安装 Build Tools；选择及初始化后的真实工具链身份可见

### Requirement: Native version definitions and local state separation

各工具的版本及依赖 SHALL 由仓库中的原生定义拥有；工具链补充约束只保存其负责的 MSVC/SDK、来源要求和引用，不建立第二份总版本表。uv SHALL 使用固定项目 Python 和锁定依赖恢复本机 `.venv`，无需系统 Python 别名或激活。共享定义 MUST 不含本机绝对安装路径；`.venv`、发现结果、个人预设及输出 SHALL 被精确忽略，不能连带忽略恢复所需的共享输入。自动化 SHALL 使用 Python 标准库编排厂商工具，不引入 PowerShell 业务逻辑或手写通用 YAML 解析器。

#### Scenario: DE-A03 rebuild Python from repository definitions
- **WHEN** 已有 uv 的机器取得包含环境定义的仓库，且没有 `.venv` 或可用的全局 `python`
- **THEN** 锁定同步能够取得要求的 Python 并创建本机环境，CMake 与项目恢复脚本使用该解释器；不复制其他机器的虚拟环境或修改锁文件来迁就本机

#### Scenario: DE-A04 retain shared inputs and ignore machine state
- **WHEN** 检查版本控制可见性，或另一机器重新取得共享定义
- **THEN** 精确版本、下载摘要和组件清单仍可取得，本机安装路径、`.venv`、生成配置及构建输出不成为共享输入；未提交的定义不得被描述为远端已具备

### Requirement: Mandatory base and explicit optional groups

恢复 SHALL 始终包含基础组，仅显式选择时才恢复 Vulkan 或性能工具组；基础组不要求 Vulkan SDK、Viewer、RenderDoc 或 CLion。各所选组 SHALL 独立报告未执行、通过、失败、冲突或需重启等实际状态。任一所选组未成功时总体 SHALL 非零退出，不静默跳过；有效基础组可以保留自身结果，失败可选组不得发布可用状态或执行依赖它的验证。

#### Scenario: DE-A05 base only recovery
- **WHEN** 仅恢复基础组且机器没有 Vulkan SDK、Tracy Viewer、RenderDoc 或 CLion
- **THEN** 缺少这些可选项不阻止基础组恢复和 D3D12 验证，不安装它们，不因 PATH 上存在 Vulkan 工具隐式启用该组

#### Scenario: DE-A06 optional group failure remains visible
- **WHEN** 基础组成功而显式选择的 Vulkan 或性能工具组失败
- **THEN** 两者结果分别保留，总体失败并具名说明原因；不能宣称全部恢复完成或改用另一后端补足失败结果

### Requirement: Conflict preflight before software mutation

项目管理的软件 SHALL 在对应组修改前完成版本/来源与相关共享依赖预检：缺失则安装固定要求，匹配则复用。共享软件版本冲突、身份或安装状态不明、需要替换已有软件时 MUST 停止该组并报告，不自动升级、降级、卸载或让 DSC 资源先修复后报告。安装失败、部分成功及需重启 SHALL 保留真实结果，不承诺事务回滚或自动清理现场。重复恢复 SHALL 重新检查状态，复用仍符合要求的软件。

#### Scenario: DE-A07 reuse matching software
- **WHEN** 所选组全部已有软件均符合要求且只缺少某个项目管理项
- **THEN** 只安装缺失项并验证实际结果，不重复安装或修改已匹配软件；下一次执行复用这些结果

#### Scenario: DE-A08 shared version conflict prevents group changes
- **WHEN** 性能工具组发现不同版本的 RenderDoc，或 Vulkan 组及其共享依赖存在需要替换的安装状态
- **THEN** 在该组任何安装/更新/卸载资源执行前停止，报告要求与发现值；同组其他缺失软件也不先行安装，不调用自动降级的 DSC Set 路径

#### Scenario: DE-A09 installer partial failure and restart
- **WHEN** 软件安装中断、部分资源成功、返回需重启，或完成后实际版本仍不符合要求
- **THEN** 明确记录相应事实及后续动作，不把退出或文件存在单独当恢复成功，不删除部分现场；再次执行按当前事实继续检查和复用

### Requirement: Dedicated Scoop tools and explicit executable selection

CMake/Ninja SHALL 由仓库固定的项目专用 Scoop manifest 管理，使用官方 x64 来源和 SHA256 校验。项目包 MUST 不注册通用命令或新增全局 PATH；CLI、CTest 和 CLion SHALL 使用明确路径，CTest 来自同一 CMake 安装。不得因 CLion 内置工具或 PATH 版本可执行而悄悄替代项目版本；已有其他通用包不因项目恢复被修改。

#### Scenario: DE-A10 generic tools cannot override project tools
- **WHEN** CLion 内置 CMake/Ninja 或 PATH 上通用软件与项目要求不同，但项目专用工具可用
- **THEN** 恢复构建和 CLion 接入输出均指向项目工具，通用命令和既有软件保持其原选择，不用 PATH 优先级推定项目实际版本

#### Scenario: DE-A11 manifest or tool identity mismatch
- **WHEN** 下载摘要不匹配、项目专用包身份不同或实际工具版本不符
- **THEN** 对应检查明确失败，不通过禁用校验、换成最新 manifest 或采用 IDE 内置版本继续恢复

### Requirement: Validated local discovery and IDE handoff

Check SHALL 自动发现并核验工具路径、VS 实例及所选组身份，成功后才发布被忽略的本机配置；该配置不得覆盖仓库版本约束。构建消费前 MUST 拒绝定义指纹过期、路径失效或实际身份不符的配置，不能用旧通过状态代替当前检查。CLI SHALL 消费同一发现结果，CLion SHALL 获得首次人工接入所需的明确路径、环境和预设说明；不假设 IDE 自动读取本机 JSON，不覆盖已有个人预设或全局设置。

#### Scenario: DE-A12 relocated tools and first CLion setup
- **WHEN** VS、SDK 和 Scoop 安装在非默认盘符，且实际工具满足要求
- **THEN** 自动发现结果包含其有效路径和初始化参数，CLI 可消费，开发者可按输出完成 CLion 接入并核对实际工具；共享配置无需写入这些盘符

#### Scenario: DE-A13 stale configuration is not usable evidence
- **WHEN** 版本定义改变、工具被移动或替换，或所选组检查由成功变为失败
- **THEN** 构建拒绝旧配置的相应可用状态，要求重新 Check，不悄悄沿用旧路径或失败组字段；失败不能覆盖成新的成功配置

### Requirement: Repeatable recovery stages and preserved build identity

Prepare、Check、Verify SHALL 可分别执行，Check 不修改软件安装，Prepare 不启动游戏。Verify SHALL 复核本机配置后，使用所选 MSVC/SDK 与隔离环境执行实际配置、构建和 CTest，再执行适用启动检查；缺测试不得伪成功。默认 Debug/Release 使用独立目录，工具链/生成器/DBG01 ABI 变化 MUST 采用新目录并完整重建依赖，保留旧缓存和结果；同一身份允许增量重跑，不重复安装已匹配软件。

#### Scenario: DE-A14 resume after build failure
- **WHEN** 软件准备成功，但构建或 CTest 失败，开发者修复后再次执行 Verify
- **THEN** 重新校验并复用有效工具，不重复安装；对应配置未通过构建/CTest前不启动该产物，失败及未执行范围明确保留

#### Scenario: DE-A15 compiler SDK or ABI transition
- **WHEN** 当前构建缓存绑定另一编译器、SDK、生成器或 Debug ABI
- **THEN** 拒绝混用并指示新目录，旧目录不被删除或静默重置；Debug 全闭包仍遵守 DBG01 和 Debug CRT 要求

### Requirement: Backend specific shader compiler provenance

D3D12 SHALL 使用选定 Windows SDK 的 DXC 及配套运行文件；Vulkan 组 SHALL 绑定固定官方 SDK 发行包的 headers、DXC 和配套 DLL，并核验来源身份与实际 SPIR-V 编译。两条编译器路径 MUST 分开，不因继承的环境变量、PATH 或帮助文字选择另一套 DXC，不提高现有 Vulkan 运行能力基线。

#### Scenario: DE-A16 conflicting inherited Vulkan environment
- **WHEN** 继承的 `VULKAN_SDK` 或 PATH 指向另一 SDK/DXC，但固定组工具已准备
- **THEN** 使用已验证的显式路径；官方发行身份或真实 SPIR-V 探针不满足时停止 Vulkan 组，不借 Windows SDK DXC 或帮助中出现 `-spirv` 通过

### Requirement: Bounded actual backend startup verification

Verify SHALL 在适用构建和 CTest 成功后，自动对每个所选后端、每个已构建配置执行有界真实图形启动。默认 D3D12，选择 Vulkan 后增加该后端；默认每次 120 帧、seed 424242、terrain 场景和 120 秒超时。通过 MUST 同时依据实际后端/设备、初始化、所需绘制帧完成、正常显式关闭、退出码及相应诊断。不得只记录请求值、进程启动或资产预检作为成功，不得切换 API、使用软件设备、缩减世界或关闭必需 validation 取得通过。

#### Scenario: DE-A17 successful selected backend startup
- **WHEN** 某配置构建/CTest成功，并在实际所选图形后端完成目标帧数及正常关闭
- **THEN** 单独报告该配置/后端、实际设备和诊断设置的启动结果；D3D12 与 Vulkan 的结果不可互相替代，不把短启动称为性能、玩法或长期稳定性验收

#### Scenario: DE-A18 missing graphics diagnostics
- **WHEN** D3D12 Debug 缺真实 Debug Layer，或 Vulkan Debug 缺必需 validation
- **THEN** 检查具名受阻并提示开发者准备，不自动安装系统功能、不传关闭 validation 的选项；Release 无诊断的结果不代替该项

#### Scenario: DE-A19 incomplete run timeout or wrong backend
- **WHEN** 启动后帧数不足、实际后端不符、有适用诊断错误、异常退出、超时或被提前关闭
- **THEN** 启动检查失败并保留原因，超时/中断只停止本次拥有的子进程，不将强制终止当正常清理，不自动无限重跑

### Requirement: Profiling tools and verification evidence remain separate

性能工具组 SHALL 校验所选固定 Viewer/RenderDoc 的版本、路径和可启动性，Tracy Viewer 与已有 client 计划保持版本一致，RenderDoc 暂定版本须经实际验证确认。该组 SHALL 不接入 client、不修改游戏埋点或 marker、不自动注入、捕获、采样或退役旧产品。首版 SHALL 明确区分本机复用、实际安装、自动策略测试、真实构建/GPU 与跨机恢复；跨机未测不阻塞本机首版，也不能被标为通过。在对话中报告必要验证结论，保留历史证据和暂停任务现场。

#### Scenario: DE-A20 tools installed without game integration acceptance
- **WHEN** Viewer 和 RenderDoc 版本/启动检查成功，但尚未进行 client 连接或真实帧捕获
- **THEN** 只报告工具恢复成功，游戏普通构建不因此启用 profiling，不能宣布工具集成、捕获回放或性能预算通过

#### Scenario: DE-A21 local first delivery with untested second machine
- **WHEN** 本机适用检查已完成，而没有第二台机器或缺失软件首次安装的真实结果
- **THEN** 首版可按本机范围交付，跨机及未触达安装分支明确保留待验证；不以替身或已有软件复用伪造干净机器证明，不新增正式长测或恢复 Fix1
