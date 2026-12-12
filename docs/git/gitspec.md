---
tags:
  - area/meta
---

# 将主线更新合入渲染管线分支

2026-12-12 用户授权在 `feat-pipeline-shaders` 合并最新的 `origin/main`，解决冲突并验证，只推送功能分支。用户自行创建 PR。本地与远端 `main` 均不写入。

## 合并提交

`merge(pipeline): 合入主线物理与 NPC 更新并适配独立渲染管线`

第一父提交为 `4dc63338`，第二父提交为 `4c02d794`。一并保留主线正式物理模块、NPC 逻辑、角色和界面资源、许可安装规则，以及功能分支的管线声明、日景和夕照减雾预设。将角色作为声明式输入接入默认 D3D12 管线，保留 Vulkan 的角色着色器和诊断。两个分支的构建依赖、启动选项、资产预检和回归检查需要一同生效。

## 验证与发布范围

核对合并差异及残余冲突标记，检验游戏与 CPU-only 构建、启动参数、管线资源及 NPC 实机绘制。结果见[验证记录](../openspec/changes/feat-pipeline-shaders/verification.md)。推送前复核远端分支，只更新 `origin/feat-pipeline-shaders`，保留主工作区未提交内容和原暂存区。
