param([switch]$Package,[string]$ArchiveDirectory,[ValidateSet('Shipping','Development')][string]$Configuration='Shipping',
      [string]$WorkerPython='C:/AI/ComfyUI_windows_portable/python_embeded/python.exe')
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
$engineRoot=if($env:YOHaku_UE_ROOT){$env:YOHaku_UE_ROOT}else{'C:/Program Files/Epic Games/UE_5.8'}
$nativeProject=Join-Path $workspaceRoot 'apps/ue/Yohaku.uproject'
$runId=(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
if(-not $ArchiveDirectory){$ArchiveDirectory="build/native-validation/$runId"}
$archivePath=if([IO.Path]::IsPathRooted($ArchiveDirectory)){$ArchiveDirectory}else{Join-Path $workspaceRoot $ArchiveDirectory}
$nativeArchive=[IO.Path]::GetFullPath($archivePath).TrimEnd('\','/')
$buildRoot=Join-Path $workspaceRoot 'build'
$releaseRoot=Join-Path $buildRoot 'windows'
if(-not $nativeArchive.StartsWith($buildRoot+'\',[StringComparison]::OrdinalIgnoreCase) -or
   $nativeArchive.Equals($releaseRoot,[StringComparison]::OrdinalIgnoreCase) -or
   $nativeArchive.StartsWith($releaseRoot+'\',[StringComparison]::OrdinalIgnoreCase)){
 throw 'Archive must be a staging directory under build, separate from build/windows'
}
for($path=$nativeArchive;$path.Length -ge $buildRoot.Length;$path=Split-Path -Parent $path){
 if((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)){
  throw "Build path cannot traverse a junction or link: $path"
 }
}
if($Package -and (Test-Path -LiteralPath $nativeArchive)){throw "Archive already exists: $nativeArchive"}
$symbolRoot=$nativeArchive+'-symbols'
if($Package -and $Configuration -eq 'Shipping' -and (Test-Path -LiteralPath $symbolRoot)){
 throw "Symbol directory already exists: $symbolRoot"
}
$scratchRoot=Join-Path $buildRoot 'native-scratch'
$scratch=Join-Path $scratchRoot $runId
$localDdc=Join-Path $scratchRoot 'ddc'
foreach($path in @($scratchRoot,$localDdc)){
 if((Test-Path -LiteralPath $path) -and ((Get-Item -LiteralPath $path -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)){
  throw "Build path cannot traverse a junction or link: $path"
 }
}
$runEnvironment=@{
 TEMP=Join-Path $scratch 'temp'
 TMP=Join-Path $scratch 'temp'
 UBA_ROOT=Join-Path $scratch 'uba'
 DOTNET_CLI_HOME=Join-Path $scratch 'dotnet'
 uebp_LogFolder=Join-Path $scratch 'logs'
 'UE-LocalDataCachePath'=$localDdc
}
$previousEnvironment=@{}
foreach($name in $runEnvironment.Keys){
 $previousEnvironment[$name]=[Environment]::GetEnvironmentVariable($name,'Process')
 New-Item -Force -ItemType Directory -Path $runEnvironment[$name] | Out-Null
 [Environment]::SetEnvironmentVariable($name,$runEnvironment[$name],'Process')
}
try {
& "$engineRoot/Engine/Build/BatchFiles/Build.bat" YohakuEditor Win64 Development "-Project=$nativeProject" -WaitMutex -NoHotReloadFromIDE -NoUBA "-UBARootDir=$env:UBA_ROOT" "-Log=$scratch/editor-build.log"
if($LASTEXITCODE -ne 0){throw 'Native editor build failed'}
if($Package){
 $editorArgs=@("-UserDir=$scratch/editor-user",'-ddc=InstalledNoZenLocalFallback','-Multiprocess','-NullRHI','-unattended','-nosplash','-nosound','-NoSourceControl','-NoLiveCoding')
 & "$engineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $nativeProject '-run=pythonscript' "-script=$workspaceRoot/apps/ue/Tools/generated_detail_material.py" @editorArgs "-abslog=$scratch/detail-material.log"
 if($LASTEXITCODE -ne 0){throw 'Detailed material preparation failed'}
 & "$engineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $nativeProject '-run=pythonscript' "-script=$workspaceRoot/apps/ue/Tools/generated_pbr_material.py" @editorArgs "-abslog=$scratch/pbr-material.log"
 if($LASTEXITCODE -ne 0){throw 'Generated cloth material preparation failed'}
 & "$engineRoot/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $nativeProject '-run=pythonscript' "-script=$workspaceRoot/apps/ue/Tools/check_materials.py" @editorArgs "-abslog=$scratch/check-materials.log"
 if($LASTEXITCODE -ne 0){throw 'Furniture material usage or catalog assignment validation failed'}
 $packageOptions=@()
 if($Configuration -eq 'Shipping'){$packageOptions+='-nodebuginfo'}
 & "$engineRoot/Engine/Build/BatchFiles/RunUAT.bat" BuildCookRun "-project=$nativeProject" -noP4 -platform=Win64 "-clientconfig=$Configuration" -build -cook -stage -pak -archive "-archivedirectory=$nativeArchive" "-ubtargs=-NoUBA -UBARootDir=`"$env:UBA_ROOT`"" '-ddc=InstalledNoZenLocalFallback' -unattended -utf8output @packageOptions
 if($LASTEXITCODE -ne 0){throw 'Windows packaging failed'}
 if($Configuration -eq 'Shipping'){
  $symbol=Join-Path $workspaceRoot 'apps/ue/Binaries/Win64/Yohaku-Win64-Shipping.pdb'
  if(-not(Test-Path -LiteralPath $symbol -PathType Leaf)){throw 'Shipping debug symbols were not generated'}
  if(Get-ChildItem -LiteralPath $nativeArchive -Filter '*.pdb' -File -Recurse | Select-Object -First 1){throw 'Debug symbols were included in the Shipping archive'}
  New-Item -ItemType Directory -Path $symbolRoot | Out-Null
  Copy-Item -LiteralPath $symbol -Destination $symbolRoot
  Write-Host "Shipping debug symbols: $symbolRoot"
 }
 $runtimeTools=Join-Path $nativeArchive 'Windows/Yohaku/Tools'
 if(-not(Test-Path (Join-Path $nativeArchive 'Windows/Yohaku.exe'))){$runtimeTools=Join-Path $nativeArchive 'Yohaku/Tools'}
 New-Item -ItemType Directory -Force -Path $runtimeTools | Out-Null
 foreach($workerModule in @('evidenced_surface.py','generated_material.py','upholstery_reconstruction.py','photo_preparation.py','mesh_photo_camera.py','dimension_fit.py','local-text-worker.py','local_text_geometry.py','text_assembly.py','material_synthesis.py','photo_camera.py','mesh_alignment.py','local-3d-worker.py','reconstruction_recipe.py','texture_baker.py','triposr_runtime.py','official_research.py','porto_reconstruction.py','analytic_reconstruction.py','avboard_reconstruction.py','multiview_photos.py','multiview_reconstruction.py','multiview_texture.py','surface_parts.py','multiview_cache.py','quantized_photo.py','planar_faces.py','comfy_runtime.py','segmentation.py','shape_generation.py','surface_colour.py','surface_normals.py','photo_registration.py','glass_surface.py','invented_openings.py','furniture_profile.py','room_taste.py')){
  Copy-Item -LiteralPath (Join-Path $workspaceRoot "apps/ue/Tools/$workerModule") -Destination (Join-Path $runtimeTools $workerModule) -Force
 }
 Copy-Item -LiteralPath (Join-Path $workspaceRoot 'apps/ue/Tools/generation-models.json') -Destination $runtimeTools -Force
 foreach($module in @('surface_detail.py','reviewed_reconstruction.py','local_material_generation.py','local_material_client.py','owned_process_group.py','observed_parts.py')){Copy-Item -LiteralPath (Join-Path $workspaceRoot "apps/ue/Tools/$module") -Destination $runtimeTools -Force}
 $workerPythonPath=(Get-Command $WorkerPython -ErrorAction Stop).Source
 & $workerPythonPath -m pip install --disable-pip-version-check --no-deps --only-binary=:all: --no-compile --target $runtimeTools 'manifold3d==3.3.2'
 if($LASTEXITCODE -ne 0){throw 'Could not stage the mesh boolean dependency'}
 $sourceModules=@(Get-ChildItem -LiteralPath (Join-Path $workspaceRoot 'apps/ue/Tools') -Filter '*.py'|ForEach-Object{$_.BaseName})
 foreach($runtimeModule in Get-ChildItem -LiteralPath $runtimeTools -Filter '*.py'){
  foreach($line in Get-Content -LiteralPath $runtimeModule.FullName -Encoding utf8){
   if($line -match '^\s*(?:from\s+([A-Za-z_][A-Za-z0-9_]*)\s+import|import\s+([A-Za-z_][A-Za-z0-9_]*))'){
    $name=if($Matches[1]){$Matches[1]}else{$Matches[2]}
    if(($sourceModules -contains $name) -and -not(Test-Path -LiteralPath (Join-Path $runtimeTools "$name.py"))){throw "Runtime tool $($runtimeModule.Name) imports $name.py, which was not copied"}
   }
  }
 }
 $reviewedRecipes=Join-Path $workspaceRoot 'apps/ue/Tools/ReviewedReconstructions'
 if(Test-Path -LiteralPath $reviewedRecipes){Copy-Item -LiteralPath $reviewedRecipes -Destination $runtimeTools -Recurse -Force}
 $reviewedModels=Join-Path $workspaceRoot 'apps/ue/Tools/ReviewedModels'
 if(Test-Path -LiteralPath $reviewedModels){
  $bundledRoot=Join-Path $runtimeTools 'ReviewedModels';New-Item -ItemType Directory -Force -Path $bundledRoot|Out-Null
  Copy-Item -LiteralPath (Join-Path $reviewedModels 'index.json') -Destination $bundledRoot -Force
  $bundleIndex=Get-Content (Join-Path $reviewedModels 'index.json') -Raw -Encoding utf8|ConvertFrom-Json
  foreach($entry in $bundleIndex.entries){if($entry.id-notmatch '^study-mv-[0-9a-f]{32}$'){throw 'Invalid bundled model ID'};Copy-Item -LiteralPath (Join-Path $reviewedModels $entry.id) -Destination $bundledRoot -Recurse -Force}
 }
 Write-Host "Staged Windows build: $nativeArchive"
}
} finally {
 foreach($name in $previousEnvironment.Keys){[Environment]::SetEnvironmentVariable($name,$previousEnvironment[$name],'Process')}
}
# Warn-only retention prune (docs/retention.md): never fail the build.
try {
 $cleanScript=Join-Path $PSScriptRoot 'clean_yohaku.py'
 if(Test-Path -LiteralPath $cleanScript){
  if(Get-Command py -ErrorAction SilentlyContinue){& py -3 -I -B $cleanScript prune-build --apply --grace-hours 6}
  elseif(Get-Command python -ErrorAction SilentlyContinue){& python -I -B $cleanScript prune-build --apply --grace-hours 6}
  else{& $WorkerPython -I -B $cleanScript prune-build --apply --grace-hours 6}
  if($LASTEXITCODE -ne 0){Write-Warning "clean_yohaku.py prune-build exited $LASTEXITCODE (build unaffected)"}
 }
} catch { Write-Warning "Retention prune skipped: $($_.Exception.Message)" }
