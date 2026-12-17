

## 七、显示适配器的真正门槛（新发现）

`resources.h` 里：

```c
CM_PARTIAL_RESOURCE_DESCRIPTOR Interrupt[2]; /* stall, nonstall */
BOOLEAN PanelAvailable; /* POST range, writable registers and display IRQ. */
```

`resources.c` 里：

```c
Resources->PanelAvailable = interruptCount == 3;
```

**结构体只存 2 个中断，但面板路径要求 3 个**（stall 189 + nonstall 190 + Display A 105）。

所以要启用面板接管，必须改代码：

1. `Interrupt[2]` → `Interrupt[3]`
2. 采集时接受第 3 个中断（GSI 105）
3. 连接该中断的 ISR
4. 合成 Display A（0x54200000/0x4000）与 POST 帧缓冲（0xF5A00000/0x384000）的映射
   （Windows 可能因为它们是保留内存而拒绝分配）

这是一处真正的驱动改动，不是 ACPI 配置能解决的。

## 八、下一步计划

### A. 验证显示驱动能走多远（已部署待测）

卡上已放置 `display.flag`，下次开机会：
1. 安装显示驱动 0.1.0.200
2. 重启设备
3. 记录设备状态与显卡列表

然后读注册表 `Stage` / `ResourceStatus` 就能知道启动到了哪一步。

### B. 实现面板支持（代码改动）

按第七节的 4 步改 `resources.h` / `resources.c` / 中断连接路径。

### C. 选装：重载挂死绕过

照 windows-switch 的做法，在驱动切换期间挂起 Explorer 等 shell 进程。
