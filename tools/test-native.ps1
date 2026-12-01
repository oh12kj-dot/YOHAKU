param([switch]$SkipCore,[switch]$CoreOnly,[string]$Executable,[string]$EvidenceDirectory)
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$engineRoot=if($env:YOHaku_UE_ROOT){$env:YOHaku_UE_ROOT}else{'C:/Program Files/Epic Games/UE_5.8'}
$nativeProject=Join-Path $workspaceRoot 'apps/ue/Yohaku.uproject'
$artifacts=Join-Path $workspaceRoot 'artifacts'
if(-not $EvidenceDirectory){$EvidenceDirectory='artifacts/native-validation-'+[guid]::NewGuid().ToString('N')}
$requested=if([IO.Path]::IsPathRooted($EvidenceDirectory)){$EvidenceDirectory}else{Join-Path $workspaceRoot $EvidenceDirectory}
$testRoot=[IO.Path]::GetFullPath($requested)
if(-not $testRoot.StartsWith($artifacts+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Evidence directory must be under artifacts'}
if($CoreOnly -and $SkipCore){throw 'CoreOnly and SkipCore cannot be used together'}
if(-not $CoreOnly){
 if(-not $Executable){throw 'Specify the staged Yohaku.exe with -Executable, or use -CoreOnly'}
 $nativeExe=if([IO.Path]::IsPathRooted($Executable)){$Executable}else{Join-Path $workspaceRoot $Executable}
 if(-not (Test-Path -LiteralPath $nativeExe -PathType Leaf)){throw "Missing staged executable: $nativeExe"}
}
if(Test-Path -LiteralPath $testRoot){throw "Evidence directory already exists: $testRoot"}
New-Item -ItemType Directory -Force -Path $testRoot | Out-Null
$evidenceFixture=Join-Path $workspaceRoot 'apps/ue/Tools/ReviewedModels/study-mv-95e71e21fbd04eafbc780b6ece569649'
if(-not $SkipCore){
 $coreRoot=Join-Path $testRoot 'core'
 & "$engineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $nativeProject '-ExecCmds=Automation RunTests Yohaku' '-TestExit=Automation Test Queue Empty' "-ReportExportPath=$coreRoot/report" "-UserDir=$coreRoot/user" "-YohakuLayoutRoot=$coreRoot/layouts" "-YohakuModelRoot=$coreRoot/models" "-YohakuCandidateRoot=$coreRoot/candidates" "-YohakuEvidenceFixture=$evidenceFixture" -NullRHI -unattended -nosplash -nosound -NoSourceControl -NoLiveCoding "-abslog=$coreRoot/editor.log"
 if($LASTEXITCODE -ne 0){throw 'Core automation failed'}
 $core=Get-Content "$coreRoot/report/index.json" -Raw | ConvertFrom-Json
 if($core.failed -ne 0 -or $core.notRun -ne 0 -or $core.inProcess -ne 0 -or ($core.succeeded+$core.succeededWithWarnings) -lt 41){throw 'Native automation report is incomplete or contains failures'}
 Write-Host "Native automation PASS ($($core.succeeded + $core.succeededWithWarnings) checks): $coreRoot"
}
if($CoreOnly){return}
. (Join-Path $PSScriptRoot 'native-inventory.ps1')
$packageRoot=Split-Path -Parent (Resolve-Path -LiteralPath $nativeExe).Path
$packageFiles=@(Get-NativeInventory $packageRoot)
foreach($mode in @('YohakuSmoke','YohakuReloadSmoke')){
 $startTime=Get-Date
 $nativeArgs=@("-$mode","-UserDir=`"$testRoot/user`"","-YohakuLayoutRoot=`"$testRoot`"","-YohakuModelRoot=`"$testRoot/models`"","-YohakuTextModelRoot=`"$testRoot/text`"","-YohakuCandidateRoot=`"$testRoot/candidates`"",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000',"-abslog=`"$testRoot/$mode.log`"")
 $testProcess=Start-Process -FilePath $nativeExe -ArgumentList $nativeArgs -WindowStyle Hidden -PassThru
 if(-not $testProcess.WaitForExit(120000)){$testProcess.Kill();throw "Native $mode timed out"}
 if($testProcess.ExitCode -ne 0){throw "Native $mode failed: $($testProcess.ExitCode)"}
 $evidenceName=if($mode -eq 'YohakuSmoke'){'runtime-evidence.json'}else{'restart-evidence.json'}
 $evidencePath=Join-Path $testRoot $evidenceName
 if(-not(Test-Path $evidencePath) -or (Get-Item $evidencePath).LastWriteTime -lt $startTime){throw 'Missing fresh runtime evidence'}
 $evidence=Get-Content $evidencePath -Raw | ConvertFrom-Json
 if(-not $evidence.passed){throw "Native checks failed: $($evidence.checks -join ', ')"}
 Write-Host "$mode PASS ($($evidence.checks.Count) runtime checks)"
}
$first=Get-Content "$testRoot/runtime-evidence.json" -Raw | ConvertFrom-Json
$second=Get-Content "$testRoot/restart-evidence.json" -Raw | ConvertFrom-Json
if($first.scene -ne $second.scene){throw 'Restart did not preserve the exact serialized scene'}
Write-Host 'Packaged runtime and cross-process restoration PASS'
if((Get-NativeInventoryKey @(Get-NativeInventory $packageRoot)) -cne (Get-NativeInventoryKey $packageFiles)){
 throw 'Package contents changed during verification'
}
[pscustomobject]@{schema=1;passed=$true;startupChecks=$first.checks.Count;restartChecks=$second.checks.Count;files=$packageFiles} |
 ConvertTo-Json -Depth 6 | Set-Content -LiteralPath "$testRoot/package-verification.json" -Encoding UTF8
