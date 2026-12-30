## MODIFIED Requirements

### Requirement: Physical input snapshot and ordered pointer events

原有 11 个控制键以及背包、旋转和数字直选键 SHALL 按物理 scancode 映射，不随文本布局改变。非重复短按锁存到一次交接，同轮按放不丢，held 反映当前事实。分支短路不影响锁存消费。鼠标左右键的 held 继续只表示当前按住状态。相对指针事件保持向右、向上为正。滚轮保留方向、浮点增量和顺序，不合并改变逐次裁剪的结果。

app SHALL 提供清空的自有 InputFrame。平台在原 Capture 边界完成键盘事实采样后交换已发布事件容器并填入事实，不保存调用方对象地址。待发布事件独立，交换不清理待发布事件。所有消费者结束后才清空记录并保留容量。记录不借用窗口，Reset 或 Destroy 不改已交接对象。历史须独立保留，显式复用同一对象后不再保持旧内容。输入扩容或采集失败 SHALL 锁存故障、停止有效发布并具名报告，不能以半轮或空输入伪造成功，不承诺零分配。Q02 方案 1 保留上述消费保证。

#### Scenario: M3-T4-A06 keyboard fact queries

- **WHEN** 平台向自有 InputFrame 交接当前键盘事实，或多个消费者查询同一记录
- **THEN** 分开表达当前 held 与本窗口非重复短按 pressed。Down 为二者的只读合并，重复查询不消费锁存。仅在既定交接边界消费一次。app 集中选择普通或场景意图，保留既有玩法的 Down 触发，不直接把平台记录交给 simulation。

#### Scenario: M3-T2-A03 physical short tap

- **WHEN** 受支持的物理键在一次交接前按下又释放，或持续按住并出现自动重复
- **THEN** 短按在下一次交接可见且只消费一次，held 反映当前事实，自动重复不产生新短按。

#### Scenario: M3-T2-A03 A04 ordered pointer and reset

- **WHEN** 连续运动与滚轮交替，执行 Reset 或在 Normal、Hidden、Lock 之间切换
- **THEN** 运动和滚轮按序保留原符号和精度，交给镜头的输入沿用原灵敏度和缩放。重置或切换清除旧锁存和运动，建立首运动基线。获焦后采当前 held，不承诺 Raw Input 校准。

#### Scenario: M3-T4-A06 owned handoff and pending events

- **WHEN** 消费后清记录、Wait 累积后下一次正常发布，或平台 Reset、窗口销毁后仍持有旧记录
- **THEN** 全部消费者完成后才复用，待发布事件和 Wait 首事件不丢失、不双消费，旧自有记录不被改写。多物理子步不重复输入，事件与汇总不双用。

## ADDED Requirements

### Requirement: Ordered inventory input and cursor coordinates

平台 SHALL 在同一份输入记录中按发生次序交付 `I`、`Esc`、`R`、数字键 `1` 至 `9` 的非重复按下以及鼠标移动、按下、释放和滚轮事件。每次鼠标按放都须能还原对应按钮和当时的光标位置，独立于帧末 held。光标绝对位置以客户区左上角为原点，按实际绘制像素表达，向右、向下为正。平台只交付输入事实。

#### Scenario: 同一轮输入中的点击与拖动

- **WHEN** 在一次交接前左键于甲格按下，移动到乙格释放，再在丙格单击右键。最终两个键都已松开
- **THEN** 记录可分别还原甲到乙的按放和丙处的右键按放，事件位置不被帧末位置覆盖。两个 held 均为假。下一次交接不重放这些操作。

#### Scenario: 数字键与滚轮交错

- **WHEN** 同轮依次输入数字键 2、两次各半格的滚轮增量、数字键 1 和该键的自动重复，期间夹有其他窗口的点击
- **THEN** 本窗口交接依次包含 2、两次原始增量和 1。自动重复和其他窗口的点击均不产生额外动作。
