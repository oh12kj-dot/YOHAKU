param([string]$Executable='build/app-quality-stage2/Windows/Yohaku.exe',[string]$Output='artifacts/app-quality-integration/queue',[switch]$CancelMaterial,[switch]$Startup)
$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
$testRoot=[IO.Path]::GetFullPath((Join-Path $workspace $Output))
if(-not $testRoot.StartsWith($workspace+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)){throw 'Isolated output must remain inside workspace'}
if(Test-Path -LiteralPath $testRoot){throw 'Queue evaluation destination must be new'}
New-Item -ItemType Directory -Path "$testRoot/Layouts","$testRoot/Models","$testRoot/Candidates","$testRoot/TextModels"|Out-Null
$arguments=@('-YohakuQueueSmoke',"-YohakuLayoutRoot=$testRoot/Layouts","-YohakuModelRoot=$testRoot/Models","-YohakuCandidateRoot=$testRoot/Candidates","-YohakuTextModelRoot=$testRoot/TextModels","-YohakuQueueInput=$workspace/artifacts/app-quality-integration/queue-input.json",'-RenderOffscreen','-unattended','-nosplash','-nosound','-windowed','-ForceRes','-ResX=1600','-ResY=1000')
if($CancelMaterial){$arguments+='-YohakuQueueCancelMaterial'}
if($Startup){$arguments+='-YohakuQueueCancelMaterialStartup'}
$process=Start-Process -FilePath (Join-Path $workspace $Executable) -ArgumentList $arguments -WindowStyle Hidden -PassThru
$deadline=(Get-Date).AddMinutes(8);$gpu=@()
while(-not $process.WaitForExit(1000)){
 if((Get-Date)-gt $deadline){throw "Queue evaluation timed out; process $($process.Id) retained for diagnosis"}
 $gpu+=(& nvidia-smi --query-gpu=memory.used,utilization.gpu --format=csv,noheader,nounits)
}
$gpu|Set-Content "$testRoot/gpu-samples.csv"
if($process.ExitCode-ne 0){throw "Queue exited with $($process.ExitCode)"}
$result=Get-Content "$testRoot/Layouts/queue-runtime.json" -Raw -Encoding utf8|ConvertFrom-Json
if(-not $result.passed){throw "Queue contract failed; see $testRoot/Layouts/queue-runtime.json"}
Write-Output "Queue PASS: cancelMaterial=$CancelMaterial; preserved=$($result.scenePreserved); seconds=$($result.seconds)"
