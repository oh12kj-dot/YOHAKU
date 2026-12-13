param([string]$Executable='build/material-text-quality-final/Windows/Yohaku.exe')
$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
$testRoot=Join-Path $workspace ('artifacts/material-text-release/text-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot,"$testRoot/Models" | Out-Null
$testRoot | Set-Content (Join-Path $workspace 'artifacts/material-text-release/text-latest.txt')
$fixture=Join-Path $workspace 'artifacts/av-quality/fixture'
$asset=Get-Content "$fixture/manifest.json" -Raw -Encoding UTF8 | ConvertFrom-Json
Copy-Item -LiteralPath $fixture -Destination "$testRoot/Models/$($asset.id)" -Recurse
foreach($mode in @('YohakuSurfaceTextSmoke','YohakuSurfaceTextReload')){
 $arguments=@("-$mode",'-YohakuSurfaceTextV2',"-YohakuLayoutRoot=$testRoot/Layouts","-YohakuModelRoot=$testRoot/Models",
  "-YohakuCandidateRoot=$testRoot/Candidates","-YohakuTextModelRoot=$testRoot/TextModels",
  "-YohakuTextFixtureRoot=$workspace/artifacts/quality-improvement/text-v2-fixtures",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000',"-abslog=$testRoot/$mode.log")
 New-Item -ItemType Directory -Force -Path "$testRoot/Layouts","$testRoot/Candidates","$testRoot/TextModels" | Out-Null
 $process=Start-Process -FilePath (Join-Path $workspace $Executable) -ArgumentList $arguments -WindowStyle Hidden -PassThru
 if(-not $process.WaitForExit(120000)){throw "Text rendering test timed out; pid $($process.Id) retained"}
 if($process.ExitCode -ne 0){throw "Text rendering test process failed: $($process.ExitCode)"}
 $file=if($mode -eq 'YohakuSurfaceTextSmoke'){'runtime.json'}else{'reload.json'}
 $result=Get-Content "$testRoot/Layouts/$file" -Raw -Encoding UTF8 | ConvertFrom-Json
 if(-not $result.passed){throw "Text test failed: $(($result.checks | Where-Object {$_ -like 'FAIL *'}) -join '; ')"}
 Write-Host "$mode PASS ($($result.checks.Count) checks)"
}
$first=Get-Content "$testRoot/Layouts/runtime.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$second=Get-Content "$testRoot/Layouts/reload.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if($first.scene -ne $second.scene){throw 'Fresh-process reload changed scene'}
Write-Host "Evidence: $testRoot"
