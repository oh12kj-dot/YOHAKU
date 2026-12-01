param([Parameter(Mandatory)][string]$Source, [Parameter(Mandatory)][string]$Verification, [ValidatePattern('^[a-z0-9-]+$')][string]$ReceiptName='intuitive-release', [ValidatePattern('^[a-z0-9-]+$')][string]$ReleaseLabel='intuitive')
$ErrorActionPreference='Stop'
$workspaceRoot=[IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot))
$buildRoot=Join-Path $workspaceRoot 'build'
$sourcePath=if([IO.Path]::IsPathRooted($Source)){$Source}else{Join-Path $workspaceRoot $Source}
$verificationInput=if([IO.Path]::IsPathRooted($Verification)){$Verification}else{Join-Path $workspaceRoot $Verification}
$sourceRoot=(Resolve-Path -LiteralPath $sourcePath).Path
$verificationPath=(Resolve-Path -LiteralPath $verificationInput).Path
. (Join-Path $PSScriptRoot 'native-inventory.ps1')
$targetRoot=Join-Path $buildRoot 'windows'
if(-not $sourceRoot.StartsWith($buildRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or $sourceRoot -eq $targetRoot -or $sourceRoot.StartsWith($targetRoot+'\',[StringComparison]::OrdinalIgnoreCase)){throw 'Source must be a separate build directory'}
if(-not(Test-Path -LiteralPath (Join-Path $sourceRoot 'Yohaku.exe'))){throw 'Missing packaged launcher'}
if(@(Get-Process Yohaku* -ErrorAction SilentlyContinue | Where-Object {$_.Path -and $_.Path.StartsWith($targetRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)}).Count){throw 'Close the installed YOHAKU before promotion; a separate verification build can remain open'}
function Stores{
 $base=Join-Path $env:LOCALAPPDATA 'Yohaku'
 foreach($store in @('Layouts','ProductCandidates','Models','TextModels','LocalGeneration')){
    $path=Join-Path $base $store
    if(Test-Path -LiteralPath $path){Get-NativeInventory $path | ForEach-Object {
        [pscustomobject]@{path=Join-Path $store $_.path;bytes=$_.bytes;sha256=$_.sha256}
    }}
 }
}
$expected=@(Get-NativeInventory $sourceRoot)
$verified=Get-Content -LiteralPath $verificationPath -Raw | ConvertFrom-Json
if($verified.schema -ne 1 -or $verified.passed -ne $true -or $verified.startupChecks -lt 28 -or $verified.restartChecks -lt 4 -or
   (Get-NativeInventoryKey $expected) -cne (Get-NativeInventoryKey $verified.files)){
    throw 'Verification receipt does not match the source package'
}
$stamp=(Get-Date -Format 'yyyyMMdd-HHmmss')+'-'+[guid]::NewGuid().ToString('N').Substring(0,8)
$staging=Join-Path $buildRoot ($ReleaseLabel+'-release-pending-'+$stamp)
$retired=Join-Path $buildRoot ('削除対象_windows_before_'+$ReleaseLabel+'_'+$stamp)
$rollback=Join-Path $buildRoot ($ReleaseLabel+'-release-failed-'+$stamp)
$installedEvidence="artifacts/$ReceiptName-installed-$stamp"
$releaseLock=[IO.File]::Open((Join-Path $buildRoot '.yohaku-release.lock'),'OpenOrCreate','ReadWrite','None')
try {
    $before=@(Stores)
    Copy-Item -LiteralPath $sourceRoot -Destination $staging -Recurse
    if((Get-NativeInventoryKey @(Get-NativeInventory $staging)) -cne (Get-NativeInventoryKey $expected)){throw 'Staging hash mismatch'}
    if(@(Get-Process Yohaku* -ErrorAction SilentlyContinue | Where-Object {$_.Path -and $_.Path.StartsWith($targetRoot+'\',[StringComparison]::OrdinalIgnoreCase)}).Count){
        throw 'YOHAKU was opened during preparation. Close it before promotion.'
    }
    Install-NativePackage $staging $targetRoot $retired $rollback {
        if((Get-NativeInventoryKey @(Get-NativeInventory $targetRoot)) -cne (Get-NativeInventoryKey $expected)){throw 'Published hash mismatch'}
        & (Join-Path $PSScriptRoot 'test-native.ps1') -SkipCore -Executable (Join-Path $targetRoot 'Yohaku.exe') -EvidenceDirectory $installedEvidence
        $after=@(Stores)
        if((Get-NativeInventoryKey $before) -cne (Get-NativeInventoryKey $after)){throw 'User stores changed during promotion'}
        $actual=@(Get-NativeInventory $targetRoot)
        if((Get-NativeInventoryKey $actual) -cne (Get-NativeInventoryKey $expected)){throw 'Package changed after installed smoke test'}
    }
    $after=@(Stores)
    $actual=@(Get-NativeInventory $targetRoot)
} finally {
    $releaseLock.Dispose()
}
@"
# 削除対象: 旧通常配布

旧 build/windows を退役したフォルダーです。最新版を通常起動先へ反映し、全配布ファイルのSHA256一致を確認しました。
ユーザーのLayouts/ProductCandidates/Modelsは含みません。通常起動には使用しません。
根拠: artifacts/$ReceiptName.json。削除は実施していません。
"@ | Set-Content -LiteralPath (Join-Path $retired '削除してよい理由.md') -Encoding UTF8
[pscustomobject]@{publishedUtc=[DateTime]::UtcNow.ToString('o');source=$sourceRoot;target=$targetRoot;retired=$retired;verification=$verificationPath;installedEvidence=$installedEvidence;files=$actual;storesBefore=$before;storesAfter=$after;hashesMatch=$true;storesPreserved=$true} |
 ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $workspaceRoot ('artifacts/'+$ReceiptName+'.json')) -Encoding UTF8
Write-Host "Published $($actual.Count) files; user stores preserved. Old release retained: $retired"
