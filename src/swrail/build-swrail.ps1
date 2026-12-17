# Build/sign swrail.sys for ARM64 with clang-cl + lld-link (WDK 10.0.26100, KMDF 1.15).
# Usage: powershell -File src\swrail\build-swrail.ps1 [-OutDir F:\switch-woa\build\swrail] [-NoSign]
param(
  [string]$OutDir = 'F:\switch-woa\build\swrail',
  [switch]$NoSign
)
$ErrorActionPreference = 'Stop'
$src = Split-Path -Parent $MyInvocation.MyCommand.Path
$llvm = 'F:\switch-woa\tools\llvm-full\LLVM\bin'
$kits = 'C:\Program Files (x86)\Windows Kits\10'
$inc = "$kits\Include\10.0.26100.0"
$kmLib = "$kits\Lib\10.0.26100.0\km\arm64"
$wdfInc = "$kits\Include\wdf\kmdf\1.15"
$wdfLib = "$kits\Lib\wdf\kmdf\arm64\1.15"
$signtool = "$kits\bin\10.0.26100.0\x64\signtool.exe"
$cl = "$llvm\clang-cl.exe"; $ld = "$llvm\lld-link.exe"
foreach ($p in @($cl, $ld, "$inc\km\wdm.h", "$wdfInc\wdf.h", "$kmLib\vhfkm.lib")) {
  if (-not (Test-Path $p)) { throw "missing $p" }
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$cflags = @(
  '--target=aarch64-pc-windows-msvc','/c','/kernel','/GS-','/Gy','/Zl','/O2','/W0',
  '/D_ARM64_','/DARM64','/D_WIN64','/DNTDDI_VERSION=0x0A000008','/D_WIN32_WINNT=0x0A00','/DWINVER=0x0A00',
  '/DKMDF_VERSION_MAJOR=1','/DKMDF_VERSION_MINOR=15','/DPOOL_NX_OPTIN=1',
  "/imsvc$inc\km\crt","/imsvc$inc\km","/imsvc$inc\shared","/imsvc$wdfInc", "/imsvc$src"
)
$objs = @()
foreach ($f in @("$src\swrail.c", "$src\kmdf_support.c")) {
  $obj = Join-Path $OutDir ((Split-Path $f -Leaf) -replace '\.c$','.obj')
  & $cl @cflags $f "/Fo$obj"
  if ($LASTEXITCODE -ne 0) { throw "compile failed: $f" }
  $objs += $obj
}
$sys = Join-Path $OutDir 'swrail.sys'
& $ld /nologo /driver /subsystem:native,10.0 /machine:arm64 /entry:FxDriverEntry /nodefaultlib /release /opt:ref /opt:icf /tsaware:no `
  /section:.text,ERP /section:.rdata,RP /section:.data,RWP /section:.pdata,RP /section:INIT,ERD `
  "/out:$sys" @objs `
  "$wdfLib\WdfDriverEntry.lib" "$wdfLib\WdfLdr.lib" "$kmLib\ntoskrnl.lib" "$kmLib\hal.lib" "$kmLib\ntstrsafe.lib" `
  "$kmLib\bufferoverflowfastfailk.lib" "$kmLib\vhfkm.lib" "$kmLib\libcntpr.lib"
if ($LASTEXITCODE -ne 0) { throw 'link failed' }
Copy-Item "$src\swrail.inf" (Join-Path $OutDir 'swrail.inf') -Force
Copy-Item "$src\swrail.cdf" (Join-Path $OutDir 'swrail.cdf') -Force
if (-not $NoSign) {
  $pfx = 'F:\switch-woa\build\cert-wide\wide.pfx'
  if (Test-Path $pfx) {
    & $signtool sign /f $pfx /p switchwoa /fd sha256 $sys | Out-Null
  }
}
$h = (Get-FileHash $sys -Algorithm SHA256).Hash
"built $sys ($((Get-Item $sys).Length) bytes) sha256=$h"


