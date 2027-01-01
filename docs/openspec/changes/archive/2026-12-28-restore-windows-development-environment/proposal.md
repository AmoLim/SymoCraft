---
tags:
  - area/spec
---

# Windows 开发环境恢复

> 2026-12-28 用户取消本变更。以下为原计划，9 项任务均保留未完成状态。归档时未同步开发环境规格，未改变构建、安装或 SDK 配置。

## Why

换机或重装后，CLion 和命令行需要重新组合 Python、MSVC、SDK、CMake/Ninja 与可选诊断工具。当前 [build.py](../../../../../scripts/build.py) 已能初始化指定 MSVC/SDK、拒绝不同编译器缓存，但仍优先使用显式路径或 CLion 内置工具，自动发现只取最新 VS；[运行探针](../../../../../scripts/verify-runtime.py) 没有后端选择且诊断判断主要针对 OpenGL。仅恢复 Python 或导入软件列表不能证明整个项目可以构建和启动。

本轮已重新盘点并完整读取全部十份现役规格及场景。依据 [module-boundaries](../../../specs/module-boundaries/spec.md)、[renderer](../../../specs/renderer/spec.md)、[platform](../../../specs/platform/spec.md) 和 [application-lifecycle](../../../specs/application-lifecycle/spec.md)，新增开发环境恢复契约，不重定义游戏行为或历史验收。已有 `.python-version`、`pyproject.toml`、`uv.lock` 和预设选择项目 Python 的工作区改动是接续输入，未提交状态不等于已经能从远端恢复。

## What Changes

恢复从取得仓库开始。个人机器预先准备 WinGet、Scoop、Git、uv；开发者手动安装 VS 2026 或 Build Tools、MSVC、Windows SDK、英文编译器语言包、Graphics Tools 和显卡驱动。项目不安装或修改 VS/MSVC/Windows SDK，不安装系统可选功能或驱动。

| 恢复范围 | 第一版约束与职责 |
| --- | --- |
| 基础组，必选 | 校验 Windows x64、MSVC tools `14.51.36231`、SDK `10.0.22621.0`、英文依赖跟踪及必需运行文件；uv 恢复 CPython `3.12.16`；Scoop 恢复 CMake `4.3.1`、Ninja `1.13.2`；D3D12 构建及启动检查 |
| Vulkan 组，可选 | WinGet Configure 恢复 SDK `1.4.363.0`，使用该官方发行包配套 DXC；实际 SPIR-V 编译及 Vulkan 启动检查；渲染能力基线仍为 Vulkan 1.2 |
| 性能工具组，可选 | WinGet Configure 恢复 Tracy Viewer `0.14.1`、RenderDoc 暂定 `1.47.0`；验证版本、实际路径及可启动性，RenderDoc 版本经本机验证后确认 |

保存最小 `.vsconfig` 供开发者手动导入，仅包括必要 C++ 构建组件和 SDK 组件，不导出整台机器的工作负载、扩展或个人设置。组件列表不能代替实际工具集与 SDK 版本检查；具体 MSVC 组件 ID 必须核对官方目录或合适实例的导出结果，不编造固定版本 ID。

采用项目专用 Scoop 包名 `symocraft-cmake`、`symocraft-ninja`，仓库保存固定 manifest，不注册通用命令、不添加全局 PATH。CLI 和 CLion 使用同一套明确路径；CLion 为开发者已有可选入口，基础恢复不要求安装 IDE。

入口提供可重复的 Prepare、Check、Verify 阶段。缺失的项目管理软件自动补齐、匹配软件复用；共享软件版本冲突、状态不明或需要替换既有软件时，先停止对应组并报告，不自动升级、降级或卸载。开发者管理的编译工具链缺失或不匹配时仅报告修复指引。所选组失败不能静默跳过或汇总成全部恢复成功。

## Capabilities

- **新增 `development-environment`：** 分组恢复、版本权威、手动编译工具链前置、冲突处理、本机配置、CLI/CLion 接入及分层验证。见 [delta](specs/development-environment/spec.md)。
- **复用而不修改现役能力：** `module-boundaries` 的 CPU/测试隔离，`renderer` 的显式后端、能力/validation 与有界关闭，`platform` 的有限帧诊断，以及 `application-lifecycle` 的清理及候选证据边界。恢复脚本消费这些契约，不新增生产接口。
- **无业务变化：** `ecs`、`world`、`simulation`、`physics-core`、`foundation-files`、`telemetry-lifecycle`。不调整 DBG01、运行负载、文件发布机制、已有正式性能预算或人工验收。

