<!-- SPDX-License-Identifier: Apache-2.0 -->
<!-- Modified 2026-12-28: point to the packaged third-party source notices. -->

# 贡献说明

## 许可分界

项目以 `a6620be9e3e6fbc4a06244686d971b6e6ce754a9` 为基线。基线及历史版本中原受 MIT 授权的项目代码继续适用 [LICENSE-MIT](LICENSE-MIT)，包括后续仍保留的旧代码。分界后由有权贡献者按本规则提交并被接受的新增原创项目代码、原创修改适用 [Apache License 2.0](LICENSE)。归属与范围概述见 [NOTICE](NOTICE)。本贡献说明自身采用 Apache-2.0。

提交新贡献时，请确认你有权提供该内容并按上述范围授予 Apache-2.0 许可，包括适用的雇主或其他权利人授权。版权仍归实际权利人，不发生版权转让；本政策不是单独的 CLA，不要求历史贡献者补签，也不代表他们授予额外专利权。显式声明其他许可的输入须先审查其兼容性和保留条件，不能默认接受。

切换时工作区已经存在的未提交改动须另核对来源和权限，不因后续提交时间、文件路径或本贡献说明自动归入 Apache。发现来源或权限不明时，保留原声明并在提交说明中明确列出，核清后再接收。

## 新增文件

新写且有权授权的自有代码文件使用 `SPDX-License-Identifier: Apache-2.0`，按文件语言放入注释，并保留实际权利人的版权声明；不要猜写他人的署名。C++ 示例：

```cpp
// SPDX-License-Identifier: Apache-2.0
```

该规则同样适用于自有构建与自动化代码。从旧代码或外部来源复制出的新路径不属于全新原创文件，必须保留其来源与许可。文档及其他非代码材料须有明确适用声明，不能仅根据存放目录推定许可。

## 修改历史文件

保留原 MIT 版权、许可及其他适用声明；只将分界后的新增原创贡献按 Apache-2.0 提供。文件使用 `MIT AND Apache-2.0`，并在文件中用稳定的函数、区域或明确起止标记说明适用范围及修改事实。例如：

```cpp
// SPDX-License-Identifier: MIT AND Apache-2.0
// Historical code through a6620be9e3e6fbc4a06244686d971b6e6ce754a9:
// MIT, see LICENSE-MIT. Preserve existing copyright notices.
// Modified YYYY-MM-DD: new function Example() is Apache-2.0, see LICENSE.
```

示例日期和函数名须替换为实际修改信息。不要使用 `MIT OR Apache-2.0`，也不要只贴一个 Apache 标记覆盖历史部分。只移动、拆分、重命名、格式化或保留旧表达的重构继续保留原许可；对 Apache 文件的后续修改也须显著注明已修改并保留适用归属。Git diff 可辅助追溯，独立源码包仍须能在文件内读懂范围。

## 第三方与素材

第三方代码、生成器输入及自带通知保持各自许可；新增外部依赖应提供来源、版本、完整许可和必要归属说明。图片、纹理、PSD、参考素材及其他非代码资产不由代码政策统一授权。不得把缺少记录的材料推定为 MIT、Apache 或可自由分发；现有来源缺口继续按[第三方通知来源](cmake/licenses/SOURCES.txt)及实际授权记录处理。

## 分发与检查

源码包和游戏安装包保留 `LICENSE`、`LICENSE-MIT`、`NOTICE`；第三方许可及通知继续随适用内容提供。`NOTICE` 仅作说明，不修改完整许可正文、不添加新的使用限制。

提交前核对文件声明、原创增量范围和来源信息，运行与改动相适应的检查并如实说明未执行项。工程规则见 [AGENTS.md](AGENTS.md)；Git 提交、推送、合并及正式发行仍按当前授权执行。
