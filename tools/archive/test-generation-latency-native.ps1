param([string]$Case='cold',[string]$CandidateId='')
$ErrorActionPreference='Stop'
if($Case -notmatch '^[a-z0-9-]+$'){throw 'Invalid isolated test name'}
$workspace=Split-Path -Parent $PSScriptRoot
$caseRoot=Join-Path $workspace ('artifacts/multiview/latency-'+$Case)
$layoutRoot=Join-Path $caseRoot 'Layouts'
$candidateRoot=Join-Path $caseRoot 'Candidates'
if($CandidateId){
 $parsedCandidate=[guid]::Empty
 if(-not [guid]::TryParse($CandidateId,[ref]$parsedCandidate)){throw 'Invalid candidate identifier'}
 $candidateRoot=Join-Path $workspace 'artifacts/multiview/latency-cold/Candidates'
}
$modelRoot=Join-Path $workspace 'artifacts/multiview/native-models-release'
New-Item -ItemType Directory -Force $layoutRoot,$candidateRoot | Out-Null
if(-not(Test-Path (Join-Path $layoutRoot 'current.yohaku.json'))){
 Copy-Item -LiteralPath (Join-Path $workspace 'artifacts/multiview/gui/current.yohaku.json') -Destination (Join-Path $layoutRoot 'current.yohaku.json')
}
$nativeArgs=@('-YohakuGenerationSmoke',"-YohakuLayoutRoot=$layoutRoot","-YohakuModelRoot=$modelRoot","-YohakuCandidateRoot=$candidateRoot",'-YohakuGenerationProductUrl=https://flymee.jp/product/105853/?pi_id=329229','-YohakuGenerationVariant=16357','-windowed','-ResX=2400','-ResY=1500','-unattended',"-abslog=$caseRoot/runtime.log")
if($CandidateId){$nativeArgs+=('-YohakuGenerationCandidate='+$CandidateId)}
$process=Start-Process -FilePath (Join-Path $workspace 'build/windows/Yohaku.exe') -ArgumentList $nativeArgs -WindowStyle Hidden -PassThru
@{pid=$process.Id;root=$caseRoot;models=$modelRoot;startedUtc=[DateTime]::UtcNow.ToString('o')} | ConvertTo-Json | Set-Content (Join-Path $caseRoot 'process.json') -Encoding UTF8
Write-Host ('Started isolated native generation test '+$Case+' pid '+$process.Id)
