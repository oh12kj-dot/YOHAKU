param([string]$Executable='build/windows/Yohaku.exe',[string]$StudyJob='',
      [ValidateRange(210,7200)][int]$Seconds=210,[switch]$Editor)
$ErrorActionPreference='Stop'
$workspaceRoot=Split-Path -Parent $PSScriptRoot
if(-not $StudyJob){$StudyJob=(Get-Content (Join-Path $workspaceRoot 'artifacts/textured-generation-root.txt')).Trim()}
$jobPath=if([IO.Path]::IsPathRooted($StudyJob)){[IO.Path]::GetFullPath($StudyJob)}else{[IO.Path]::GetFullPath((Join-Path $workspaceRoot $StudyJob))}
if(-not(Test-Path -LiteralPath (Join-Path $jobPath 'manifest.json'))){throw "Missing generated model evidence: $jobPath"}
$testRoot=Join-Path $workspaceRoot ('artifacts/intuitive-performance-'+[guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot|Out-Null
$testRoot|Set-Content (Join-Path $workspaceRoot 'artifacts/intuitive-performance-latest-root.txt')
$nativeArgs=@('-YohakuPerformanceSmoke',"-YohakuLayoutRoot=$testRoot","-YohakuModelRoot=$testRoot/models",
    "-YohakuCandidateRoot=$testRoot/candidates","-YohakuStudyJob=$jobPath","-YohakuSoakSeconds=$Seconds",
    '-RenderOffscreen','-unattended','-windowed','-ForceRes','-ResX=1920','-ResY=1080','-nosplash','-nosound',
    '-NoLiveCoding','-NoSourceControl',"-abslog=$testRoot/runtime.log")
if($Editor){
    $engineRoot=if($env:YOHaku_UE_ROOT){$env:YOHaku_UE_ROOT}else{'C:/Program Files/Epic Games/UE_5.8'}
    $nativeExe=Join-Path $engineRoot 'Engine/Binaries/Win64/UnrealEditor.exe'
    $nativeArgs=@((Join-Path $workspaceRoot 'apps/ue/Yohaku.uproject'),'-game')+$nativeArgs
}else{$nativeExe=Join-Path $workspaceRoot $Executable}
$startTime=Get-Date
$testProcess=Start-Process -FilePath $nativeExe -ArgumentList $nativeArgs -WindowStyle Hidden -PassThru
$samples=[Collections.Generic.List[object]]::new()
while(-not $testProcess.WaitForExit(5000)){
    $testProcess.Refresh()
    $gpu=(& nvidia-smi --query-gpu=memory.used,utilization.gpu --format=csv,noheader,nounits 2>$null) -join ';'
    $runtimeResident=$null
    try {
        $runtimeRecord=Get-Content (Join-Path $testRoot 'performance.json') -Raw|ConvertFrom-Json
        if($runtimeRecord.processId){$runtimeResident=(Get-Process -Id $runtimeRecord.processId).WorkingSet64}
    } catch { }
    $samples.Add(@{seconds=((Get-Date)-$startTime).TotalSeconds;launcherResidentBytes=$testProcess.WorkingSet64;runtimeResidentBytes=$runtimeResident;systemGpuMiBAndPercent=$gpu})
    $samples|ConvertTo-Json -Depth 3|Set-Content (Join-Path $testRoot 'resources.json')
    if(((Get-Date)-$startTime).TotalSeconds -gt $Seconds+300){
        Stop-Process -Id $testProcess.Id
        throw "Performance run exceeded its declared limit: $testRoot"
    }
}
if($testProcess.ExitCode -ne 0){throw "Performance process failed: $($testProcess.ExitCode) $testRoot"}
$result=Get-Content (Join-Path $testRoot 'performance.json') -Raw|ConvertFrom-Json
$result.runs|Format-Table
Write-Host "Quality $($result.staticQualityMs) ms; elapsed $($result.elapsedSeconds) s; $testRoot"
if(-not $result.complete -or -not $result.passed){throw "Performance acceptance failed: $testRoot"}
