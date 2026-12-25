# Rebuild the ARM64 (non-EC) tgd3d UMD (TegraGpuD3DVk.dll) for mesa-switch-woa.
# Run with:
#   powershell -NoProfile -ExecutionPolicy Bypass -File F:\switch-woa\mesa-build\build-tgd3d-arm64.ps1
param([string]$BuildDir = 'F:\switch-woa\build\tgd3d-arm64-3930')

$ErrorActionPreference = 'Stop'
$src = 'F:\switch-woa\repos\mesa-switch-woa'
$cross = 'F:\switch-woa\mesa-build\arm64-windows-f.txt'
$py = if ($env:SWITCHWOA_PYTHON) { $env:SWITCHWOA_PYTHON } else { 'python.exe' }
$mingw = 'F:\switch-woa\tools\llvm-mingw-20261117-ucrt-x86_64\bin'
$llvm = 'F:\switch-woa\tools\llvm-full\LLVM\bin'
$pys = if ($env:SWITCHWOA_PYTHON_SCRIPTS) { $env:SWITCHWOA_PYTHON_SCRIPTS } else { Join-Path $env:APPDATA 'Python\Python312\Scripts' }
$ninja = "$pys\ninja.exe"
$sdktools = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64'

$env:INCLUDE = 'F:\switch-woa\msvc-aarch64\sdk\include\ucrt;F:\switch-woa\msvc-aarch64\sdk\include\shared;F:\switch-woa\msvc-aarch64\sdk\include\um;F:\switch-woa\msvc-aarch64\crt\include'
$env:LIB = 'F:\switch-woa\msvc-aarch64\crt\lib\aarch64;F:\switch-woa\msvc-aarch64\sdk\lib\ucrt\aarch64;F:\switch-woa\msvc-aarch64\sdk\lib\um\aarch64'
$env:PATH = "$mingw;$llvm;$pys;$sdktools;" + $env:PATH
$env:CC = "$mingw\clang.exe"
$env:CXX = "$mingw\clang++.exe"

$configured = Test-Path "$BuildDir\build.ninja"
if ($configured) {
    & $py -m mesonbuild.mesonmain setup --reconfigure $BuildDir $src --cross-file $cross -Ddxbc-spirv:enable_sm3=true
} else {
    & $py -m mesonbuild.mesonmain setup $BuildDir $src --cross-file $cross --buildtype=release `
        -Dplatforms=windows -Dvulkan-drivers= -Dgallium-drivers= -Dtgd3d=enabled `
        -Dglx=disabled -Degl=disabled -Dgbm=disabled -Dllvm=disabled -Dbuild-tests=false `
        -Dvideo-codecs= -Dvalgrind=disabled -Dlibunwind=disabled -Dgles1=disabled -Dgles2=disabled `
        -Dopengl=false -Dshader-cache=enabled -Dzlib=disabled -Dzstd=disabled -Dexpat=disabled `
        -Ddxbc-spirv:enable_sm3=true
}
if ($LASTEXITCODE -ne 0) { throw "meson setup failed: $LASTEXITCODE" }

& $ninja -C $BuildDir
if ($LASTEXITCODE -ne 0) { throw "ninja failed: $LASTEXITCODE" }

$out = Join-Path $BuildDir 'src\nouveau\tgd3d\TegraGpuD3DVk.dll'
if (!(Test-Path $out)) { throw "no output: $out" }
$item = Get-Item $out
"unsigned: $($item.FullName)  $($item.Length) bytes  SHA256=$((Get-FileHash $out -Algorithm SHA256).Hash)"
& "$sdktools\signtool.exe" sign /f 'F:\switch-woa\build\cert-wide\wide.pfx' /p switchwoa /fd sha256 $out
if ($LASTEXITCODE -ne 0) { throw "sign failed: $LASTEXITCODE" }
$item = Get-Item $out
"built: $($item.FullName)  $($item.Length) bytes  SHA256=$((Get-FileHash $out -Algorithm SHA256).Hash)"
