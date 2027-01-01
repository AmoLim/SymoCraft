---
tags:
  - area/spec
---

# Fix1 验证记录

本 change 仍暂停，本次记录归属调整未恢复任务、执行新测试或关闭问题。已有窄修补及诊断只为部分交付，实际范围见 [原计划](tasks.md) 和 [设计中的历史结果边界](design.md)。
M3-I1 间歇替换失败、M3-I2 诊断完整性仍未关闭；T2 节点批准不推定它们通过，批准仅见 [全局索引](https://github.com/AmoLim/SymoCraft/blob/7738ac840bd0dabc54257d3e0cb2f2595a46dead/docs/verification/VERIFICATION.md#关键节点)。[问题来源](https://github.com/AmoLim/SymoCraft/blob/7738ac840bd0dabc54257d3e0cb2f2595a46dead/docs/issue/issues.md)及 [S5 历史日志导航](https://github.com/AmoLim/SymoCraft/blob/7738ac840bd0dabc54257d3e0cb2f2595a46dead/docs/verification/VERIFICATION.md#s5-历史日志导航)保留实际失败、禁用和点时成绩，不以当前文档整理冒称重测。

[S5 原索引](https://github.com/AmoLim/SymoCraft/blob/7738ac840bd0dabc54257d3e0cb2f2595a46dead/docs/verification/archive/milestone-evidence-20261011.7z)记录的是点时身份和旧执行路径，不重写其中的路径、结果或批准状态。全局索引的 S5 表是当前日志导航位置；原目录均为 `out/m3-t2/s5/`，完整大小和 SHA256 仍以原索引对应字段为准。
2026-10-11 离线逐项核对全局索引所列18份日志，当前文件大小及 SHA256 均与原索引相符；没有重新构建或执行测试。Debug 失败、禁用用例和 Release 点时通过仍保留原义，不关闭发布风险。其余内嵌源码、运行包、探针结果及其他历史路径未由这18项核对证明完整；关联问题见 [M3-I3](https://github.com/AmoLim/SymoCraft/blob/7738ac840bd0dabc54257d3e0cb2f2595a46dead/docs/issue/issues.md#m3-i3)。

后续获明确恢复授权后，结果只更新本页，不按 F/V 子项另建验证报告。默认无附件，无特别要求不附原始数据；已确认的真实失败时间线、捕获及验收留存要求按 [治理规则](https://github.com/AmoLim/SymoCraft/blob/7738ac840bd0dabc54257d3e0cb2f2595a46dead/docs/DOCUMENTATION_MAP.md#每个-change-一份验证记录) 作为具名例外。旧冻结材料及暂停现场不动，本页不增添新的实际验证结论。


## 2026-11-03 因能力退役取消计划并归档

用户明确选择“确认，取消计划并归档，不合并规格”。本 change 已通过项目入口以 `archive m3-t2-publication-fix1 --skip-specs --yes --json` 归档，规格未合并；规划材料完整不代表功能完成，任务仍为1/15，14项未完成勾选保持。原暂停/诊断/失败文字为历史点时状态，不再构成活动修复计划。根因未定位、M3-I1/M3-I2 的历史失败与诊断缺口、1175/1176/1177 及 V01–V07 未完成结论不改判修复或通过；取消计划不新增采样、追踪或管理员工具授权。

Files::Publish 的实际移除和新 N1 验证归 [当前退役 change](../2026-12-28-integrate-renderdoc-tracy/verification.md#2026-11-03-publish-追加退役范围与准确清单)。旧 `test/experimental/publication-fix1/`、`test/support/publication_diagnostics.h`、失败日志/运行包、冻结证据和旧缓存保留原字节；不为归档复活 benchmark 或删除诊断现场。移动时核对6份原文件大小/SHA256一致，之后只调整本归档的相对导航及本次状态说明，未改历史命令、结果、F/V 勾选或元数据。若将来重新需要文件发布能力，须独立提出设计、授权与验证。
