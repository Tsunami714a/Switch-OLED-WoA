$ErrorActionPreference='Continue'
$py = if ($env:SWITCHWOA_PYTHON) { $env:SWITCHWOA_PYTHON } else { 'python.exe' }
$inc = 'C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0'
$llvm = 'F:\switch-woa\tools\llvm-full\LLVM\bin'
$mingw = 'F:\switch-woa\tools\llvm-mingw-20261117-ucrt-x86_64\bin'
$git = 'F:\switch-woa\tools\PortableGit\cmd'
$sdktools = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64'
$env:PATH = "$llvm;$mingw;$git;$sdktools;" + $env:PATH
$env:GIT_CONFIG_COUNT = '1'
$env:GIT_CONFIG_KEY_0 = 'safe.directory'
$env:GIT_CONFIG_VALUE_0 = 'F:/switch-woa/repos/mesa-switch-woa-b3910'
Set-Location 'F:\switch-woa\repos\mesa-switch-woa-b3910'
$fw = 'F:\switch-woa\firmware\all'
$out = 'F:\switch-woa\build\kmd-dock-39.30'
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
& $py tegra-x1-wddm\tools\build.py --wdk-include $inc --sdk-include $inc --out $out --display --native-test-version 227 --cc "$mingw\clang.exe" --gr-firmware $fw --acr-firmware $fw *> 'F:\switch-woa\build\v266-dock-build3930.log'
"build rc=$LASTEXITCODE"
$sys = Join-Path $out 'kit\tegragpurender\tegragpurender.sys'
if (Test-Path $sys) {
  & "$sdktools\signtool.exe" sign /f 'F:\switch-woa\build\cert-wide\wide.pfx' /p switchwoa /fd sha256 $sys *>> 'F:\switch-woa\build\v266-dock-build3930.log'
  "signed=" + (Get-AuthenticodeSignature $sys).Status + " size=" + (Get-Item $sys).Length
  "sha256=" + (Get-FileHash $sys -Algorithm SHA256).Hash
} else { 'BUILD FAILED: no sys' }



















