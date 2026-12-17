$out='F:\switch-woa\build\deploy-build21.txt'
Set-Content $out 'start'
$src='F:\switch-woa\build\kmd-dock-21\kit\tegragpurender\tegragpurender.sys'
$dst='H:\Windows\System32\drivers\tegragpurender_v226.sys'
$bak='F:\switch-woa\backup\card-20261217-0510\drivers\tegragpurender_v226-build20.sys'
try { Copy-Item $dst $bak -Force -ErrorAction Stop; Add-Content $out ('backup ok ' + (Get-FileHash $bak -Algorithm SHA256).Hash.Substring(0,16)) } catch { Add-Content $out ('backup failed: ' + $_.Exception.Message) }
try { Copy-Item $src $dst -Force -ErrorAction Stop; Add-Content $out 'copy ok' } catch { Add-Content $out ('copy failed: ' + $_.Exception.Message) }
try { $s=Get-AuthenticodeSignature $dst; Add-Content $out ("sig=" + $s.Status + " signer=" + $s.SignerCertificate.Subject) } catch { Add-Content $out ('sig err: ' + $_.Exception.Message) }
try { $i=Get-Item $dst; Add-Content $out ("dst size={0} hash={1}" -f $i.Length,(Get-FileHash $dst -Algorithm SHA256).Hash.Substring(0,16)) } catch { Add-Content $out 'hash err' }
try { if(Test-Path 'H:\swagent\step.log'){ Move-Item 'H:\swagent\step.log' 'H:\swagent\step-prefix.log' -Force; Add-Content $out 'renamed old step.log' } } catch { Add-Content $out ('rename failed: ' + $_.Exception.Message) }
