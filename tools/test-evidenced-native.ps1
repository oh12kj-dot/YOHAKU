param([string]$StudyJob='artifacts/sofa-reconstruction/evaluated',[string]$Output='artifacts/sofa-reconstruction/native-accepted-format',[switch]$Neutral,[switch]$Raking,[string]$Executable='',[switch]$InstallBundled)
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$testRoot=[IO.Path]::GetFullPath((Join-Path $workspaceRoot $Output))
if(-not $testRoot.StartsWith($workspaceRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Test output must remain inside workspace'}
if(Test-Path $testRoot){throw 'Native evaluation destination must be new'}
New-Item -ItemType Directory -Path $testRoot|Out-Null
$studyPath=[IO.Path]::GetFullPath((Join-Path $workspaceRoot $StudyJob))
$editor='C:/Program Files/Epic Games/UE_5.8/Engine/Binaries/Win64/UnrealEditor.exe'
if($Executable){$editor=[IO.Path]::GetFullPath((Join-Path $workspaceRoot $Executable))}
foreach($mode in @('YohakuExpansionSmoke','YohakuExpansionReloadSmoke')){
 $nativeArgs=@((Join-Path $workspaceRoot 'apps/ue/Yohaku.uproject'),'-game',"-$mode",'-YohakuQualityCloseup',"-YohakuLayoutRoot=$testRoot","-YohakuModelRoot=$testRoot/models","-YohakuCandidateRoot=$testRoot/candidates","-YohakuStudyJob=$studyPath",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000',"-abslog=$testRoot/$mode.log")
 if($Neutral){$nativeArgs+='-YohakuQualityNeutral'}
 if($Raking){$nativeArgs+='-YohakuQualityRaking'}
 if($Executable){$nativeArgs=$nativeArgs|Select-Object -Skip 1}
 if($InstallBundled){$nativeArgs+='-YohakuInstallBundled'}
 $testProcess=Start-Process -FilePath $editor -ArgumentList $nativeArgs -WindowStyle Hidden -PassThru
 if(-not $testProcess.WaitForExit(60000)){throw "Native evaluation exceeded one minute; process $($testProcess.Id) remains available for investigation"}
 if($testProcess.ExitCode -ne 0){throw "Native evaluation exited with $($testProcess.ExitCode)"}
 $name=if($mode -eq 'YohakuExpansionSmoke'){'expansion-runtime.json'}else{'expansion-restart.json'}
 $result=Get-Content (Join-Path $testRoot $name) -Raw -Encoding UTF8|ConvertFrom-Json
 if(-not $result.passed){throw ($result.checks|Where-Object {$_ -like 'FAIL*'}|Out-String)}
 Write-Output "$mode PASS ($($result.checks.Count) checks)"
}
$first=Get-Content "$testRoot/expansion-runtime.json" -Raw -Encoding UTF8|ConvertFrom-Json
$second=Get-Content "$testRoot/expansion-restart.json" -Raw -Encoding UTF8|ConvertFrom-Json
if($first.scene -ne $second.scene){throw 'Native restart changed serialized scene'}