## Impact

实施预计影响根 `.vsconfig`、`.config/` 下定义与本机忽略规则、uv 定义核对、`scripts/` 的恢复/构建/运行探针、共享 `CMakePresets.json` 的必要接线、根 `test/scripts/` 与测试注册，以及 README、scripts/README、受影响的工程说明。现有本地 vendor 继续使用，不引入 vcpkg/Conan、第三方 Python 依赖或自制软件安装器。

[integrate-renderdoc-tracy](../2026-12-28-integrate-renderdoc-tracy/proposal.md) 已交付 Tracy client/薄宏、profiling preset、原生 marker 和真实捕获，并退役了旧 benchmark。本变更只安装 Viewer/RenderDoc，不下载或接入 client，不以工具启动替代捕获/连接验收；其 Tracy 版本与该 change 一致，`TRACY_NO_EXIT` 支持边界也沿用该 change。实施前须核对 CMakePresets、脚本和操作文档的最新内容。有限帧探针不能依赖已退役的 benchmark/Session/性能文件协议。

[Fix1](../2026-11-03-m3-t2-publication-fix1/proposal.md) 已取消并归档；恢复的 CTest 调用不扩大为 Fix1 专项诊断、追踪或独立进程重复实验，既有失败不靠删测试或放宽规则变绿。[NPC 相关工作](../2026-11-19-npc-framework-harvest-mvp/proposal.md) 的 Blender/Groot2/行为库不进入本轮安装组；历史硬件门槛不改变本次恢复范围。保留旧缓存、结果、冻结证据、个人文件和现有未提交改动。本轮仅规划，不运行安装、C++ 构建或游戏，不授权 Git、主规格同步或归档。

## Implementation

### Configuration ownership

下列是目标代码根路径；本 proposal 不创建这些实现文件。每类原生配置拥有自己的版本，脚本读取它们，不维护第二份完整工具版本表或生成所有原生配置的总清单。

| 文件 | 唯一权威或用途 |
| --- | --- |
| `.python-version` | 精确 Python 版本 |
| `pyproject.toml`、`uv.lock` | Python 兼容范围与依赖解析，继续 `package = false` |
| `.vsconfig` | 最小 VS 组件 ID，供手动导入；不保存路径或宣称锁定所有补丁 |
| `.config/toolchain.toml` | 精确 MSVC/SDK 约束、DXC 来源要求、组和原生文件引用；不重复 CMake/Ninja/Viewer 的版本 |
| `.config/scoop/symocraft-cmake.json`、`symocraft-ninja.json` | 固定版本、官方 x64 下载地址、SHA256 和必要解包信息；不含通用 `bin`、PATH 修改或自动追新规则 |
| `.config/vulkan.winget`、`.config/profiling.winget` | 对应可选组的固定包 ID/版本、配置 schema、经验证的 DSC 资源版本与安装依赖；基础组不为凑格式创建空 WinGet 文件 |
| `.config/devenv.local.json`，忽略 | 自动发现的实际路径、VS 实例、工具身份、各组检查状态及定义指纹；不允许覆盖版本要求 |
| `out/devenv/`，忽略 | 每次执行的独立目录、检查结果和 CLion 接入说明，不覆盖旧结果 |

WinGet 文件优先采用 JSON 语法表达其原生 YAML 配置结构，以便 Python 标准库 `json` 读取同一份包要求；S1 必须通过实际 WinGet `configure validate/show` 验证兼容性。若不可用，先报告格式障碍，不引入手写通用 YAML 解析器、第三方依赖或隐藏的重复版本表。恢复入口使用项目 uv Python 3.12 的 `tomllib`/`json`；不因此批量提升无关旧脚本的兼容要求。

### Recovery and failure boundaries

目标入口为 `uv run --locked python scripts/devenv.py prepare|check|verify`，基础组始终启用，可用 `--groups vulkan profiling` 添加组。先执行 `uv sync --locked --managed-python`，不依赖全局 `python` 别名或激活虚拟环境；各阶段独立执行，Prepare 不触发游戏。

