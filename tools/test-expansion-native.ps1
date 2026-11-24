param([string]$Executable='build/windows/Yohaku.exe',[string]$StudyJob='artifacts/local-generation-first',[switch]$Generate,[string]$SecondStudyJob='',[string]$GenerationVariant='27425')
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$nativeExe=[IO.Path]::GetFullPath((Join-Path $workspaceRoot $Executable))
$studyPath=if([IO.Path]::IsPathRooted($StudyJob)){$StudyJob}else{Join-Path $workspaceRoot $StudyJob}
$testRoot=Join-Path $workspaceRoot ('artifacts/expansion-packaged-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot | Out-Null
$testRoot | Set-Content (Join-Path $workspaceRoot 'artifacts/expansion-latest-packaged-root.txt') -Encoding UTF8
$modes=if($Generate){@('YohakuGenerationSmoke')}else{@('YohakuExpansionSmoke','YohakuExpansionReloadSmoke')}
foreach($mode in $modes){
 $startTime=Get-Date
 $nativeArgs=@("-$mode","-YohakuLayoutRoot=$testRoot","-YohakuModelRoot=$testRoot/models","-YohakuCandidateRoot=$testRoot/candidates","-YohakuStudyJob=$studyPath","-YohakuGenerationVariant=$GenerationVariant",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000',"-abslog=$testRoot/$mode.log")
 if($SecondStudyJob){
  $secondPath=if([IO.Path]::IsPathRooted($SecondStudyJob)){$SecondStudyJob}else{Join-Path $workspaceRoot $SecondStudyJob}
  $nativeArgs+="-YohakuSecondStudyJob=$secondPath"
 }
 $testProcess=Start-Process -FilePath $nativeExe -ArgumentList $nativeArgs -WindowStyle Hidden -PassThru
 $limit=if($Generate){1950000}else{120000}
 if(-not $testProcess.WaitForExit($limit)){Stop-Process -Id $testProcess.Id; throw "Native $mode timed out"}
 if($testProcess.ExitCode -ne 0){throw "Native $mode failed: $($testProcess.ExitCode)"}
 $evidenceName=switch($mode){'YohakuExpansionSmoke'{'expansion-runtime.json'}'YohakuExpansionReloadSmoke'{'expansion-restart.json'}default{'generation-runtime.json'}}
 $evidencePath=Join-Path $testRoot $evidenceName
 if(-not(Test-Path $evidencePath) -or (Get-Item $evidencePath).LastWriteTime -lt $startTime){throw 'Missing fresh evidence'}
 $evidence=Get-Content $evidencePath -Raw -Encoding UTF8 | ConvertFrom-Json
 if(-not $evidence.passed){
  $failedChecks=@($evidence.checks|Where-Object {$_ -like 'FAIL *'})
  throw "Native checks failed: $($failedChecks -join '; ') $($evidence.status) Evidence: $evidencePath"
 }
 if($Generate){Write-Host "Native photo generation, placement, persistence and scene preservation PASS"}else{Write-Host "$mode PASS ($($evidence.checks.Count) checks)"}
}
if(-not $Generate){
 $first=Get-Content "$testRoot/expansion-runtime.json" -Raw -Encoding UTF8 | ConvertFrom-Json
 $second=Get-Content "$testRoot/expansion-restart.json" -Raw -Encoding UTF8 | ConvertFrom-Json
 if($first.scene -ne $second.scene){throw 'Restart changed serialized scene'}
}
Write-Host "Evidence: $testRoot"

