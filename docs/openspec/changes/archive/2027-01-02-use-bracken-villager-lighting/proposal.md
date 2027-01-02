## Why

[主线的角色导入](../../../specs/character-assets/spec.md)仍使用旧人类模型。[分件角色](../../../specs/renderer/spec.md#requirement-static-character-meshes-and-shared-instances)在 D3D12 中使用固定光源，站在树荫下与阳光下的明暗不随地形变化，也没有地面投影。把村庄分支的 Bracken 和角色光照移到 `origin/main`（`a01f0137`），供现有 NPC 场景使用。

## What Changes

- 所有人类 NPC 加载 `Bracken.glb`。移除旧 `human.blend`、`human.glb` 及其生成逻辑。保留僵尸模型和源文件。村庄分支只提供 Bracken 的 GLB。
- 默认 D3D12 管线让村民与地形共享日照、环境光和阴影。动作、朝向和位移同时作用于可见模型与投影。僵尸、掉落物和界面保留原绘制方式。
- Vulkan 使用同一新版模型，沿用原有光照。范围不含新场景、NPC 行为、方块模型、夜景、火把、背包或掉落规则。

## Capabilities

- 修改 [character-assets](specs/character-assets/spec.md) 的交付资产和验证样本，保留分件与静态导入契约。
- 在 [renderer](specs/renderer/spec.md) 增加默认 D3D12 村民受光和投影要求，沿用[姿态规则](../../../specs/renderer/spec.md#requirement-state-driven-rigid-character-motion)。

## Impact

复用 [feat-pipeline-shaders](../../feat-pipeline-shaders/specs/module-boundaries/spec.md) 已合入的管线声明和资产预检，保持其天空、水面与地形参数。与其未合入的夜景改动共用着色器文件，后续集成需复核共享光照函数。保留 [RenderDoc 标记](../../../specs/renderer/spec.md#requirement-native-resource-names-and-balanced-marker-regions) 和在途资源寿命。无需引入村庄模拟或标签系统。

## Implementation

按文件和代码段移植 `0e17624d` 的模型、`ad705e0e` 的替换与测试、`b2809b64` 的 Vulkan 顶点色处理，以及 `7bfe2568` 相对主线管线 `07dd30bd` 的角色光照差异。应用标记参与场景光照的实例，后端按管线声明复用同一帧的分件变换，着色器共享地形的太阳深度图。

- [x] 1. 替换人类模型、生成脚本与部署清单，核对来源字节、分件导入、肩关节和僵尸兼容。
- [x] 2. 移植接收光照和投射阴影的绘制步骤，验证管线约束及村民与其他绘制的隔离。
- [x] 3. 构建并核对安装资源，运行相关回归、D3D12 村民受光与投影对照及 OpenSpec 严格校验。