1. **Prepare：** 检查个人前置及工具链，查询所选组全部安装项/相关共享依赖。对有冲突的组不调用任何会修改软件的资源；安全的组才安装缺失项并复用匹配项。实际采用的资源版本、重启待处理、安装失败或状态不明均须报告，不承诺安装事务或回滚，不清理部分现场。基础失败阻止依赖它的验证，独立可选组结果分别保留；任一所选组失败使总体退出非零。
2. **Check：** 只做发现和校验。枚举 VS 2026 全部候选而非 `-latest`，核对完整工具集、SDK、x64 环境和 `1033/clui.dll`；多个合适实例优先复用仍有效的原选择，否则按明确稳定规则选择并输出。自动发现 SDK 重定位路径，校验头/库、D3D12 DXC、配套 DLL、MSVC CRT、Debug UCRT；不能因目录名存在就通过。校验通过才发布当前有效的本机配置；可选失败可保留有效基础组，但不得暴露失败组可用路径。旧配置与定义指纹不匹配或路径失效时禁止构建消费，重新 Check；不拿残留文件当成功。
3. **Verify：** 复核配置有效性，交给现有 `build.py` 初始化隔离 x64 环境，显式调用同一 CMake/Ninja/CTest/Python，执行所选配置的构建、CTest 和启动检查。默认 Debug、Release 各独立新目录；选 Vulkan 时两配置编入 D3D12+Vulkan，逐后端启动，不新增所有历史单/双/GL 组合矩阵。只在适用构建/CTest 成功后运行对应产物，保留未执行/失败，不删旧缓存或自动重试。

`build.py` 的恢复路径以本机配置为工具来源；已有显式路径选项仍可用于受控诊断，但进入本恢复契约必须满足仓库版本要求，不能悄悄回退 CLion 内置或 PATH 上另一版本。使用 CMake 所在目录的 CTest。改变工具集、SDK、生成器或 DBG01 ABI 时新建目录并完整重建依赖；同一身份允许后续增量构建。

组预检必须在执行 WinGet Configure 前完成。已查阅的微软上游 `WinGetPackage` 资源在版本不匹配时可能更新或卸载重装，不能直接把共享包冲突交给它修复；S1/S3 必须核对实际选用版本及其传递安装行为。WinGet/Scoop 厂商工具负责安装，Python 负责策略与编排；不新增 PowerShell 业务逻辑，仅允许厂商入口和必要的薄启动桥接。包仓库显示存在不等于下载/安装、DSC 执行或可启动性已通过。

### Toolchain and IDE integration

项目只校验开发者安装的工具链，不下载、更新或修改 VS 实例。`.vsconfig` 不包含 VS 内置 CMake/Ninja、无关工作负载、扩展或个人路径；英文语言包另写入手动准备说明。缺目标组件、SDK 或运行文件时明确缺项、所选实例与修复步骤，不选更高 SDK 或默认工具集代替。记录实际 `cl.exe` 版本，区分工具集目录版本与编译器文件补丁版本，不虚构二者逐字相等或二进制完全复现承诺。

Check 输出 `Symocraft MSVC` 工具链所需 VS 路径、x64 初始化参数、CMake/Ninja 路径、项目 Python、后端路径与预设接入步骤。必要的本机环境启动文件只转调厂商初始化和项目 Python，生成到忽略目录，不维护第二份版本常量。CLion 不会自动读取任意 JSON，因此保留首次人工填写及 Reload/构建核对；不改全局 IDE 设置或提交 `.idea`。共享预设只保存可移植要求，必要的本机 preset 使用已忽略的 `CMakeUserPresets.json`，不得覆盖开发者已有同名配置，冲突时报告。

Vulkan 显式绑定 SDK 根、headers、`SYMOCRAFT_VULKAN_DXC` 及对应 `dxcompiler.dll`，不依赖继承的 `VULKAN_SDK`/PATH 选择。核对官方发行包来源与 DXC 身份，再执行实际 SPIR-V 编译；`-help` 提到 `-spirv` 不够。D3D12 DXC 继续来自选定 Windows SDK，不能和 Vulkan DXC 混用。

### Verification scope and delivery

运行探针增加显式后端并核对实际后端/设备、初始化、真实完成的绘制帧、正常关闭、退出码及相应诊断，不能只把请求参数写回结果。每个所选后端、每个已构建配置默认 120 帧、seed 424242、terrain 场景、120 秒超时；保留当前完整世界及图形能力，不做性能预算判断。最小化、关闭、崩溃或超时导致不足帧数为失败；超时只停止自己创建的进程，不能当作正常关闭。若当前输出不足以证明上述事实，只补必要诊断接线，不改渲染或玩法行为。

