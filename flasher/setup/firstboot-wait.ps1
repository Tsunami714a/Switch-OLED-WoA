$log = 'C:\Windows\Setup\Scripts\firstboot-wait.log'
function Log($m){ ((Get-Date -Format 'HH:mm:ss') + ' ' + $m) | Out-File -Append -Encoding utf8 $log }
for($i=0; $i -lt 120; $i++){
    $st = (Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Setup\State' -ErrorAction SilentlyContinue).ImageState
    $o = (Get-ItemProperty 'HKLM:\SYSTEM\Setup' -ErrorAction SilentlyContinue).OOBEInProgress
    if(($i % 6) -eq 0){ Log ("wait oobe ImageState=$st OOBEInProgress=$o") }
    if($o -eq 0 -and ($st -eq 'IMAGE_STATE_COMPLETE' -or [string]::IsNullOrEmpty($st))){ Log 'oobe complete'; exit 0 }
    Start-Sleep -Seconds 5
}
Log 'oobe wait timeout'; exit 2
