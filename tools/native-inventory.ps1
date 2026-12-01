function Get-NativeInventory([string]$Root) {
    if ((Get-Item -LiteralPath $Root -Force).Attributes -band [IO.FileAttributes]::ReparsePoint) {
        throw "The package root cannot be a link: $Root"
    }
    @(Get-ChildItem -LiteralPath $Root -Recurse -Force | Sort-Object FullName | ForEach-Object {
        if ($_.Attributes -band [IO.FileAttributes]::ReparsePoint) {
            throw "The package cannot contain linked files or directories: $($_.FullName)"
        }
        if ($_.PSIsContainer) { return }
        [pscustomobject]@{
            path = $_.FullName.Substring($Root.Length + 1)
            bytes = $_.Length
            sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash
        }
    })
}

function Get-NativeInventoryKey($Files) {
    ConvertTo-Json -InputObject @($Files) -Depth 5 -Compress
}

function Install-NativePackage([string]$Staging, [string]$Destination, [string]$Retired, [string]$Failed, [scriptblock]$Verify) {
    Move-Item -LiteralPath $Destination -Destination $Retired -ErrorAction Stop
    try {
        Move-Item -LiteralPath $Staging -Destination $Destination -ErrorAction Stop
        & $Verify
    } catch {
        $failure = $_.Exception.Message
        if (Test-Path -LiteralPath $Destination) {
            Move-Item -LiteralPath $Destination -Destination $Failed -ErrorAction Stop
        }
        Move-Item -LiteralPath $Retired -Destination $Destination -ErrorAction Stop
        throw "Previous release restored after failure: $failure"
    }
}
