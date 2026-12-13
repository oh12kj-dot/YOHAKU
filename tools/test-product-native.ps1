param([string]$Executable='build/windows/Yohaku.exe',[switch]$SingleSpec,[switch]$BodyColors,[switch]$FeaturedColors)
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$nativeExe=Join-Path $workspaceRoot $Executable
. (Join-Path $PSScriptRoot 'native-inventory.ps1')
$testRoot=Join-Path $workspaceRoot ('artifacts/native-candidate-validation/'+[guid]::NewGuid().ToString())
New-Item -ItemType Directory -Force -Path $testRoot | Out-Null
foreach($mode in @('YohakuProductSmoke','YohakuCandidateReloadSmoke')){
$nativeArgs=@("-$mode","-YohakuLayoutRoot=$testRoot","-YohakuCandidateRoot=$testRoot/candidates")+(Get-YohakuWindowArgs "$testRoot/$mode.log")
if($SingleSpec){$nativeArgs+='-YohakuSingleSpecSmoke'}
if($BodyColors){$nativeArgs+='-YohakuBodyColorsSmoke'}
if($FeaturedColors){$nativeArgs+='-YohakuFeaturedColorsSmoke'}
$evidenceName=if($mode -eq 'YohakuProductSmoke'){'product-evidence.json'}else{'candidate-restart.json'}
$evidence=Invoke-YohakuSmoke $nativeExe $nativeArgs (Join-Path $testRoot $evidenceName) -ValidateEvidence {
 param($e)
 if(-not $e.passed -or -not $e.sceneDirtyAndHistoryUnchanged -or -not $e.candidateSaveOrOfflineReloadPassed){throw "Native product research failed: $($e.status)"}
}
$product=$evidence.product | ConvertFrom-Json
if($product.dimensionStatus -ne 'single-source-unverified' -or $product.modelStatus -ne 'not-generated'){throw 'Research status boundary failed'}
Write-Host "$mode PASS; scene/dirty/history preserved"
}
$first=Get-Content "$testRoot/product-evidence.json" -Raw -Encoding UTF8 | ConvertFrom-Json
$second=Get-Content "$testRoot/candidate-restart.json" -Raw -Encoding UTF8 | ConvertFrom-Json
if($first.product -ne $second.product){throw 'Offline restart changed product evidence'}
Write-Host "Live save and offline cross-process restoration PASS: $testRoot"
