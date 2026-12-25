$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$log = Join-Path $here 'install.log'
function Log($m) { ((Get-Date -Format 'HH:mm:ss') + ' ' + $m) | Out-File -Append -Encoding utf8 $log }

if (Test-Path (Join-Path $here 'install.done')) { exit }
'start ' + (Get-Date -Format o) | Out-File -Encoding utf8 $log
$sm = Join-Path $env:SystemRoot 'System32'

# 1) Test signing certificates (drivers are test-signed).
$certDir = Join-Path $here 'certs'
Get-ChildItem $certDir -Filter '*.cer' -ErrorAction SilentlyContinue | ForEach-Object {
    & certutil.exe -addstore -f Root $_.FullName 2>&1 | Out-Null
    & certutil.exe -addstore -f TrustedPublisher $_.FullName 2>&1 | Out-Null
    Log ('cert ' + $_.Name)
}

# 2) ARM64X VC runtime (needed by ARM64EC UMD / x64 apps), then copy the runtime files.
$vc = Join-Path $here 'umd\vc_redist.arm64.exe'
if (Test-Path $vc) {
    $p = Start-Process -FilePath $vc -ArgumentList '/install','/quiet','/norestart' -Wait -PassThru
    Log ('vc_redist exit=' + $p.ExitCode)
}

# 3) UMD / ARM64X forwarder / EC payloads / ICDs / VC runtime files into System32.
$umd = Join-Path $here 'umd'
$copyNames = @(
    'TegraGpuD3DVk.dll', 'TegraGpuD3DVk_arm64.dll', 'TegraGpuD3DVk_arm64ec.dll',
    'libvulkan_nouveau.dll', 'libvulkan_nouveau_ec.dll',
    'vcruntime140.dll', 'vcruntime140_1.dll', 'msvcp140.dll', 'msvcp140_1.dll',
    'msvcp140_2.dll', 'msvcp140_atomic_wait.dll', 'msvcp140_codecvt_ids.dll'
)
foreach ($n in $copyNames) {
    $src = Join-Path $umd $n
    if (Test-Path $src) { Copy-Item $src (Join-Path $sm $n) -Force; Log ('copied ' + $n) }
}

# 3b) Broadcom BCM4356A3 WiFi firmware (switchwifi.sys loads these from System32\drivers\SwitchWOA).
$wifiFw = Join-Path $here 'wifi-fw'
if (Test-Path $wifiFw) {
    $wifiDst = Join-Path $sm 'drivers\SwitchWOA'
    New-Item -ItemType Directory -Path $wifiDst -Force -ErrorAction SilentlyContinue | Out-Null
    Copy-Item (Join-Path $wifiFw '*') $wifiDst -Force -ErrorAction SilentlyContinue
    Log ('wifi firmware copied: ' + ((Get-ChildItem $wifiFw -File | ForEach-Object { $_.Name }) -join ', '))
}

# 4) Driver packages. I2C first so the dependent devices can bind.
if (Test-Path (Join-Path $here 'drivers.offline')) {
    Log 'drivers pre-injected offline; skip pnputil'
} else {
$drvRoot = Join-Path $here 'drivers'
$order = @('tegra210i2c', 'tegra210gpio', 'switchbattery', 'switchfan', 'switchcpu',
           'switchrtc', 'switchsensor', 'switchpwrbtn', 'swhid', 'swrail', 'switchtouch',
           'switchaudio', 'switchbt', 'switchwifi', 'tegragpurender')
function Get-InfVersion($dir) {
    $inf = Get-ChildItem $dir.FullName -Filter '*.inf' -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $inf) { return [version]'0.0.0.0' }
    $line = Select-String -Path $inf.FullName -Pattern '^\s*DriverVer\s*=' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($line) {
        $parts = $line.Line -split ',', 2
        if ($parts.Count -eq 2) {
            $v = $parts[1].Trim() -replace '[^0-9\.]', ''
            try { return [version]$v } catch { }
        }
    }
    return [version]'0.0.0.0'
}
$dirs = @()
foreach ($prefix in $order) {
    $cands = @(Get-ChildItem $drvRoot -Directory -ErrorAction SilentlyContinue | Where-Object { $_.Name -like ($prefix + '.inf*') })
    if ($cands.Count -gt 0) {
        $best = $cands | Sort-Object @{Expression = { Get-InfVersion $_ }; Descending = $true} | Select-Object -First 1
        Log ('driver ' + $prefix + ' -> ' + $best.Name + ' v' + (Get-InfVersion $best))
        $dirs += $best
    }
}
$seen = @{}
foreach ($d in $dirs) {
    if ($seen.ContainsKey($d.FullName)) { continue }
    $seen[$d.FullName] = $true
    $inf = Get-ChildItem $d.FullName -Filter '*.inf' -ErrorAction SilentlyContinue | Select-Object -First 1
    if (-not $inf) { continue }
    # Stage only (no /install): PnP binds on the automatic reboot; avoids pnputil /install
    # hanging on switchbattery during first boot.
    $o = & pnputil.exe /add-driver $inf.FullName 2>&1 | Out-String
    Log ('== ' + $d.Name + ' :: ' + (($o -split "`r?`n") | Where-Object { $_ -match 'Added|added|Installed|error|failed|成功|失败' } | Select-Object -First 2 | ForEach-Object { $_.Trim() }) -join ' | ')
}
}

