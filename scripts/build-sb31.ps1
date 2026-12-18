$ErrorActionPreference = 'Stop'
$llvm = 'F:\switch-woa\tools\llvm-full\LLVM\bin'
$cl = "$llvm\clang-cl.exe"
$ld = "$llvm\lld-link.exe"
$kits = 'C:\Program Files (x86)\Windows Kits\10'
$wdk = '10.0.26100.0'
$inc = "$kits\Include\$wdk"
$km = "$kits\Lib\$wdk\km\arm64"
$kmdfInc = "$kits\Include\wdf\kmdf\1.15"
$kmdfLib = "$kits\Lib\wdf\kmdf\arm64\1.15"
$sdk = "$kits\bin\10.0.26100.0\x64"
$inf2cat = "$kits\bin\10.0.26100.0\x86\Inf2Cat.exe"
$out = 'F:\switch-woa\build\switchbatt-31-pkg'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force $out | Out-Null

& python 'F:\switch-woa\build\patch-sb31.py'
if ($LASTEXITCODE -ne 0) { throw "patch-sb31 failed rc=$LASTEXITCODE" }

$cflags = @(
  '--target=aarch64-pc-windows-msvc', '/c', '/kernel', '/GS-', '/Gy', '/Zl', '/O2', '/W0',
  '-Wno-unused-parameter', '-Wno-microsoft-anon-tag', '-Wno-ignored-pragma-intrinsic',
  '-Wno-pragma-pack', '-Wno-invalid-token-paste', '-Wno-unknown-pragmas', '-Wno-ignored-attributes', '-Wno-nonportable-include-path',
  '/D_ARM64_', '/DARM64', '/D_WIN64', '/DNTDDI_VERSION=0x0A000008', '/D_WIN32_WINNT=0x0A00', '/DWINVER=0x0A00',
  '/DKMDF_VERSION_MAJOR=1', '/DKMDF_VERSION_MINOR=15', '/DPOOL_NX_OPTIN=1',
  "/imsvc$inc\km\crt", "/imsvc$inc\km", "/imsvc$inc\shared", "/imsvc$kmdfInc"
)
& $cl @cflags "$out\switchbattery.c" "/Fo$out\switchbattery.obj" 2>&1 | Tee-Object "$out\build-out.txt"
if ($LASTEXITCODE -ne 0) { throw "compile failed rc=$LASTEXITCODE" }

$libs = @(
  "$kmdfLib\WdfDriverEntry.lib", "$kmdfLib\WdfLdr.lib",
  "$km\ntoskrnl.lib", "$km\hal.lib", "$km\ntstrsafe.lib", "$km\bufferoverflowfastfailk.lib", "$km\battc.lib"
)
& $ld /nologo /driver /subsystem:native,10.0 /machine:arm64 /entry:FxDriverEntry `
  /nodefaultlib /release /opt:ref /opt:icf /tsaware:no `
  /section:.text,ERP /section:.rdata,RP /section:.data,RWP /section:.pdata,RP /section:INIT,ERD `
  "/out:$out\switchbattery.sys" "$out\switchbattery.obj" @libs 2>&1 | Tee-Object "$out\build-link.txt"
if ($LASTEXITCODE -ne 0) { throw "link failed rc=$LASTEXITCODE" }

& "$sdk\signtool.exe" sign /f 'F:\switch-woa\build\cert-wide\wide.pfx' /p switchwoa /fd sha256 "$out\switchbattery.sys" 2>&1 | Tee-Object "$out\sign-sys.txt"
if ($LASTEXITCODE -ne 0) { throw "signtool sys failed rc=$LASTEXITCODE" }
Push-Location $out
& $inf2cat "/driver:$out" '/os:10_VB_ARM64' 2>&1 | Tee-Object "$out\inf2cat.txt"
Pop-Location
if ($LASTEXITCODE -ne 0) { throw "inf2cat failed rc=$LASTEXITCODE" }
Get-ChildItem $out -Filter *.cat | ForEach-Object {
  & "$sdk\signtool.exe" sign /f 'F:\switch-woa\build\cert-wide\wide.pfx' /p switchwoa /fd sha256 $_.FullName 2>&1 | Tee-Object "$out\sign-cat.txt"
  if ($LASTEXITCODE -ne 0) { throw "signtool cat failed rc=$LASTEXITCODE" }
}
$sys = "$out\switchbattery.sys"
"size=" + (Get-Item $sys).Length
"sha256=" + (Get-FileHash $sys -Algorithm SHA256).Hash
