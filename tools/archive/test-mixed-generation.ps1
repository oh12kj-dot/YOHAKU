param([string]$Executable='build/material-text-quality-final/Windows/Yohaku.exe')
$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
$testRoot=Join-Path $workspace ('artifacts/material-text-release/mixed-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot | Out-Null
$testRoot | Set-Content (Join-Path $workspace 'artifacts/material-text-release/mixed-latest.txt')
$arguments=@('-YohakuQueueSmoke',"-YohakuLayoutRoot=$testRoot/Layouts","-YohakuModelRoot=$testRoot/Models",
 "-YohakuCandidateRoot=$testRoot/Candidates","-YohakuTextModelRoot=$testRoot/TextModels",
 "-YohakuQueueInput=$workspace/artifacts/quality-improvement/mixed-queue-input.json",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000',"-abslog=$testRoot/runtime.log")
New-Item -ItemType Directory -Path "$testRoot/Layouts","$testRoot/Models","$testRoot/Candidates","$testRoot/TextModels" | Out-Null
$process=Start-Process -FilePath (Join-Path $workspace $Executable) -ArgumentList $arguments -WindowStyle Hidden -PassThru
$deadline=(Get-Date).AddMinutes(24)
while(-not $process.WaitForExit(1000)){if((Get-Date) -gt $deadline){throw "Mixed queue timeout; process $($process.Id) retained for diagnosis"}}
if($process.ExitCode -ne 0){throw "Mixed queue process failed: $($process.ExitCode)"}
$evidence=Get-Content "$testRoot/Layouts/queue-runtime.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if(-not $evidence.passed){throw "Mixed queue checks failed; evidence $testRoot"}
Write-Host "Mixed product/text FIFO, cancellation, failure continuation, immutable prompts and scene preservation PASS. Evidence: $testRoot"