# 4b) swbatt bridge root device (ROOT\SWBATT). Its AddDevice creates \Device\SwitchBacklight,
# which the KMD needs before it can start the GPU (otherwise Code 43).
$swbattDir = Join-Path $here 'swbatt'
$devcon = Join-Path $here 'tools\devcon.exe'
if ((Test-Path (Join-Path $swbattDir 'swbatt_f.sys')) -and (Test-Path (Join-Path $swbattDir 'swbatt-fix.inf'))) {
    Copy-Item (Join-Path $swbattDir 'swbatt_f.sys') (Join-Path $sm 'drivers\swbatt_f.sys') -Force
    $svcExists = Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\swbatt'
    if ($svcExists) {
        Log 'swbatt service already exists; skip devcon install'
    } elseif (Test-Path $devcon) {
        $o = & $devcon install (Join-Path $swbattDir 'swbatt-fix.inf') 'ROOT\SWBATT' 2>&1 | Out-String
        Log ('swbatt devcon exit=' + $LASTEXITCODE + ' :: ' + (($o -split "`r?`n") | Where-Object { $_.Trim() } | Select-Object -First 4 | ForEach-Object { $_.Trim() }) -join ' | ')
        $o2 = & $devcon rescan 2>&1 | Out-String
        Log ('swbatt rescan :: ' + (($o2 -split "`r?`n") | Where-Object { $_.Trim() } | Select-Object -First 2 | ForEach-Object { $_.Trim() }) -join ' | ')
    } else { Log 'devcon missing; swbatt not installed' }
    Log ('swbatt service present=' + (Test-Path 'HKLM:\SYSTEM\CurrentControlSet\Services\swbatt'))
} else { Log 'swbatt payload missing' }

# 5) Force UserModeDriverName to the System32 ARM64X forwarder (not the DriverStore stub).
$cls = 'HKLM:\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\0000'
if (Test-Path $cls) {
    $val = @("$sm\TegraGpuD3DVk.dll", "$sm\TegraGpuD3DVk.dll", "$sm\TegraGpuD3DVk.dll", "$sm\TegraGpuD3DVk.dll")
    Set-ItemProperty -Path $cls -Name UserModeDriverName -Value $val -Type MultiString -Force -ErrorAction SilentlyContinue
    Log 'UserModeDriverName -> System32\TegraGpuD3DVk.dll'
}

# 6) GPU permanent boot allowance (same as the working machine and the original
# repo flasher/setup script). The shipped KMD is still gated: without
# AllowNativeBoot it returns STATUS_DEVICE_NOT_READY from StartDevice -> Code 43.
$svc = 'HKLM:\SYSTEM\CurrentControlSet\Services\tegragpurender'
if (Test-Path $svc) {
    New-Item -Path (Join-Path $svc 'AllowNativeBoot') -Force -ErrorAction SilentlyContinue | Out-Null
    Log 'AllowNativeBoot key set'
}

# 7) Vulkan ICD registry (harmless for Windows; needed by some apps).
New-Item 'HKLM:\SOFTWARE\Khronos\Vulkan\Drivers' -Force -ErrorAction SilentlyContinue | Out-Null
Set-ItemProperty 'HKLM:\SOFTWARE\Khronos\Vulkan\Drivers' -Name "$sm\libvulkan_nouveau.dll" -Value 0 -Type DWord -Force -ErrorAction SilentlyContinue

