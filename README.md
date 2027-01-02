# Symocraft

Symocraft 是面向 Windows x64 的 C++20 单机体素游戏工程，关注基础玩法、世界模拟、模块契约与可测量的图形呈现。

默认渲染后端为 **D3D12**；**Vulkan** 通过构建选项启用并显式选择；**OpenGL 4.6 Core** 保留为过渡与回归对照，不以永久维护三个等价后端为目标。

## 当前能力

- 固定 441 区块世界，包含噪声地形、植被、角色运动与碰撞、方块选择、放置和破坏。
- 显式 seed、回归场景、checkpoint、世界摘要及固定启动编辑序列。
- 十个生产模块与私有应用组合根；World、SimulationSession 及独立 physics 模块支持不依赖窗口和图形 SDK 的 CPU-only 构建。
- 轻量 FPS、帧间隔、实际物理 TPS、坐标及后端快照；可选 Tracy CPU 时间线与原生图形注释。
- 独立 static / walk / edit 游戏诊断场景，支持外部 RenderDoc 捕获两现代后端。

## 快速开始

构建环境为 Windows x64、Visual Studio 2026 C++ 工具链（MSVC tools 14.51.36231、Windows SDK 10.0.28000.0）、CMake 3.22+、Ninja、Python 3.10+。D3D12 另需 DXC 和支持 FL12_0 / SM6_0 的硬件与驱动。

在已初始化的 x64 Visual Studio 开发终端中运行：

```powershell
cmake --preset windows-debug -B out/build/msvc51-sdk28000-debug
cmake --build out/build/msvc51-sdk28000-debug
ctest --test-dir out/build/msvc51-sdk28000-debug --output-on-failure --no-tests=error
./out/build/msvc51-sdk28000-debug/bin/SymoCraft.exe
```

Release 使用 `windows-release` 预设并选择独立新目录。保留旧编译器及 SDK 缓存，不在原目录切换编译器或 SDK。普通终端可通过 `python scripts/build.py --configuration Debug --build-directory out/build/msvc51-sdk28000-debug` 构建，并按环境提供 `--clion-path` 或 `CLION_HOME`；前置条件与完整参数见[脚本说明](scripts/README.md)。

全部 Debug C++ 库及消费者统一设置 `_ITERATOR_DEBUG_LEVEL=0`，保留 Debug CRT、调试信息和运行时检查。即使编译器版本相同，也须为本次 ABI 变化选择全新目录、完整重建，不混用旧 level 2 对象或库；旧构建及历史成绩保留。

标准游戏预设启用 D3D12。验证层默认开启，缺少 D3D12 Debug Layer 时可显式传入 `--validation 0`。指定后端未编入或运行能力不足时会明确报错，不自动回退。

### Vulkan

Vulkan 默认不参与构建，需要 Vulkan SDK 头文件及支持 SPIR-V 编译的 DXC：

```powershell
cmake --preset windows-debug -B out/build/vulkan-debug -DSYMOCRAFT_RENDER_VULKAN=ON
cmake -E env VSLANG=1033 cmake --build out/build/vulkan-debug
ctest --test-dir out/build/vulkan-debug --output-on-failure --no-tests=error
./out/build/vulkan-debug/bin/SymoCraft.exe --renderer vulkan
```

`SYMOCRAFT_RENDER_OPENGL` 控制保留的 OpenGL 路径。CPU-only 使用独立构建目录及 `-DSYMOCRAFT_CPU_ONLY=ON`；构建边界见[模块规格](docs/openspec/specs/module-boundaries/spec.md)。

## 运行与操作

常用参数包括 `--renderer d3d12|vulkan|opengl`、`--seed 424242`、`--check-assets` 和 `--smoke-frames 120`。资源按可执行文件位置解析，移动运行包时须保留相邻资源。

