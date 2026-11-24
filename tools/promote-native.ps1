param([string]$Source='build/intuitive-final/Windows', [ValidatePattern('^[a-z0-9-]+$')][string]$ReceiptName='intuitive-release', [ValidatePattern('^[a-z0-9-]+$')][string]$ReleaseLabel='intuitive')
$ErrorActionPreference='Stop'
$workspaceRoot=[IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot))
$buildRoot=Join-Path $workspaceRoot 'build'
$sourceRoot=[IO.Path]::GetFullPath((Join-Path $workspaceRoot $Source))
$targetRoot=Join-Path $buildRoot 'windows'
if(-not $sourceRoot.StartsWith($buildRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase) -or $sourceRoot -eq $targetRoot){throw 'Source must be a separate build directory'}
if(-not(Test-Path -LiteralPath (Join-Path $sourceRoot 'Yohaku.exe'))){throw 'Missing packaged launcher'}
if(@(Get-Process Yohaku* -ErrorAction SilentlyContinue | Where-Object {$_.Path -and $_.Path.StartsWith($targetRoot+[IO.Path]::DirectorySeparatorChar,[StringComparison]::OrdinalIgnoreCase)}).Count){throw 'Close the installed YOHAKU before promotion; a separate verification build can remain open'}
function Inventory([string]$Root){
 @(Get-ChildItem -LiteralPath $Root -Recurse -File | Sort-Object FullName | ForEach-Object {
  [pscustomobject]@{path=$_.FullName.Substring($Root.Length+1);bytes=$_.Length;sha256=(Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash}
 })
}
function Stores{
 @('Layouts/current.yohaku.json','ProductCandidates/candidates.yohaku.json') | ForEach-Object {
  $p=Join-Path "$env:LOCALAPPDATA/Yohaku" $_
  [pscustomobject]@{path=$p;sha256=if(Test-Path -LiteralPath $p){(Get-FileHash -LiteralPath $p -Algorithm SHA256).Hash}else{$null}}
 }
}
$before=@(Stores)
$expected=@(Inventory $sourceRoot)
$stamp=Get-Date -Format 'yyyyMMdd-HHmmss'
$staging=Join-Path $buildRoot ($ReleaseLabel+'-release-pending-'+$stamp)
$retired=Join-Path $buildRoot ('削除対象_windows_before_'+$ReleaseLabel+'_'+$stamp)
if((Test-Path -LiteralPath $staging) -or (Test-Path -LiteralPath $retired)){throw 'Release destination already exists'}
Copy-Item -LiteralPath $sourceRoot -Destination $staging -Recurse
if((ConvertTo-Json @(Inventory $staging) -Depth 5 -Compress) -ne (ConvertTo-Json $expected -Depth 5 -Compress)){throw 'Staging hash mismatch'}
Move-Item -LiteralPath $targetRoot -Destination $retired
try { Move-Item -LiteralPath $staging -Destination $targetRoot }
catch { Move-Item -LiteralPath $retired -Destination $targetRoot; throw }
$after=@(Stores)
if((ConvertTo-Json $before -Compress) -ne (ConvertTo-Json $after -Compress)){throw 'User stores changed during promotion'}
$actual=@(Inventory $targetRoot)
if((ConvertTo-Json $actual -Depth 5 -Compress) -ne (ConvertTo-Json $expected -Depth 5 -Compress)){throw 'Published hash mismatch'}
@"
# 削除対象: 旧通常配布

旧 build/windows を退役したフォルダーです。最新版を通常起動先へ反映し、全配布ファイルのSHA256一致を確認しました。
ユーザーのLayouts/ProductCandidates/Modelsは含みません。通常起動には使用しません。
根拠: artifacts/$ReceiptName.json。削除は実施していません。
"@ | Set-Content -LiteralPath (Join-Path $retired '削除してよい理由.md') -Encoding UTF8
[pscustomobject]@{publishedUtc=[DateTime]::UtcNow.ToString('o');source=$sourceRoot;target=$targetRoot;retired=$retired;files=$actual;storesBefore=$before;storesAfter=$after;hashesMatch=$true;storesPreserved=$true} |
 ConvertTo-Json -Depth 8 | Set-Content -LiteralPath (Join-Path $workspaceRoot ('artifacts/'+$ReceiptName+'.json')) -Encoding UTF8
Write-Host "Published $($actual.Count) files; user stores preserved. Old release retained: $retired"