# 8) Test signing for the next boot; honor the flasher test-mode option (default on).
if (Test-Path (Join-Path $here 'testmode.off')) {
    & bcdedit.exe /set testsigning off 2>&1 | Out-Null
    & bcdedit.exe /set nointegritychecks off 2>&1 | Out-Null
    Log 'test signing disabled (testmode.off)'
} else {
    & bcdedit.exe /set testsigning on 2>&1 | Out-Null
    & bcdedit.exe /set nointegritychecks on 2>&1 | Out-Null
    Log 'test signing enabled (default)'
}

# 9) Dock hotplug watcher (realtime external display auto-switch).
$osenumSrc = Join-Path $here 'osenum'
$osenumDst = 'C:\Users\Public\osenum'
if (Test-Path $osenumSrc) {
    New-Item -ItemType Directory -Path $osenumDst -Force -ErrorAction SilentlyContinue | Out-Null
    Copy-Item (Join-Path $osenumSrc '*') $osenumDst -Recurse -Force -ErrorAction SilentlyContinue
    Log 'osenum scripts copied to C:\Users\Public\osenum'
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $osenumDst 'install-autodock.ps1') 2>&1 | Out-File -Append -Encoding utf8 $log
    Log 'install-autodock.ps1 run'
    try {
        Start-ScheduledTask -TaskName 'OsEnumAutoDock' -ErrorAction SilentlyContinue
        Log 'OsEnumAutoDock start requested'
    } catch { Log ('OsEnumAutoDock start error: ' + $_.Exception.Message) }
    try {
        $t = Get-ScheduledTask -TaskName 'OsEnumAutoDock' -ErrorAction SilentlyContinue
        if ($t) { Log ('OsEnumAutoDock state=' + $t.State) } else { Log 'OsEnumAutoDock task missing' }
    } catch { }
} else {
    Log 'osenum payload missing'
}

# 10) SwitchCenter control panel (fan/backlight/Joy-Con/battery/quick menu), auto-start at logon.
$scSrc = Join-Path $here 'SwitchCenter'
$scDst = Join-Path $env:SystemDrive 'SwitchWOA\SwitchCenter'
if (Test-Path $scSrc) {
    New-Item -ItemType Directory -Path $scDst -Force -ErrorAction SilentlyContinue | Out-Null
    Copy-Item (Join-Path $scSrc '*') $scDst -Recurse -Force -ErrorAction SilentlyContinue
    Log 'SwitchCenter copied to C:\SwitchWOA\SwitchCenter'
    try {
        $defHive = Join-Path $env:SystemDrive 'Users\Default\NTUSER.DAT'
        if (Test-Path $defHive) {
            & reg.exe load HKLM\SWOA_DEF_USER $defHive 2>&1 | Out-Null
            if ($LASTEXITCODE -eq 0) {
                & reg.exe add 'HKLM\SWOA_DEF_USER\Software\SwitchWOA\SwitchCenter' /v Language /t REG_SZ /d zh /f 2>&1 | Out-Null
                & reg.exe unload HKLM\SWOA_DEF_USER 2>&1 | Out-Null
            }
        }
    } catch { }
    try {
        New-Item -Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run' -Force -ErrorAction SilentlyContinue | Out-Null
        Set-ItemProperty -Path 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Run' -Name 'SwitchCenter' -Value ('"' + (Join-Path $scDst 'SwitchCenter.exe') + '"') -Type String -Force
        Log 'SwitchCenter auto-start registered'
    } catch { Log ('SwitchCenter autostart error: ' + $_.Exception.Message) }
    try {
        $ws = New-Object -ComObject WScript.Shell
        $lnk = $ws.CreateShortcut((Join-Path $env:PUBLIC 'Desktop\Switch 控制中心.lnk'))
        $lnk.TargetPath = Join-Path $scDst 'SwitchCenter.exe'
        $lnk.Arguments = '--open'
        $lnk.WorkingDirectory = $scDst
        $lnk.Save()
        Log 'SwitchCenter desktop shortcut created'
    } catch { Log ('SwitchCenter shortcut error: ' + $_.Exception.Message) }
} else {
    Log 'SwitchCenter payload missing'
}

Log 'done ' + (Get-Date -Format o)
'ok' | Set-Content -Encoding ascii (Join-Path $here 'install.done')