NPC 采集演示使用 `./out/build/msvc51-sdk28000-debug/bin/SymoCraft.exe --npc-scene demo`；默认 D3D12，也可选择已编入的 `--renderer vulkan`。场景初始等待开始，Space 开始或暂停/继续，Q 从头重新演示，E 切换单人采集与双人争抢并回到初态，Esc 退出。画面显示动作、采集进度、真实产出和失败原因；该演示不提供拆放干预或任意时刻倒退。`--npc-scene independent` 和 `--npc-scene contest` 保留为自动运行的三 NPC 规则验证场景。

独立诊断场景使用 `--profile-scenario static|walk|edit --scenario-seconds 60`，无需输出目录或外部工具；时限为1..1200秒，默认60秒。可选Tracy及外部RenderDoc操作见[工具说明](scripts/README.md#profiling-build)。旧 benchmark 产品与内部采集/导出协议已退役；旧参数明确拒绝。当前工具验证与未测限制见[change 验证记录](docs/openspec/changes/archive/2026-12-28-integrate-renderdoc-tracy/verification.md)。

普通游玩用 W / A / S / D 移动，左 Shift 奔跑，鼠标转动视角，Space 接地跳跃。按住 Caps Lock 启用无重力、无碰撞调试模式，配合左 Ctrl 下降。

- 数字键 1–9 选择已解锁的快捷格，滚轮上滚选前一格，下滚选后一格。左键破坏，右键放置选中格的建材。开局按 3 可选中 7 块橡木板。放置成功才消耗一件，用尽后清空同类绑定。空格和非建材不能放置。Q / E 仅用于采集演示。
- D3D12 和 Vulkan 下按 I 开关背包。悬停查看物品详情，左键拖动物品到快捷格进行绑定，拖动快捷格可交换或移到空格，在同一快捷格右键按下并松开可解绑。
- 背包内左键拖动整堆或穿脱装备，右键拖动拆分并用滚轮调整数量，拖动时按 R 旋转允许旋转的物品。点击 SORT 整理。Esc 先关背包，背包关闭时退出。

## 物品、方块与标签

在 [items.yaml](assets/configs/items.yaml) 定义物品尺寸、旋转、堆叠与装备属性。在 [inventory.yaml](assets/configs/inventory.yaml) 设置背包容量、初始库存和快捷格。物品不再接受 `category`。一键整理先合并同种物品，再按面积降序、物品 ID 升序排放，标签不参与排序。

物品通过可选的 `components` 声明用途。目前只支持 `block_placer`。例如，在 `items.yaml` 中这样定义橡木板。

```yaml
items:
  - id: oak_planks
    width: 1
    height: 1
    limit: 32
    rotate: false
    components:
      block_placer: {block: oak_planks}
```

`block` 填具体的实心方块名，可以与物品 ID 不同。每个目标只能由一种物品声明，不接受标签、空气、水或装备的放置声明。未配置组件的物品可以绑定快捷栏，即使与方块同名也不能放置。成功放置只扣选中物品一件。橡木板用尽时，即使还有同属 `planks` 的白桦木板，也不会替代扣料。拆除产物由掉落规则决定。

[blockFormats.yaml](assets/configs/blockFormats.yaml) 定义共用方块。[npc_blocks.yaml](assets/configs/npc_blocks.yaml) 只在 NPC 场景中加载。用正数 `break_time` 指定 NPC 的基础采集秒数，实际耗时再除以采集效率。省略此字段的方块不能作为耗时采集目标。旧 `harvest` 配置已停用。

在 [content](assets/configs/content/) 目录直接新增 `.yaml` 文件，重新构建后重开游戏。运行时从程序旁的 `assets/configs/content/` 读取片段。共用文件只能引用普通场景也有的定义。两个标签域互相独立，同域同名标签追加成员。用加引号的 `"#标签名"` 引用同域标签，允许前向引用，禁止循环。以下示例向已有物品标签追加成员，并给方块标签绑定一张示例表。

```yaml
item_tags:
  - {id: fuel, members: ["#logs", wood]}
block_tags:
  - {id: foliage, members: ["#leaves"]}
loot_tables:
  - id: example:foliage
    pools:
      - entries: [{item: oak_leaves}]
      - condition: original_tree_leaf
        entries: [{item: oak_seed, weight: 1}, {empty: true, weight: 19}]
bindings:
  - {target: "#foliage", loot_table: example:foliage}
```

每个方块分别描述各个独立池，池内候选互斥。权重为正整数，省略时为 1。上例第二池只描述原叶资格，树种占 1/20，空结果占 19/20。玩家放置或原位替换的树叶不属于原叶。

- 方块内可以引用 `loot_table: example:foliage`，也可以直接写 `drops: [stone]` 或 `drops: [{item: stick, count: {min: 1, max: 2}, weight: 1, empty_weight: 9}]`。二者互斥。内联每项独立成池，默认数量为 1。
- 具体方块的基础规则优先于标签默认值。`drops: []` 屏蔽默认值。多个不同默认表同时命中且没有具体规则时会报错。在绑定中写 `mode: append` 可追加独立池。
- **当前生效范围**仅包括内容装配、校验和旧采集玩法所需的固定主产物。可采资源必须有唯一无条件、必得且数量固定的基础产物，例如 `harvest_log` 的 `wood` 两件。普通材料仍走同名映射。新表不执行抽样，示例权重不会改变当前树种产量。自动清叶、原有树种预选、额外产物与拾取保持原规则。

## 工具与验证边界

普通 Debug/Release 默认关闭 Tracy 和额外 GPU 注释。`windows-profiling` 保留 Release 优化并生成匹配 PDB；Viewer 与 client 使用同版 Tracy 0.14.1。RenderDoc 为外部工具，不随游戏部署。CPU Present 等待不代表 GPU 执行时间，工具轨迹与旧 CSV 预算不直接等价。

历史 OpenGL 基线和开发机上的验证不能替代其他设备上的现代后端实测。

## 工程与文档

生产代码位于 `game/modules/` 与 `game/app/`，测试位于 `test/`，自动化入口位于 `scripts/`。

[现役规格](docs/openspec/specs/) · [OpenSpec 变更](docs/openspec/changes/) · [协作规则](AGENTS.md) · [第三方许可来源](cmake/licenses/SOURCES.txt)

项目负责人决定游戏方向、开发进度和验收。Agent 负责 OpenSpec、实施和技术验证。
在仓库根目录运行 `python tools/openspec/run.py list` 查看变更。历史归档中引用的旧文档及冻结证据可从 Git 提交 `6e35220a479cbc5e937163b9b4865a34ffa7a18b` 按原路径查阅。

## 许可

以提交 `a6620be9e3e6fbc4a06244686d971b6e6ce754a9` 为分界：历史项目代码中原受 MIT 授权的部分继续遵守 [MIT 许可](LICENSE-MIT)；此后有权贡献者按项目规则提交并被接受的新增原创代码及原创修改采用 [Apache License 2.0](LICENSE)。混合文件保留两部分的适用声明；迁移、复制或重构旧代码不改变其 MIT 来源，不能将整个项目理解为任选双许可。

归属及范围见 [NOTICE](NOTICE)，新增和混合代码的标记方式见[贡献说明](CONTRIBUTING.md)。第三方组件保持各自许可，图片、纹理、参考素材及其他非代码资产按各自授权处理；当前换证不补足尚未核清的素材权利或依赖来源。源码包与游戏安装包均应保留 `LICENSE`、`LICENSE-MIT` 和 `NOTICE`，游戏包的第三方通知继续位于 `licenses/`。

远端基线 `ec5f023abf65875b086d9196f63f38276e038f97` 中已经按 MIT 发布的代码继续保留原授权，包括历史分界后、采用本贡献规则前已发布的部分；本次不把它们自动改标为 Apache。
