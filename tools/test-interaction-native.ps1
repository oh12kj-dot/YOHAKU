param([string]$Executable='build/windows/Yohaku.exe',[switch]$Visual,[string]$DeletionTextFixture,[string]$DeletionUrlFixture)
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$nativeExe=Join-Path $workspaceRoot $Executable
. (Join-Path $PSScriptRoot 'native-inventory.ps1')
$testRoot=New-YohakuTestRoot 'sims-interaction-packaged'
$started=Get-Date
$visualArgs=@()
if($Visual){$visualArgs+= '-YohakuBuildVisual'}
$deletionArgs=@("-YohakuTextModelRoot=`"$testRoot/text`"","-YohakuModelRoot=`"$testRoot/models`"")
if($DeletionTextFixture -or $DeletionUrlFixture){
 if(-not $DeletionTextFixture -or -not $DeletionUrlFixture){throw 'Specify both model deletion fixtures'}
 if(-not(Test-Path -LiteralPath $DeletionTextFixture -PathType Leaf) -or -not(Test-Path -LiteralPath $DeletionUrlFixture -PathType Container)){
  throw 'Specify a text model JSON file and a generated URL model directory'
 }
 New-Item -ItemType Directory -Path "$testRoot/text","$testRoot/models"|Out-Null
 Copy-Item -LiteralPath $DeletionTextFixture -Destination "$testRoot/text"
 Copy-Item -LiteralPath $DeletionUrlFixture -Destination "$testRoot/models" -Recurse
 $deletionArgs+='-YohakuModelDeletionSmoke'
}
$evidencePath=Join-Path $testRoot 'interaction.json'
$e=Invoke-YohakuSmoke $nativeExe ($visualArgs+$deletionArgs+@('-YohakuInteractionSmoke',"-UserDir=`"$testRoot/user`"","-YohakuLayoutRoot=`"$testRoot`"","-YohakuCandidateRoot=`"$testRoot/candidates`"")+(Get-YohakuWindowArgs "`"$testRoot/runtime.log`"")) $evidencePath -ValidateEvidence {
 param($e)
 if(-not $e.passed){throw "Interaction checks failed: $(@($e.checks|Where-Object {$_ -like 'FAIL*'}) -join '; ')"}
}
if($DeletionTextFixture -and $e.checks -notcontains 'PASS URL model recycled after last instance removal and layout reloads'){
 throw 'Model deletion scenario did not run'
}
Write-Host "Interaction PASS ($($e.checks.Count) checks): $testRoot"
