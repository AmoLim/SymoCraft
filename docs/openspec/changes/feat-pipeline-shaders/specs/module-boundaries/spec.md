# 原生渲染管线的所有权

## ADDED Requirements

### Requirement: Independent native rendering pipeline ownership

Symocraft 的默认原生管线 SHALL 独立于 GameRenderer、通用 Renderer 和 D3D12 后端，拥有绘制步骤、步骤顺序、各步骤所需资源的声明、着色器源码及其构建清单。游戏通过中立场景输入提交帧，后端执行通用绘制操作并管理原生 GPU 对象的寿命。具体效果使用的步骤和 shader 文件名只在管线及其资产中定义。

#### Scenario: 修改一个绘制步骤

- **WHEN** 开发者在现有绘制能力内，仅在管线中调整一个绘制步骤或替换它使用的 shader，重新构建并从普通游戏入口运行
- **THEN** 游戏显示预期变化；开发者无需修改 GameRenderer、通用 Renderer 或 D3D12 后端源码。构建检查依据实际依赖和源文件归属，能发现这些组件直接包含管线的私有实现或编译具体效果的源文件。

#### Scenario: 编译、预检和安装使用同一份管线资产清单

- **WHEN** 管线更改某个必需 shader 的文件名或新增它使用的 shader，并构建、安装默认 D3D12 游戏
- **THEN** 编译、安装及游戏资产预检消费管线声明的必需产物；从安装目录启动时可绘制场景，移走必需产物后运行资产预检会指出缺失项。
