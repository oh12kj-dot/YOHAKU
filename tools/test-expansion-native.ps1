param([string]$Executable='build/windows/Yohaku.exe',[string]$StudyJob='artifacts/local-generation-first',[switch]$Generate,[string]$SecondStudyJob='',[string]$GenerationVariant='27425')
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$nativeExe=[IO.Path]::GetFullPath((Join-Path $workspaceRoot $Executable))
$studyPath=if([IO.Path]::IsPathRooted($StudyJob)){$StudyJob}else{Join-Path $workspaceRoot $StudyJob}
. (Join-Path $PSScriptRoot 'native-inventory.ps1')
$testRoot=New-YohakuTestRoot 'expansion-packaged'
New-Item -ItemType Directory -Path $testRoot | Out-Null
$testRoot | Set-Content (Join-Path $workspaceRoot 'artifacts/expansion-latest-packaged-root.txt') -Encoding UTF8
$modes=if($Generate){@('YohakuGenerationSmoke')}else{@('YohakuExpansionSmoke','YohakuExpansionReloadSmoke')}
foreach($mode in $modes){
 $nativeArgs=@("-$mode","-YohakuLayoutRoot=$testRoot","-YohakuModelRoot=$testRoot/models","-YohakuCandidateRoot=$testRoot/candidates","-YohakuStudyJob=$studyPath","-YohakuGenerationVariant=$GenerationVariant")+(Get-YohakuWindowArgs "$testRoot/$mode.log")
 if($SecondStudyJob){
  $secondPath=if([IO.Path]::IsPathRooted($SecondStudyJob)){$SecondStudyJob}else{Join-Path $workspaceRoot $SecondStudyJob}
  $nativeArgs+="-YohakuSecondStudyJob=$secondPath"
 }
 $evidenceName=switch($mode){'YohakuExpansionSmoke'{'expansion-runtime.json'}'YohakuExpansionReloadSmoke'{'expansion-restart.json'}default{'generation-runtime.json'}}
 $evidencePath=Join-Path $testRoot $evidenceName
 $limit=if($Generate){1950000}else{120000}
 $evidence=Invoke-YohakuSmoke $nativeExe $nativeArgs $evidencePath -TimeoutMs $limit -ValidateEvidence {
  param($e)
  if(-not $e.passed){
   $failedChecks=@($e.checks|Where-Object {$_ -like 'FAIL *'})
   throw "Native checks failed: $($failedChecks -join '; ') $($e.status) Evidence: $evidencePath"
  }
 }
 if($Generate){Write-Host "Native photo generation, placement, persistence and scene preservation PASS"}else{Write-Host "$mode PASS ($($evidence.checks.Count) checks)"}
}
if(-not $Generate){
 $first=Get-Content "$testRoot/expansion-runtime.json" -Raw -Encoding UTF8 | ConvertFrom-Json
 $second=Get-Content "$testRoot/expansion-restart.json" -Raw -Encoding UTF8 | ConvertFrom-Json
 if($first.scene -ne $second.scene){throw 'Restart changed serialized scene'}
}
Write-Host "Evidence: $testRoot"

