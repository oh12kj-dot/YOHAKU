param([string]$Executable='build/product-fixes/Windows/Yohaku.exe',[string[]]$ProductIds=@('14486','114886','120694'),[string]$VariantId='')
$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
$profile=Join-Path $env:LOCALAPPDATA 'Yohaku/LocalGeneration/runtime.json'
$failures=@()
foreach($id in $ProductIds) {
 $source=Get-Content (Join-Path $workspace "artifacts/product-$id-source.json") -Raw -Encoding UTF8 | ConvertFrom-Json
 $variant=$source.variants | Where-Object { $_.imageUrl -and (-not $VariantId -or $_.id -eq $VariantId) } | Select-Object -First 1
 if(-not $variant){throw "No photo-backed variant for product $id"}
 $caseRoot=Join-Path $workspace "artifacts/user-products/$id"
 New-Item -ItemType Directory -Force $caseRoot | Out-Null
 $nativeArgs=@('-YohakuGenerationSmoke',"-YohakuLayoutRoot=$caseRoot/Layouts","-YohakuCandidateRoot=$caseRoot/Candidates","-YohakuModelRoot=$caseRoot/Models","-YohakuGenerationProductUrl=$($source.sourceUrl)","-YohakuGenerationVariant=$($variant.id)",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000',"-abslog=$caseRoot/runtime.log")
 New-Item -ItemType Directory -Force "$caseRoot/Layouts","$caseRoot/Candidates","$caseRoot/Models" | Out-Null
 $process=Start-Process -FilePath (Join-Path $workspace $Executable) -ArgumentList $nativeArgs -WindowStyle Hidden -PassThru
 $deadline=(Get-Date).AddMinutes(20)
 while(-not $process.WaitForExit(1000)) { if((Get-Date) -gt $deadline){throw "Product $id timed out; pid $($process.Id) retained for diagnosis"} }
 $result=Get-Content "$caseRoot/Layouts/generation-runtime.json" -Raw -Encoding UTF8 | ConvertFrom-Json
 Write-Host "$id passed=$($result.passed) status=$($result.status)"
 if(-not $result.passed){$failures+=$id}
}
if($failures.Count){throw "Products failed: $($failures -join ', ')"}
