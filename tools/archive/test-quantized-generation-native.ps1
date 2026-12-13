param([ValidateSet('av','psf','lindt','usm')][string]$Product='av',[string]$Executable='build/quantized-photo/Windows/Yohaku.exe',[int]$MaxFps=0,[switch]$Background,[string]$CandidateId='',[switch]$AllowSingle,[string]$CaseLabel='')
$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
$caseRoot=Join-Path $workspace ('artifacts/quantized-photo/native-'+$Product)
if($CaseLabel){$caseRoot=Join-Path $workspace ('artifacts/'+$CaseLabel+'/native-'+$Product)}
$layouts=Join-Path $caseRoot 'Layouts'
$candidates=Join-Path $caseRoot 'Candidates'
New-Item -ItemType Directory -Force $layouts,$candidates|Out-Null
if(-not(Test-Path (Join-Path $layouts 'current.yohaku.json'))){Copy-Item -LiteralPath (Join-Path $workspace 'artifacts/multiview/gui/current.yohaku.json') -Destination (Join-Path $layouts 'current.yohaku.json')}
$spec=@{av=@('105853','329229','16357');psf=@('106294','326211','27425');lindt=@('119617','896328','28365');usm=@('106700','338316','featured-rank:653:7863')}[$Product]
$nativeArgs=@('-YohakuGenerationSmoke',"-YohakuLayoutRoot=$layouts","-YohakuCandidateRoot=$candidates",('-YohakuModelRoot='+ (Join-Path $workspace 'artifacts/multiview/native-models-release')),
 ('-YohakuGenerationProductUrl=https://flymee.jp/product/'+$spec[0]+'/?pi_id='+$spec[1]),('-YohakuGenerationVariant='+$spec[2]),'-windowed','-ResX=2400','-ResY=1500','-unattended',"-abslog=$caseRoot/runtime.log")
if($Product -eq 'lindt' -and -not $AllowSingle){$nativeArgs+='-YohakuGenerationExpectedFailure'}
if($MaxFps -gt 0){$nativeArgs+=('-ExecCmds="t.MaxFPS '+$MaxFps+'"')}
if($Background){$nativeArgs+='-YohakuGenerationBackgroundSmoke'}
if($CandidateId){$nativeArgs+=('-YohakuGenerationCandidate='+[guid]::Parse($CandidateId).ToString('D'))}
$started=Get-Date
$process=Start-Process -FilePath (Join-Path $workspace $Executable) -ArgumentList $nativeArgs -WindowStyle Hidden -PassThru
$samples=[System.Collections.Generic.List[object]]::new()
while(-not $process.WaitForExit(1000)){
 $gpu=& nvidia-smi --query-gpu=memory.used,memory.free,utilization.gpu --format=csv,noheader,nounits
 $servers=@(Get-Process llama-server -ErrorAction SilentlyContinue)
 $samples.Add([pscustomobject]@{utc=[DateTime]::UtcNow.ToString('o');gpu=$gpu;serverPids=@($servers.Id);serverRamBytes=($servers|Measure-Object WorkingSet64 -Sum).Sum})
 if(((Get-Date)-$started).TotalSeconds -gt 900){throw 'Isolated generation test exceeded 15 minutes; inspect the live process before changing anything.'}
}
$samples|ConvertTo-Json -Depth 4|Set-Content (Join-Path $caseRoot 'gpu-samples.json') -Encoding utf8
$evidencePath=Join-Path $layouts 'generation-runtime.json'
if(-not(Test-Path $evidencePath) -or (Get-Item $evidencePath).LastWriteTime -lt $started){throw 'Missing fresh generation evidence'}
$evidence=Get-Content $evidencePath -Raw|ConvertFrom-Json
if($process.ExitCode -ne 0 -or -not $evidence.passed -or -not $evidence.generationPreservedScene){throw ('Native generation failed: '+$evidence.status)}
[pscustomobject]@{product=$Product;seconds=((Get-Date)-$started).TotalSeconds;passed=$true;status=$evidence.status;expectedMissingViews=($Product -eq 'lindt' -and -not $AllowSingle)}|ConvertTo-Json|Set-Content (Join-Path $caseRoot 'summary.json') -Encoding utf8
Write-Host ('PASS: '+$Product+' native generation outcome, scene preservation and isolated placement/save')
