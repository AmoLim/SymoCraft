## Why

玩家只需要靠悬停辨认物品。当前[背包悬停提示](../../specs/renderer/spec.md#requirement-inventory-item-details-on-hover)占五行，重复显示格内数量，还展示尺寸、旋转和放置信息，容易遮住附近的物品。

## What Changes

开包时，储物堆、已穿装备和已绑定快捷格的提示都只显示一行物品名。去掉详情区和对应留白。保留格内计数、图标、选中状态、拖动预览和操作失败提示。沿用现有名称格式，物品名与放置目标不同时显示物品名。

## Capabilities

- 修改 [renderer](../../specs/renderer/spec.md#requirement-inventory-item-details-on-hover) 的提示内容和占用范围。
- 修改 [inventory](../../specs/inventory/spec.md#requirement-placeable-inventory-items) 中物品与放置目标不同名的场景。实际放置、消耗和掉落规则不变。

## Impact

只改应用层背包绘制、对应测试和操作说明。D3D12 与 Vulkan 共用同一份界面。无需更改物品配置、输入或渲染后端。[管线变更](../feat-pipeline-shaders/specs/renderer/spec.md)涉及场景着色，与本次要求无重叠。基于本地 main 的已提交版本，独立于尚未合入的方块组件及掉落变更。

## Implementation

- [x] 1.1 将 `ItemTooltip` 精简为名称与布局数据。按单行名称计算尺寸并绘制，保留边缘避让和交互时的隐藏规则，更新 README。
- [x] 1.2 更新背包界面测试，覆盖不同堆与快捷格、装备、旋转物品、异名放置物品、空格、拖动、关包、失焦和提示边界。构建 Debug 游戏，运行相关测试和 OpenSpec 严格校验。