D3D12 Debug 使用真实 Debug Layer，Vulkan Debug 使用 validation；缺失时具名受阻，不自动安装 Graphics Tools、不用 `--validation 0` 或软件设备取得绿灯。Release 的实际诊断设置独立记录，不能代替 Debug 检查。性能组仅确认外部工具版本、定位和可启动性，不自动启动注入、捕获、系统追踪或长采样，不要求新 profiling preset 已交付才能恢复基础环境。

首版以本机真实结果交付，第二台机器恢复明确待验证，且不作为首版硬门槛；本机已有软件的复用不能冒称干净安装成功。在对话中报告实际候选和工具身份、适用检查、失败与未执行项；日志留 out，不新增附件或平行验证报告。SDK 22621 尚待开发者准备，既有 SDK 28000 的配置检查不作为目标基线通过依据。RenderDoc 1.47.0 失败则报告并保持待确认，不静默换版本。

依据：[WinGet 配置格式](https://learn.microsoft.com/en-us/windows/package-manager/configuration/create)、[配置命令](https://learn.microsoft.com/en-us/windows/package-manager/winget/configure)、[WinGet DSC 实现](https://github.com/microsoft/winget-cli/blob/master/src/PowerShell/Microsoft.WinGet.DSC/Microsoft.WinGet.DSC.psm1)、[Scoop manifest](https://github.com/ScoopInstaller/Scoop/wiki/App-Manifests)、[VS 配置导入](https://learn.microsoft.com/en-us/visualstudio/install/import-export-installation-configurations?view=visualstudio)、[CLion 工具链](https://www.jetbrains.com/help/clion/how-to-create-toolchain-in-clion.html)。这些资料支持设计边界，不是本机恢复验证。

### Tasks

- [ ] DE-S1 核对手动安装说明及最小 `.vsconfig` 的真实组件 ID；验证固定 CMake/Ninja 官方地址与 SHA256、WinGet 组文件 JSON 语法兼容性及实际 DSC schema/模块版本、所选包和共享依赖行为，记录尚未验证的安装分支；发现来源/兼容障碍先报告，不改已定版本或安装边界。
- [ ] DE-S2 保存原生环境定义和工具链约束，接续当前 uv 文件；加入精确本机配置/输出忽略规则，确认共享定义可见、本机路径不可提交，不复制 `.venv` 或生成总版本表。
- [ ] DE-S3 实现 Python 分组 Prepare 与软件状态预检：缺失安装、匹配复用、冲突/未知先停组；验证失败组无修改调用、依赖和重启结果可见、部分失败不冒称事务、重复执行不重复安装匹配软件。
- [ ] DE-S4 实现 Check 的多 VS 实例筛选、工具集/SDK/英文包/运行文件与工具身份校验，绑定各自 DXC 并执行 SPIR-V 探针；验证重定位路径、错误/缺失版本、过期本机配置不会被接受，成功组与失败组信息明确分离。
- [ ] DE-S5 接入 `build.py`、共享/本机预设和 CLion 首次接入输出，明确路径优先级；核对 CLI 与 CLion 实际采用同一工具及 SDK，保持 DBG01、CPU 隔离、旧缓存保护和必要显式诊断选项，不覆盖已有个人配置。
- [ ] DE-S6 改造有限帧探针与 Verify 编排，按实际后端/设备、绘制完成、诊断、退出/关闭判定；覆盖未达帧数、错误后端、诊断错误、超时/中断和禁止 fallback，不依赖旧性能链或工具连接。
- [ ] DE-S7 在 `test/scripts/` 补充上述高风险策略/失败契约测试并接入现有测试入口；替身只验证编排和拒绝行为，不冒称真实安装、GPU 或第二台机器恢复；不默认恢复历史专项大矩阵。
- [ ] DE-S8 开发者准备目标 SDK 后，在本机运行 Prepare/Check 和 Debug/Release 构建、CTest、所选后端各有限帧启动；核对所选性能工具版本/可启动性并确认 RenderDoc 1.47.0，分别记录复用、实际安装、冲突拒绝与未触达分支，不因本机齐全伪造新机结果。
- [ ] DE-S9 随实际交付更新 README 和 scripts/README，在对话中汇报技术验证结果；交付可重复恢复命令、手动修复指引及 CLion 接入步骤，跨机保持待验证，不填人工批准、不执行 sync/archive 或 Git。
