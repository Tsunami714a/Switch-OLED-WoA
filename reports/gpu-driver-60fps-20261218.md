# GPU 驱动与 60FPS 桌面（重点）

> **更新（2026-12-19）**：本报告是 2026-12-18 的 60FPS 快照（当时 KMD build37，build38 尚未加载）；当前运行 KMD 39.30 + ARM64 UMD `56143129…`，外接 1920×1080@60Hz 已可用。历史数据保留。

**结论：本机 GPU 使用的是我们自己的驱动栈，桌面 60 FPS 运行；不是 Microsoft Basic Display / WARP 回退。**

## 当前 GPU 驱动栈（2026-12-18 实机核实）

| 项 | 值 |
|---|---|
| 设备 | `ACPI\SWOA0F01\0` → `Tegra X1 (GM20B) .212 2bc528718d3a`，Status **OK / Started** |
| KMD 服务 | `tegragpurender`（KERNEL_DRIVER）**RUNNING** |
| 驱动版本 / INF | **0.1.0.213**，`oem26.inf`，DriverDate 2026-11-30 |
| 当前内核镜像 | `C:\Windows\System32\drivers\tegragpurender_v232.sys`，**build37/v232**，SHA-256 `E70078AB...`，424,352 B |
| DriverStore 配套 | `tegragpurender.sys` + **`tegragpuno3d.dll`**（`tegragpurender.inf_arm64_*`） |
| KMD 状态 | `HardwareStatus=0`、`HardwareStage=0x13a` |
| GPU 时钟/电压 | `BootGpuTargetKhz=729600`、`BootGpuMeasuredKhz=729600`、`BootGpuRailUv=0xc3500` |
| 面板 | `PanelBootW=720`、`PanelBootH=1280`，`PanelBootPitch=2880` |
| 桌面帧率 | **60 FPS 桌面**（60 Hz VSync；桌面合成/D3D11 硬件设备可用） |

> KMD 来源：`ruje0504-2/mesa-switch-woa`（Mesa Switch for Windows ARM64）本地 `build25-dock`；详见 `DRIVER_SOURCES.md`。
> 当前加载的是 **build37/v232**；含 dock 显示修复的 **build38（`BF6CC706`）尚未加载**，仍为 pending/未验证。

## 60FPS 桌面证据

- 早期 GPU 桌面里程碑（`docs/突破_GPU桌面流畅_20261201.md`）：GPU 接管桌面合成，实测“很流畅很丝滑”，D3D11 硬件设备可用（`D3D11CreateDevice(hw)=0`、FL 11_0、Clear 回读正确）。
- 当前设备枚举为 `Tegra X1 (GM20B)`、驱动版本 `0.1.0.213`，不是 Microsoft Basic Display；`tegragpurender` RUNNING，`HardwareStatus=0`。
- 桌面/合成当前以 **60 FPS（60 Hz VSync）** 运行；性能排查时 GPU Engine 0%、DWM 0% 也说明桌面不是渲染瓶颈（瓶颈是此前被 Defender/WU 占满的 CPU，已精简并降至 12%）。
- 刷新率/VSync 由 KMD 的 60Hz 定时器（`DxgkCbNotifyInterrupt`）与面板时序提供。

## 需要区分的历史/其他组件

- 2026-12-01 的《突破：GPU 桌面达到日用流畅》记录的是当时机器上的 `tegragpuw1.sys` + `TegraGpuD3DVk.dll` + `libvulkan_nouveau.dll`；当前机器已切到 `tegragpurender_v232.sys` + `tegragpuno3d.dll` 这一套。
- `tgd3d` / NVK 属于 `mesa-switch-woa` 的 UMD/Vulkan 组件；当前机器 DriverStore 为 `tegragpuno3d.dll`，未在 System32/DriverStore 找到独立的 `tgd3d`/`nvk` 文件（DWM 加载 `d3d11.dll`）。
- 本仓库 `src/mesa-switch-woa/tegra-x1-wddm/` 为 KMD 源码；`tgd3d`/NVK 未包含，见 `DRIVER_SOURCES.md`。

## 结论

- GPU：**我们自己的 KMD（`tegragpurender`）+ 配套 UMD（`tegragpuno3d.dll`）**，不是 Microsoft Basic Display。
- 桌面：**60 FPS** 正常运行。
- 与底座（Dock）问题相互独立：dock 显示 target 激活失败是 KMD 推荐/WDDM 拓扑问题，不是 GPU 桌面驱动/60FPS 的问题；build38 还未加载。
