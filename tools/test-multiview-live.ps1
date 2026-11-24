$ErrorActionPreference='Stop'
$workspace=Split-Path -Parent $PSScriptRoot
foreach($case in @(@{folder='av';fixture='flymee-av-board.html'},@{folder='psf';fixture='flymee-product.html'})){
 $dir=Join-Path $workspace ('artifacts/multiview/'+$case.folder)
 $jobPath=Join-Path $dir 'job.json'
 $job=Get-Content -LiteralPath $jobPath -Raw -Encoding UTF8 | ConvertFrom-Json
 $fixture=Join-Path $workspace ('tests/fixtures/'+$case.fixture)
 $job.source.contentHash=(Get-FileHash -LiteralPath $fixture -Algorithm SHA256).Hash.ToLower()
 $job.source.retrievedAt=[DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ss.fffZ')
 $job | ConvertTo-Json -Depth 15 | Set-Content -LiteralPath $jobPath -Encoding UTF8
 $ErrorActionPreference='Continue'
 & 'C:/AI/ComfyUI_windows_portable/python_embeded/python.exe' (Join-Path $workspace 'apps/ue/Tools/local-3d-worker.py') $jobPath "$env:LOCALAPPDATA/Yohaku/LocalGeneration/runtime.json" *> (Join-Path $dir 'worker-final.log')
 $workerExit=$LASTEXITCODE
 $ErrorActionPreference='Stop'
 if($workerExit -ne 0){throw ('Multiview worker failed: '+$case.folder)}
 $state=Get-Content (Join-Path $dir 'status.json') -Raw -Encoding UTF8 | ConvertFrom-Json
 $manifest=Get-Content (Join-Path $dir 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
 if($state.state -ne 'completed' -or $manifest.version -ne 4 -or @($manifest.inputs.photos.view | Select-Object -Unique).Count -lt 2 -or @($manifest.inputs.textureContributions | Where-Object texels -ge 100).Count -lt 2){throw 'Multiview acceptance evidence missing'}
 Write-Host ($case.folder+' real multiview worker PASS')
}
