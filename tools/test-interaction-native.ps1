param([string]$Executable='build/windows/Yohaku.exe',[switch]$Visual)
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$nativeExe=Join-Path $workspaceRoot $Executable
$testRoot=Join-Path $workspaceRoot ('artifacts/sims-interaction-packaged-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot|Out-Null
$testRoot|Set-Content (Join-Path $workspaceRoot 'artifacts/sims-interaction-packaged-root.txt')
$started=Get-Date
$visualArgs=@()
if($Visual){$visualArgs+= '-YohakuBuildVisual'}
$p=Start-Process -FilePath $nativeExe -ArgumentList ($visualArgs+@('-YohakuInteractionSmoke',"-YohakuLayoutRoot=$testRoot","-YohakuCandidateRoot=$testRoot/candidates",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000',"-abslog=$testRoot/runtime.log")) -WindowStyle Hidden -PassThru
if(-not $p.WaitForExit(120000)){throw 'Interaction smoke timed out'}
$evidencePath=Join-Path $testRoot 'interaction.json'
if($p.ExitCode -ne 0 -or -not(Test-Path $evidencePath) -or (Get-Item $evidencePath).LastWriteTime -lt $started){throw 'Missing fresh interaction evidence'}
$e=Get-Content $evidencePath -Raw|ConvertFrom-Json
if(-not $e.passed){throw "Interaction checks failed: $(@($e.checks|Where-Object {$_ -like 'FAIL*'}) -join '; ')"}
Write-Host "Interaction PASS ($($e.checks.Count) checks): $testRoot"
