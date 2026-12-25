# Build/sign swrail.sys + swrailsvc.exe (ARM64) for our merged SwitchJOY 0.6.0 base.
# Usage: powershell -File src\swrail\build-swrail.ps1 [-OutDir F:\switch-woa\build\swrail-merge-20261222]
param(
  [string]$OutDir = 'F:\switch-woa\build\swrail-merge-20261222'
)
$ErrorActionPreference = 'Stop'
$src = Split-Path -Parent $MyInvocation.MyCommand.Path
$llvm = 'F:\switch-woa\tools\llvm-full\LLVM\bin'
$kits = 'C:\Program Files (x86)\Windows Kits\10'
$v = '10.0.26100.0'
$inc = "$kits\Include\$v"
$kmLib = "$kits\Lib\$v\km\arm64"
$wdfInc = "$kits\Include\wdf\kmdf\1.15"
$wdfLib = "$kits\Lib\wdf\kmdf\arm64\1.15"
$signtool = "$kits\bin\10.0.26100.0\x64\signtool.exe"
$inf2cat = "$kits\bin\10.0.26100.0\x86\Inf2Cat.exe"
$cl = "$llvm\clang-cl.exe"; $ld = "$llvm\lld-link.exe"
$msvcInc = 'F:\switch-woa\msvc-aarch64\crt\include'
$msvcLib = 'F:\switch-woa\msvc-arm64-lib'
$pfx = 'F:\switch-woa\build\cert-wide\wide.pfx'
foreach ($p in @($cl, $ld, "$inc\km\wdm.h", "$wdfInc\wdf.h", "$kmLib\vhfkm.lib", $signtool, $inf2cat, $pfx, "$msvcInc\vcruntime.h", "$msvcLib\libcmt.lib")) {
  if (-not (Test-Path $p)) { throw "missing $p" }
}
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
$objDir = Join-Path $OutDir 'obj'
New-Item -ItemType Directory -Force -Path $objDir | Out-Null

# --- user-mode service ---
$svcObj = Join-Path $objDir 'swrailsvc.obj'
& $cl --target=aarch64-pc-windows-msvc /c /O2 /MT /W4 /WX /GS `
  -Wno-missing-field-initializers -Wno-unused-const-variable -Wno-unused-variable -Wno-unused-function `
  /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 `
  "/imsvc$msvcInc" "/imsvc$inc\ucrt" "/imsvc$inc\um" "/imsvc$inc\shared" `
  "$src\swrailsvc.c" "/Fo$svcObj"
if ($LASTEXITCODE -ne 0) { throw 'compile failed: swrailsvc' }
$svcExe = Join-Path $OutDir 'swrailsvc.exe'
& $ld /nologo /machine:arm64 /subsystem:console /release /opt:ref "/out:$svcExe" $svcObj `
  "/libpath:$msvcLib" "/libpath:$kits\Lib\$v\ucrt\arm64" "/libpath:$kits\Lib\$v\um\arm64" `
  kernel32.lib advapi32.lib cfgmgr32.lib bthprops.lib hid.lib
if ($LASTEXITCODE -ne 0) { throw 'link failed: swrailsvc' }

# --- kernel driver ---
$cflags = @(
  '--target=aarch64-pc-windows-msvc','/c','/kernel','/GS-','/Gy','/Zl','/O2','/W0',
  '/D_ARM64_','/DARM64','/D_WIN64','/DNTDDI_VERSION=0x0A000008','/D_WIN32_WINNT=0x0A00','/DWINVER=0x0A00',
  '/DKMDF_VERSION_MAJOR=1','/DKMDF_VERSION_MINOR=15','/DPOOL_NX_OPTIN=1',
  "/imsvc$inc\km\crt","/imsvc$inc\km","/imsvc$inc\shared","/imsvc$wdfInc","/imsvc$src"
)
$objs = @()
foreach ($f in @("$src\swrail.c", "$src\kmdf_support.c")) {
  $obj = Join-Path $objDir ((Split-Path $f -Leaf) -replace '\.c$','.obj')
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
if ($LASTEXITCODE -ne 0) { throw 'link failed: swrail.sys' }
Copy-Item "$src\swrail.inf" (Join-Path $OutDir 'swrail.inf') -Force
Copy-Item "$src\swrail.cdf" (Join-Path $OutDir 'swrail.cdf') -Force

# --- sign + catalog ---
foreach ($f in @($sys, $svcExe)) {
  & $signtool sign /f $pfx /p switchwoa /fd sha256 $f | Out-Null
  if ($LASTEXITCODE -ne 0) { throw "signtool failed: $f" }
}
& $inf2cat "/driver:$OutDir" '/os:10_VB_ARM64' '/uselocaltime' | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'Inf2Cat failed' }
$cat = Join-Path $OutDir 'swrail.cat'
& $signtool sign /f $pfx /p switchwoa /fd sha256 $cat | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'signtool failed: swrail.cat' }

foreach ($f in @($sys, $svcExe, $cat)) {
  $h = (Get-FileHash $f -Algorithm SHA256).Hash
  "{0} {1} bytes sha256={2}" -f (Split-Path $f -Leaf), (Get-Item $f).Length, $h
}
