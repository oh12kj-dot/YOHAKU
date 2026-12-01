$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'native-inventory.ps1')
$workspace = Split-Path -Parent $PSScriptRoot
$root = Join-Path $workspace ('build/native-promotion-tests/' + [guid]::NewGuid().ToString('N'))
$installed = Join-Path $root 'windows'
$pending = Join-Path $root 'pending'
$old = Join-Path $root 'retired'
$failed = Join-Path $root 'failed'
New-Item -ItemType Directory -Path $installed,$pending -Force | Out-Null
Set-Content -LiteralPath "$installed/model.txt" -Value 'old'
Set-Content -LiteralPath "$pending/model.txt" -Value 'new'
$original = Get-NativeInventoryKey @(Get-NativeInventory $installed)
$expected = Get-NativeInventoryKey @(Get-NativeInventory $pending)
try {
    Install-NativePackage $pending $installed $old $failed {
        if ((Get-NativeInventoryKey @(Get-NativeInventory $installed)) -cne $expected) { throw 'Wrong active build' }
        throw 'Simulated installed startup failure'
    }
    throw 'Expected a rollback'
} catch {
    if ($_.Exception.Message -notlike 'Previous release restored after failure: Simulated installed startup failure*') { throw }
}
if ((Get-NativeInventoryKey @(Get-NativeInventory $installed)) -cne $original -or
    (Get-NativeInventoryKey @(Get-NativeInventory $failed)) -cne $expected) { throw 'Rollback did not preserve both builds' }
Move-Item -LiteralPath $failed -Destination $pending
Install-NativePackage $pending $installed $old $failed {
    if ((Get-NativeInventoryKey @(Get-NativeInventory $installed)) -cne $expected) { throw 'Wrong active build' }
}
if ((Get-NativeInventoryKey @(Get-NativeInventory $old)) -cne $original) { throw 'Previous release was not retained' }
Write-Host "Promotion and rollback PASS: $root"
