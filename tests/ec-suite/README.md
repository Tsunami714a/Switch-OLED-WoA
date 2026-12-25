# ARM64EC 测试套件（x64 进程）

用于验证 Switch OLED WoA 上 **x64 程序经 ARM64EC UMD 使用 Tegra GPU** 的一组测试。所有测试都是 x64 PE（`x86_64-w64-mingw32` 静态链接），在 ARM64 Windows 上以 x64 仿真进程运行，加载 `TegraGpuD3DVk.dll`（ARM64X 转发器）→ `TegraGpuD3DVk_arm64ec.dll`。

## 文件

| 文件 | 说明 |
|---|---|
| `ec-d3d11-suite.cpp` | D3D11 主套件；`all` / `info` / `basic` / `draw` / `texture` / `compute` / `present` / `stress` |
| `ec-d3d9-suite.cpp` | D3D9（legacy9 路径）：适配器、设备、RT 清屏回读、Present |
| `ec-d3d12-suite.cpp` | D3D12 可用性探测（tgd3d 预期不支持） |
| `ec_vs.hlsl` / `ec_vs_vb.hlsl` | 顶点着色器（SV_VertexID / VB+输入布局两版） |
| `ec_ps_solid.hlsl` / `ec_ps_tex.hlsl` | 纯色 / 采样纹理像素着色器 |
| `ec_cs.hlsl` | 计算着色器（RWStructuredBuffer） |
| `ec_*.h` | fxc 预编译的 DXBC 字节数组 |
| `run-ec-suite.ps1` | 在 Switch 会话 1 里依次运行 D3D11/D3D9/D3D12 与 3 个并发 x64 客户端，写 `D:\wp11\ec-suite\all.log` |

## 测试结果（2026-12-26，冷启动后）

| 套件 | 结果 |
|---|---|
| D3D11 | **37 PASS / 0 FAIL**：设备（feature 0xb000）、RT clear/readback、VS/PS 5.0 绘制、纹理 SRV/Sampler、Compute CS 5.0、窗口+SwapChain Present（90 帧/1.53 s ≈ 59 fps）、24 轮资源压力 |
| D3D9 | **10 PASS / 0 FAIL**：适配器 `TegraGpuD3DVk.dll`、HAL 设备、64×64 RT Clear、`GetRenderTargetData` 回读（BGRA=191,128,64,255）、Present |
| D3D12 | **不支持（预期）**：`D3D12CreateDevice hr=0x887a0004`；tgd3d 目前只做 D3D11 + legacy D3D9 |
| 多客户端 | 3 个 x64 进程并发 stress，全部 PASS；DWM 稳定，无 Application Error |

原始日志见 `notes/ec-suite-20261226.log`。

## 构建

在宿主机用 llvm-mingw x64 编译（示例）：

```powershell
$mg = 'F:\switch-woa\tools\llvm-mingw-20261117-ucrt-x86_64\bin'
& "$mg\x86_64-w64-mingw32-clang++.exe" -O2 -static -o ec-d3d11-suite.exe ec-d3d11-suite.cpp -ld3d11 -ldxgi -lpsapi -luser32 -lgdi32
& "$mg\x86_64-w64-mingw32-clang++.exe" -O2 -static -o ec-d3d9-suite.exe  ec-d3d9-suite.cpp  -ld3d9 -luser32 -lgdi32
& "$mg\x86_64-w64-mingw32-clang++.exe" -O2 -static -o ec-d3d12-suite.exe ec-d3d12-suite.cpp -ld3d12 -ldxgi
```

着色器用 Windows SDK 的 `fxc.exe` 预编译为头文件（`ec_*.h` 已提交，重编译需要 filenames/`/Vn` 对应）。

## 在 Switch 上运行

把 3 个 exe + `run-ec-suite.ps1` 放到 `C:\Users\Public\ec-suite\`，用 session 1 的计划任务执行 `run-ec-suite.ps1`；日志写 `D:\wp11\ec-suite\all.log`。需要先装好 ARM64EC 测试环境（ARM64X 转发器、两个 UMD、两个 ICD、ARM64X VC 运行库）。
